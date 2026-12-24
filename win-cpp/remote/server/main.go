// Soda session broker. Screen contents and input never go through the signaling channel.
package main

import (
	"context"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"github.com/coder/websocket"
	"github.com/pion/turn/v4"
	"log"
	"net"
	"net/http"
	"os"
	"regexp"
	"sync"
	"time"
)

const realm = "soda"

var roomPattern = regexp.MustCompile("^[a-f0-9]{64}$")

type member struct {
	ws                     *websocket.Conn
	room, role, user, pass string
	paired                 bool
}

var broker = struct {
	sync.Mutex
	rooms map[string]map[string]*member
	users map[string]*member
}{rooms: make(map[string]map[string]*member), users: make(map[string]*member)}

func token() string {
	v := make([]byte, 24)
	if _, err := rand.Read(v); err != nil {
		panic(err)
	}
	return hex.EncodeToString(v)
}
func (p *member) emit(data []byte) error {
	ctx, cancel := context.WithTimeout(context.Background(), 6*time.Second)
	defer cancel()
	return p.ws.Write(ctx, websocket.MessageText, data)
}
func (p *member) notice(kind string) error {
	msg, _ := json.Marshal(map[string]string{"event": kind, "username": p.user, "credential": p.pass})
	return p.emit(msg)
}
func (p *member) remove() {
	broker.Lock()
	peers := broker.rooms[p.room]
	if peers[p.role] != p {
		broker.Unlock()
		return
	}
	delete(peers, p.role)
	delete(broker.users, p.user)
	var other *member
	for _, m := range peers {
		if m.paired {
			other = m
			delete(broker.users, m.user)
			delete(peers, m.role)
		}
	}
	if len(peers) == 0 {
		delete(broker.rooms, p.room)
	}
	broker.Unlock()
	if other != nil {
		other.ws.CloseNow()
	}
}
func meet(w http.ResponseWriter, r *http.Request) {
	q := r.URL.Query()
	room, role := q.Get("room"), q.Get("role")
	if !roomPattern.MatchString(room) || (role != "host" && role != "guest") {
		http.Error(w, "invalid", 400)
		return
	}
	ws, err := websocket.Accept(w, r, &websocket.AcceptOptions{OriginPatterns: []string{"127.0.0.1:*", "localhost:*", "127.0.0.1"}})
	if err != nil {
		return
	}
	defer ws.CloseNow()
	ws.SetReadLimit(128 << 10)
	p := &member{ws: ws, room: room, role: role, user: token(), pass: token()}
	broker.Lock()
	peers := broker.rooms[room]
	if len(broker.users) >= 128 || peers[role] != nil || (role == "guest" && peers["host"] == nil) {
		broker.Unlock()
		p.notice("unavailable")
		return
	}
	if peers == nil {
		peers = make(map[string]*member)
		broker.rooms[room] = peers
	}
	peers[role] = p
	broker.users[p.user] = p
	host := peers["host"]
	if role == "guest" {
		host.paired = true
		p.paired = true
	}
	broker.Unlock()
	defer p.remove()
	if role == "guest" {
		if p.notice("ready") != nil || host.notice("ready") != nil {
			return
		}
	} else if p.notice("waiting") != nil {
		return
	}
	ctx, cancel := context.WithTimeout(r.Context(), 8*time.Hour)
	defer cancel()
	start := time.Now()
	var count int
	for {
		readCtx, stop := context.WithTimeout(ctx, 50*time.Second)
		kind, b, err := ws.Read(readCtx)
		stop()
		if err != nil || kind != websocket.MessageText {
			return
		}
		if time.Since(start) > time.Minute {
			start = time.Now()
			count = 0
		}
		count++
		if count > 180 {
			return
		}
		if string(b) == "ping" {
			if p.emit([]byte("pong")) != nil {
				return
			}
			continue
		}
		if len(b) < 40 || len(b) > 128<<10 || b[0] != '.' {
			return
		}
		broker.Lock()
		other := peers["guest"]
		if role == "guest" {
			other = peers["host"]
		}
		paired := p.paired && other != nil
		broker.Unlock()
		if !paired || other.emit(b) != nil {
			return
		}
	}
}
func startTURN(addr string) (*turn.Server, error) {
	listener, err := net.Listen("tcp4", addr)
	if err != nil {
		return nil, err
	}
	udp, err := net.ListenPacket("udp4", addr)
	if err != nil {
		listener.Close()
		return nil, err
	}
	allowed := func(_ net.Addr, ip net.IP) bool { return ip.Equal(virtual) }
	return turn.NewServer(turn.ServerConfig{
		Realm: realm,
		AuthHandler: func(user, domain string, src net.Addr) ([]byte, bool) {
			broker.Lock()
			defer broker.Unlock()
			p := broker.users[user]
			if p == nil || !p.paired || domain != realm {
				return nil, false
			}
			return turn.GenerateAuthKey(user, realm, p.pass), true
		},
		QuotaHandler:      func(user, _ string, _ net.Addr) bool { return canAllocate(user) },
		EventHandler:      turn.EventHandler{OnAllocationCreated: allocated},
		ListenerConfigs:   []turn.ListenerConfig{{Listener: listener, RelayAddressGenerator: routes{}, PermissionHandler: allowed}},
		PacketConnConfigs: []turn.PacketConnConfig{{PacketConn: udp, RelayAddressGenerator: routes{}, PermissionHandler: allowed}},
	})
}
func main() {
	ip := os.Getenv("BIND_IP")
	if ip == "" {
		ip = "127.0.0.1"
	}
	t, err := startTURN(net.JoinHostPort(ip, "18016"))
	if err != nil {
		log.Fatal(err)
	}
	defer t.Close()
	mux := http.NewServeMux()
	mux.HandleFunc("/meet", meet)
	mux.HandleFunc("/health", func(w http.ResponseWriter, _ *http.Request) { w.Write([]byte("soda-meet-1")) })
	s := http.Server{Addr: net.JoinHostPort(ip, "18017"), Handler: mux, ReadHeaderTimeout: 5 * time.Second, IdleTimeout: 30 * time.Second, MaxHeaderBytes: 8192}
	log.Fatal(s.ListenAndServe())
}
