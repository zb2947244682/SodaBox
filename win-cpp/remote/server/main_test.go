package main

import (
	"context"
	"github.com/coder/websocket"
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func TestPairing(t *testing.T) {
	ctx, stop := context.WithTimeout(context.Background(), 4*time.Second)
	defer stop()
	s := httptest.NewServer(http.HandlerFunc(meet))
	defer s.Close()
	dial := func(role string) *websocket.Conn {
		c, _, err := websocket.Dial(ctx, "ws"+strings.TrimPrefix(s.URL, "http")+"?room="+strings.Repeat("a", 64)+"&role="+role, nil)
		if err != nil {
			t.Fatal(err)
		}
		t.Cleanup(func() { c.CloseNow() })
		return c
	}
	expect := func(c *websocket.Conn, v string) {
		_, data, err := c.Read(ctx)
		if err != nil || !strings.Contains(string(data), v) {
			t.Fatalf("expected %s, err %v", v, err)
		}
	}
	expect(dial("guest"), "unavailable")
	a := dial("host")
	expect(a, "waiting")
	expect(dial("host"), "unavailable")
	b := dial("guest")
	expect(b, "ready")
	expect(a, "ready")
	expect(dial("guest"), "unavailable")
	for _, conn := range []*websocket.Conn{a, b} {
		if err := conn.Write(ctx, websocket.MessageText, []byte("ping")); err != nil {
			t.Fatal(err)
		}
		expect(conn, "pong")
	}
	frame := "." + strings.Repeat("a", 64)
	if err := a.Write(ctx, websocket.MessageText, []byte(frame)); err != nil {
		t.Fatal(err)
	}
	expect(b, frame)
	b.CloseNow()
	if _, _, err := a.Read(ctx); err == nil || ctx.Err() != nil {
		t.Fatal("disconnect not propagated")
	}
}
func TestIsolation(t *testing.T) {
	var r routes
	makePeer := func(user, room, role string) *route {
		sock, addr, err := r.AllocatePacketConn("udp4", 0)
		if err != nil {
			t.Fatal(err)
		}
		t.Cleanup(func() { sock.Close(); broker.Lock(); delete(broker.users, user); broker.Unlock() })
		allocated(nil, nil, "", user, "", addr, 0)
		broker.Lock()
		broker.users[user] = &member{user: user, room: room, role: role, paired: true}
		broker.Unlock()
		return sock.(*route)
	}
	a := makePeer("a", "one", "host")
	b := makePeer("b", "one", "guest")
	c := makePeer("c", "two", "guest")
	if !linked(a, b) || linked(a, a) || linked(a, c) {
		t.Fatal("room mismatch")
	}
	send := func(ip net.IP, dst *route) {
		_, err := a.WriteTo([]byte("test"), &net.UDPAddr{IP: ip, Port: dst.port})
		if err != nil {
			t.Fatal(err)
		}
	}
	expect := func(dst *route, yes bool) {
		dst.SetReadDeadline(time.Now().Add(150 * time.Millisecond))
		buf := make([]byte, 128)
		n, _, err := dst.ReadFrom(buf)
		if (err == nil) != yes || yes && string(buf[:n]) != "test" {
			t.Fatalf("expected delivery=%t got %v", yes, err)
		}
	}
	send(virtual, b)
	expect(b, true)
	send(net.IPv4(127, 0, 0, 1), b)
	expect(b, false)
	send(virtual, c)
	expect(c, false)
	broker.Lock()
	delete(broker.users, "b")
	broker.Unlock()
	send(virtual, b)
	expect(b, false)
}
