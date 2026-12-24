// LiteBox GBA relay. No accounts, disk storage, persistent files or general-purpose forwarding.
package main

import (
	"bytes"
	"crypto/rand"
	"crypto/tls"
	"encoding/binary"
	"flag"
	"fmt"
	"io"
	"log"
	"math/big"
	"net"
	"sync"
	"time"
	"unicode/utf8"
)

type pairing struct {
	*membership
	live          *broadcast
	playing       bool
	solo, roaming bool
	guest         chan net.Conn
	done          chan struct{}
	meta          []byte
	password      string
	attempts      int
	busy          bool
	downloads     int
	files         chan request
}
type quota struct {
	since       time.Time
	count, live int
}
type lobby struct {
	sync.Mutex
	rooms map[string]*pairing
	rates map[string]*quota
}

func newLobby() *lobby {
	return &lobby{rooms: make(map[string]*pairing), rates: make(map[string]*quota)}
}
func (l *lobby) allow(ip string) bool {
	l.Lock()
	defer l.Unlock()
	now := time.Now()
	if len(l.rates) >= 1024 {
		for k, v := range l.rates {
			if v.live == 0 && now.Sub(v.since) > time.Minute {
				delete(l.rates, k)
			}
		}
	}
	v := l.rates[ip]
	if v == nil {
		if len(l.rates) >= 4096 {
			return false
		}
		v = &quota{}
		l.rates[ip] = v
	}
	if now.Sub(v.since) > time.Minute {
		v.since = now
		v.count = 0
	}
	if v.live >= 12 || v.count >= 40 {
		return false
	}
	v.count++
	v.live++
	return true
}
func (l *lobby) handle(c net.Conn, ip string) {
	defer c.Close()
	if !l.allow(ip) {
		return
	}
	defer func() { l.Lock(); l.rates[ip].live--; l.Unlock() }()
	c.SetDeadline(time.Now().Add(8 * time.Second))
	var req [13]byte
	if _, err := io.ReadFull(c, req[:]); err != nil {
		return
	}
	code := string(req[4:])
	op := string(req[:4])
	if op == "LBT1" {
		l.inspect(c, code)
		return
	}
	if op == "LBP2" || op == "LBW2" || op == "LBV1" || op == "LBU1" {
		l.personal(c, op, code)
		return
	}
	if op == "LBM1" || op == "LBC1" {
		l.member(c, op, code)
		return
	}
	if op == "LBP1" || op == "LBW1" {
		l.watch(c, op, code)
		return
	}
	if op == "LBL3" || op == "LBL2" || op == "LBL1" || op == "LBI1" || op == "LBD1" || op == "LBS1" {
		l.browse(c, op, code)
		return
	}
	if op != "LBG1" && op != "LBR1" && op != "LBR2" && op != "LBR3" {
		return
	}
	if code != "000000000" {
		if op != "LBR1" && op != "LBG1" {
			return
		}
		pass := ""
		if op == "LBG1" {
			pass = string(read(c, 4))
			if len(pass) != 4 {
				return
			}
		}
		l.Lock()
		p := l.rooms[code]
		if p != nil && (p.membership != nil || p.solo || p.playing || p.busy || !p.auth(pass)) {
			p = nil
		}
		if p != nil {
			if p.live == nil {
				delete(l.rooms, code)
			} else {
				p.playing = true
				p.meta = append([]byte{}, p.meta...)
				p.meta[68] = p.meta[68]&7 | 8
				clear(p.meta[36:68])
			}
			p.guest <- c
		}
		l.Unlock()
		if p == nil {
			c.Write([]byte{0})
			return
		}
		<-p.done
		return
	}
	if op == "LBG1" {
		return
	}
	p := &pairing{guest: make(chan net.Conn, 1), done: make(chan struct{}), files: make(chan request, 1)}
	if op == "LBR2" || op == "LBR3" {
		m := read(c, 70)
		if m == nil || m[69] == 0 || m[68]&0xc8 != 0 || be.Uint32(m) < 192 || be.Uint32(m) > 33554432 {
			return
		}
		name := read(c, int(m[69]))
		if name == nil || !utf8.Valid(name) || bytes.ContainsAny(name, "/\\:\x00\r\n") {
			return
		}
		n := read(c, 1)
		if n == nil || n[0] > 96 {
			return
		}
		title := read(c, int(n[0]))
		if title == nil || !utf8.Valid(title) || bytes.ContainsAny(title, "\x00\r\n") {
			return
		}
		pass := read(c, 4)
		if pass == nil {
			return
		}
		if m[68]&1 != 0 {
			for _, b := range pass {
				if b < '0' || b > '9' {
					return
				}
			}
			p.password = string(pass)
		}
		p.solo = m[68]&16 != 0
		p.roaming = m[68]&32 != 0
		if p.solo && (p.roaming || (op != "LBR3" && m[68]&4 == 0)) {
			return
		}
		if p.solo {
			clear(m[36:68])
		}
		if op == "LBR3" {
			m[68] &^= 4
		}
		if m[68]&4 != 0 {
			p.live = &broadcast{}
			if _, e := rand.Read(p.live.key[:]); e != nil {
				return
			}
		}
		if op == "LBR3" {
			p.membership = &membership{people: make(map[uint32]*person)}
			if _, err := rand.Read(p.secret[:]); err != nil {
				return
			}
			m[68] |= 64
		}
		p.meta = append(append(append(m, name...), n...), title...)
	}
	for {
		n, err := rand.Int(rand.Reader, big.NewInt(900000000))
		if err != nil {
			return
		}
		code = fmt.Sprint(n.Int64() + 100000000)
		l.Lock()
		if len(l.rooms) >= 64 {
			l.Unlock()
			return
		}
		if l.rooms[code] == nil {
			l.rooms[code] = p
			l.Unlock()
			break
		}
		l.Unlock()
	}
	defer func() {
		l.Lock()
		if l.rooms[code] == p {
			delete(l.rooms, code)
		}
		close(p.done)
		l.Unlock()
	}()
	if _, err := io.WriteString(c, code); err != nil {
		return
	}
	if p.live != nil && !send(c, p.live.key[:]) {
		return
	}
	if p.membership != nil && !send(c, p.secret[:]) {
		return
	}
	for {
		wait := 180 * time.Second
		if p.membership != nil || p.solo || p.roaming {
			wait = 8 * time.Hour
		}
		c.SetDeadline(time.Now().Add(wait))
		disconnected := make(chan struct{})
		go func() { var one [1]byte; c.Read(one[:]); close(disconnected) }()
		select {
		case <-disconnected:
			return
		case peer := <-p.guest:
			c.SetReadDeadline(time.Now())
			<-disconnected
			defer peer.Close()
			play(c, peer)
			return
		case r := <-p.files:
			c.SetReadDeadline(time.Now())
			<-disconnected
			ok := streamFiles(c, r, p.meta)
			l.Lock()
			p.busy = false
			l.Unlock()
			close(r.done)
			if !ok {
				return
			}
		}
	}
}

