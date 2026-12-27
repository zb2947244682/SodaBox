package main

import (
	"bytes"
	"image"
	"image/jpeg"
	"net"
	"testing"
	"time"
)

func pair(t *testing.T, l *lobby) net.Conn {
	c, s := net.Pipe()
	c.SetDeadline(time.Now().Add(4 * time.Second))
	go l.handle(s, "test")
	t.Cleanup(func() { c.Close() })
	return c
}
func expect(t *testing.T, c net.Conn, b []byte) {
	t.Helper()
	if got := read(c, len(b)); !bytes.Equal(got, b) {
		t.Fatalf("got %x want %x", got, b)
	}
}
func TestRooms(t *testing.T) {
	l := newLobby()
	a, b := pair(t, l), pair(t, l)
	send(a, []byte("LBR1000000000"))
	id := read(a, 9)
	if id == nil || id[0] == '0' {
		t.Fatal("missing room")
	}
	send(b, append([]byte("LBR1"), id...))
	expect(t, a, []byte{1})
	expect(t, b, []byte{1})
	c := pair(t, l)
	send(c, append([]byte("LBR1"), id...))
	expect(t, c, []byte{0})
	exchange := func(src, dst net.Conn, data []byte) {
		t.Helper()
		if !send(src, data) {
			t.Fatal("send")
		}
		expect(t, dst, data)
	}
	exchange(b, a, []byte("GBA21234"))
	exchange(a, b, []byte("RFU21234"))
	hash := make([]byte, 32)
	send(a, hash)
	send(b, hash)
	expect(t, a, hash)
	expect(t, b, hash)
	exchange(a, b, make([]byte, 8))
	for i := 0; i < 2; i++ {
		exchange(a, b, make([]byte, 4))
		exchange(b, a, make([]byte, 4))
	}
	for i := 0; i < 8; i++ {
		v := []byte{byte(i)}
		send(a, v)
		send(b, v)
		expect(t, a, v)
		expect(t, b, v)
	}
	for i := 0; i < 120; i++ {
		p := make([]byte, 12)
		le.PutUint32(p, uint32(i))
		exchange(a, b, p)
		exchange(b, a, p)
	}
	send(a, make([]byte, 12))
	if read(b, 1) != nil {
		t.Fatal("accepted replayed frame")
	}
}
func TestMissing(t *testing.T) {
	c := pair(t, newLobby())
	send(c, []byte("LBR1123456789"))
	expect(t, c, []byte{0})
}
func TestLobby(t *testing.T) {
	for _, locked := range []byte{0, 1} {
		l := newLobby()
		a := pair(t, l)
		meta := make([]byte, 70)
		be.PutUint32(meta, 192)
		meta[68] = locked
		meta[69] = 5
		meta = append(meta, "a.gba"...)
		if locked == 1 {
			meta[36] = 1
		}
		meta = append(meta, 1, 65)
		send(a, append([]byte("LBR2000000000"), append(meta, "0421"...)...))
		id := read(a, 9)
		if len(id) != 9 {
			t.Fatal("room")
		}
		b := pair(t, l)
		send(b, []byte("LBL1000000000"))
		expect(t, b, []byte{1})
		{
			expect(t, b, id)
			expect(t, b, meta)
		}
		if locked == 1 {
			for _, op := range []string{"LBI1", "LBD1", "LBS1", "LBG1", "LBR1"} {
				bad := pair(t, l)
				msg := op + string(id)
				if op != "LBR1" {
					msg += "9999"
				}
				send(bad, []byte(msg))
				expect(t, bad, []byte{0})
			}
		}
		c := pair(t, l)
		send(c, []byte("LBS1"+string(id)+"0421"))
		cmd := byte(3)
		if locked == 0 {
			expect(t, c, []byte{0})
			c = pair(t, l)
			send(c, []byte("LBD1"+string(id)+"0421"))
			cmd = 2
		}
		expect(t, c, append([]byte{1}, meta...))
		expect(t, a, []byte{cmd})
		data := make([]byte, 192)
		if locked == 1 {
			data = append(data, 0, 0, 0, 1, 42)
		}
		go send(a, data)
		expect(t, c, data)
		c.SetReadDeadline(time.Now().Add(time.Second))
		read(c, 1)
		d := pair(t, l)
		send(d, []byte("LBG1"+string(id)+"0421"))
		expect(t, a, []byte{1})
		expect(t, d, []byte{1})
	}
}
func TestSpectators(t *testing.T) {
	l := newLobby()
	p := &pairing{password: "0032", playing: true, live: &broadcast{}, done: make(chan struct{})}
	defer close(p.done)
	l.rooms["123456789"] = p
	bad := pair(t, l)
	send(bad, []byte("LBW11234567891111"))
	expect(t, bad, []byte{0})
	var audience []net.Conn
	for i := 0; i < 9; i++ {
		c := pair(t, l)
		send(c, []byte("LBW11234567890032"))
		if i == 8 {
			expect(t, c, []byte{0})
			continue
		}
		expect(t, c, []byte{1})
		audience = append(audience, c)
	}
	host := pair(t, l)
	send(host, append([]byte("LBP1123456789"), p.live.key[:]...))
	expect(t, host, []byte{1})
	buf := new(bytes.Buffer)
	jpeg.Encode(buf, image.NewRGBA(image.Rect(0, 0, 240, 160)), nil)
	h := make([]byte, 4)
	be.PutUint32(h, uint32(buf.Len()))
	frame := append(h, buf.Bytes()...)
	for i := 0; i < 2; i++ {
		expect(t, host, []byte{1})
		send(host, frame)
		for _, c := range audience[i:] {
			expect(t, c, frame)
			if c != audience[0] {
				send(c, []byte{1})
			}
		}
	}
}