type request struct {
	c     net.Conn
	saves bool
	done  chan struct{}
}

var be = binary.BigEndian

func (p *pairing) auth(pass string) bool {
	if p.password == "" {
		return true
	}
	if p.attempts >= 12 {
		return false
	}
	if pass != p.password {
		p.attempts++
		return false
	}
	return true
}
func (l *lobby) browse(c net.Conn, op, code string) {
	pass := ""
	if op != "LBL1" && op != "LBL2" && op != "LBL3" {
		pass = string(read(c, 4))
		if len(pass) != 4 {
			return
		}
	}
	l.Lock()
	if op == "LBL1" || op == "LBL2" || op == "LBL3" {
		list := []byte{0}
		for id, p := range l.rooms {
			if (!p.busy || op == "LBL3") && len(p.meta) > 0 && ((op == "LBL3" && p.membership != nil) || (op == "LBL2" && p.membership == nil) || p.meta[68] < 16) {
				list[0]++
				list = append(list, id...)
				list = append(list, p.meta...)
				if op == "LBL3" {
					list = append(list, p.liveCount())
				}
			}
		}
		l.Unlock()
		send(c, list)
		return
	}
	p := l.rooms[code]
	if p == nil || (p.busy && op != "LBI1") || len(p.meta) == 0 || !p.auth(pass) {
		l.Unlock()
		send(c, []byte{0})
		return
	}
	if op == "LBI1" {
		msg := append([]byte{1}, p.meta...)
		l.Unlock()
		send(c, msg)
		return
	}
	saves := op == "LBS1"
	if (p.membership != nil && p.approved != 0) || p.solo || p.playing || p.downloads >= 4 || (saves && bytes.Equal(p.meta[36:68], make([]byte, 32))) {
		l.Unlock()
		send(c, []byte{0})
		return
	}
	p.busy = true
	p.downloads++
	r := request{c, saves, make(chan struct{})}
	p.files <- r
	l.Unlock()
	select {
	case <-p.done:
	case <-r.done:
	}
}

// Forward only the advertised ROM and optionally a bounded save bundle.
// Drain the remaining bytes if the downloader cancels, preserving framing.
func streamFiles(host net.Conn, r request, meta []byte) bool {
	until := time.Now().Add(240 * time.Second)
	host.SetDeadline(until)
	r.c.SetDeadline(until)
	if !send(r.c, append([]byte{1}, meta...)) {
		return true
	}
	cmd := byte(2)
	if r.saves {
		cmd = 3
	}
	if !send(host, []byte{cmd}) {
		return false
	}
	live := true
	copyBytes := func(n uint32) bool {
		buf := make([]byte, 32768)
		for n > 0 {
			part := buf[:min(uint32(len(buf)), n)]
			if _, e := io.ReadFull(host, part); e != nil {
				return false
			}
			live = live && send(r.c, part)
			n -= uint32(len(part))
		}
		return true
	}
	if !copyBytes(be.Uint32(meta)) {
		return false
	}
	if r.saves {
		h := read(host, 4)
		if h == nil || be.Uint32(h) > 5<<20 {
			return false
		}
		live = live && send(r.c, h)
		return copyBytes(be.Uint32(h))
	}
	return true
}

var le = binary.LittleEndian

func read(c net.Conn, n int) []byte {
	b := make([]byte, n)
	if _, e := io.ReadFull(c, b); e != nil {
		return nil
	}
	return b
}
func send(c net.Conn, b []byte) bool {
	if b == nil {
		return false
	}
	_, e := c.Write(b)
	return e == nil
}
func block(src, dst net.Conn, limit uint32) bool {
	h := read(src, 4)
	if h == nil || le.Uint32(h) > limit || !send(dst, h) {
		return false
	}
	_, e := io.CopyN(dst, src, int64(le.Uint32(h)))
	return e == nil
}
func play(a, b net.Conn) {
	limit := time.Now().Add(35 * time.Second)
	a.SetDeadline(limit)
	b.SetDeadline(limit)
	if !send(a, []byte{1}) || !send(b, []byte{1}) {
		return
	}
	hello := read(b, 8)
	if hello == nil || string(hello[:4]) != "GBA2" || !send(a, hello) {
		return
	}
	reply := read(a, 8)
	if reply == nil || !bytes.Equal(reply[4:], hello[4:]) || (string(reply[:4]) != "RFU2" && string(reply[:4]) != "GBA2") || !send(b, reply) {
		return
	}
	ha, hb := read(a, 32), read(b, 32)
	if !send(a, hb) || !send(b, ha) || !bytes.Equal(ha, hb) || !send(b, read(a, 8)) {
		return
	}
	for _, max := range []uint32{131088, 524288} {
		if !block(a, b, max) || !block(b, a, max) {
			return
		}
	}
	for i := 0; i < 8; i++ {
		left, right := read(a, 1), read(b, 1)
		if !send(a, right) || !send(b, left) {
			return
		}
	}
	// Both peers can pipeline inputs. Never wait for the reverse direction to forward a frame.
	done := make(chan struct{}, 2)
	forward := func(src, dst net.Conn) {
		defer func() { done <- struct{}{} }()
		var packet [12]byte
		start := time.Now()
		for i := uint32(0); i < 60*3600*8; i++ {
			if i%60 == 0 {
				if int64(i) > 180+time.Since(start).Milliseconds()*90/1000 {
					return
				}
				until := time.Now().Add(15 * time.Second)
				src.SetReadDeadline(until)
				dst.SetWriteDeadline(until)
			}
			if _, e := io.ReadFull(src, packet[:]); e != nil || le.Uint32(packet[:]) != i || le.Uint32(packet[4:]) > 1023 || !send(dst, packet[:]) {
				return
			}
		}
	}
	go forward(a, b)
	go forward(b, a)
	<-done
	a.Close()
	b.Close()
	<-done
}
func main() {
	addr := flag.String("listen", ":24443", "TCP endpoint")
	cert := flag.String("cert", "tls/server.crt", "certificate")
	key := flag.String("key", "tls/server.key", "private key")
	flag.Parse()
	pair, e := tls.LoadX509KeyPair(*cert, *key)
	if e != nil {
		log.Fatal(e)
	}
	config := &tls.Config{Certificates: []tls.Certificate{pair}, MinVersion: tls.VersionTLS12}
	listener, e := net.Listen("tcp4", *addr)
	if e != nil {
		log.Fatal(e)
	}
	l := newLobby()
	slots := make(chan struct{}, 192)
	log.Print("GBA relay ready")
	for {
		c, e := listener.Accept()
		if e != nil {
			log.Fatal(e)
		}
		ip, _, _ := net.SplitHostPort(c.RemoteAddr().String())
		select {
		case slots <- struct{}{}:
			go func() { defer func() { <-slots }(); l.handle(tls.Server(c, config), ip) }()
		default:
			c.Close()
		}
	}
}