func TestSolo(t *testing.T) {
	l := newLobby()
	a := pair(t, l)
	m := make([]byte, 70)
	be.PutUint32(m, 192)
	m[68] = 20
	m[69] = 5
	m = append(m, "a.gba"...)
	m = append(m, 0)
	send(a, append([]byte("LBR2000000000"), append(m, "----"...)...))
	id := read(a, 9)
	if read(a, 16) == nil {
		t.Fatal("key")
	}
	b := pair(t, l)
	send(b, []byte("LBL2000000000"))
	expect(t, b, []byte{1})
	expect(t, b, id)
	expect(t, b, m)
	for _, op := range []string{"LBD1", "LBG1", "LBS1"} {
		c := pair(t, l)
		send(c, []byte(op+string(id)+"----"))
		expect(t, c, []byte{0})
	}
	c := pair(t, l)
	send(c, []byte("LBW1"+string(id)+"----"))
	expect(t, c, []byte{1})
}

func TestMembership(t *testing.T) {
	l := newLobby()
	a := pair(t, l)
	meta := make([]byte, 70)
	be.PutUint32(meta, 192)
	meta[68] = 32
	meta[69] = 5
	send(a, append([]byte("LBR3000000000"), append(meta, "a.gba\x00----"...)...))
	id := string(read(a, 9))
	key := read(a, 16)
	host := pair(t, l)
	send(host, append([]byte("LBC1"+id), key...))
	join := func(hash byte) net.Conn {
		b := pair(t, l)
		h := make([]byte, 32)
		h[0] = hash
		send(b, append([]byte("LBM1"+id+"----"), h...))
		if hash == 0 {
			expect(t, b, []byte{7})
			read(b, 16)
		}
		return b
	}
	wrong := join(1)
	expect(t, wrong, []byte{0})
	legacy := pair(t, l)
	send(legacy, []byte("LBG1"+id+"----"))
	expect(t, legacy, []byte{0})
	poll := func(c net.Conn, n uint32) map[uint32]uint32 {
		t.Helper()
		send(c, be.AppendUint32(nil, n))
		expect(t, c, []byte{4})
		header := read(c, 5)
		if header == nil {
			t.Fatal("header")
		}
		m := map[uint32]uint32{}
		for i := 0; i < int(header[0]); i++ {
			v := read(c, 9)
			m[be.Uint32(v)] = be.Uint32(v[5:])
		}
		return m
	}
	b := join(0)
	first := poll(b, 1)[1]
	if first == 0 {
		t.Fatal("missing invitation")
	}
	d := join(0)
	other := poll(d, 1)[3]
	if other == 0 || len(poll(host, 0)) != 3 {
		t.Fatal("multiple")
	}
	poll(b, 2)
	next := poll(b, 1)[1]
	if next == 0 || next == first {
		t.Fatal("stale")
	}
	poll(host, first)
	poll(b, 0)
	d.Close()
	for i := 0; i < 6; i++ {
		if len(poll(host, 0)) == 2 {
			break
		}
	}
	if len(poll(host, next)) != 2 {
		t.Fatal("leave")
	}
	send(b, make([]byte, 4))
	expect(t, a, []byte{1})
	expect(t, b, []byte{1})
}

func TestPersonalStreams(t *testing.T) {
	l := newLobby()
	host := pair(t, l)
	meta := make([]byte, 70)
	be.PutUint32(meta, 192)
	meta[68] = 33
	meta[69] = 5
	send(host, append([]byte("LBR3000000000"), append(meta, "a.gba\x00"+"0421"...)...))
	id := string(read(host, 9))
	key := read(host, 16)
	guest := pair(t, l)
	send(guest, append([]byte("LBM1"+id+"0421"), make([]byte, 32)...))
	expect(t, guest, []byte{7})
	second := read(guest, 16)
	publish := func(token []byte) net.Conn {
		c := pair(t, l)
		send(c, append([]byte("LBP2"+id), token...))
		expect(t, c, []byte{1})
		return c
	}
	a := publish(key)
	b := publish(second)
	list := pair(t, l)
	send(list, []byte("LBL3000000000"))
	expect(t, list, []byte{1})
	if data := read(list, 9+70+5+1+1); data == nil || data[len(data)-1] != 2 {
		t.Fatal("count")
	}
	inspect := pair(t, l)
	send(inspect, []byte("LBT1"+id+"0421"))
	expect(t, inspect, []byte{4, 3})
	read(inspect, 4)
	for i := 0; i < 2; i++ {
		if data := read(inspect, 9); data == nil || data[4] != 129 {
			t.Fatal("not live")
		}
	}
	wrong := pair(t, l)
	send(wrong, be.AppendUint32([]byte("LBW2"+id+"1234"), 1))
	expect(t, wrong, []byte{0})
	viewer := pair(t, l)
	send(viewer, be.AppendUint32([]byte("LBW2"+id+"0421"), 1))
	expect(t, viewer, []byte{1})
	expect(t, a, []byte{0})
	for {
		x := read(b, 1)
		if x == nil {
			t.Fatal("stream")
		}
		if x[0] == 1 {
			break
		}
	}
	buf := new(bytes.Buffer)
	jpeg.Encode(buf, image.NewRGBA(image.Rect(0, 0, 240, 160)), nil)
	frame := append(be.AppendUint32(nil, uint32(buf.Len())), buf.Bytes()...)
	send(b, frame)
	expect(t, viewer, frame)
	guest.Close()
	for i := 0; i < 20; i++ {
		l.Lock()
		n := l.rooms[id].liveCount()
		l.Unlock()
		if n == 1 {
			return
		}
		time.Sleep(10 * time.Millisecond)
	}
	t.Fatal("ghost broadcast")
}
