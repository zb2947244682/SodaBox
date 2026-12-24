package main

import (
	"errors"
	"github.com/pion/turn/v4"
	"net"
	"sync"
	"time"
)

// Both TURN candidates terminate here. Never forward arbitrary traffic to an IP supplied by a peer.
var virtual = net.IPv4(192, 0, 2, 42)

type routes struct{}

var table = struct {
	sync.Mutex
	peers map[int]*route
}{peers: make(map[int]*route)}

type route struct {
	net.PacketConn
	port   int
	user   string
	window time.Time
	used   int
}

func (routes) Validate() error { return nil }
func (routes) AllocateConn(string, int) (net.Conn, net.Addr, error) {
	return nil, nil, errors.New("unsupported")
}
func (routes) AllocatePacketConn(_ string, requested int) (net.PacketConn, net.Addr, error) {
	if requested != 0 {
		return nil, nil, errors.New("reserved ports disabled")
	}
	c, err := net.ListenUDP("udp4", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		return nil, nil, err
	}
	p := c.LocalAddr().(*net.UDPAddr).Port
	r := &route{PacketConn: c, port: p}
	table.Lock()
	table.peers[p] = r
	table.Unlock()
	return r, &net.UDPAddr{IP: virtual, Port: p}, nil
}
func (r *route) Close() error {
	table.Lock()
	if table.peers[r.port] == r {
		delete(table.peers, r.port)
	}
	table.Unlock()
	return r.PacketConn.Close()
}
func canAllocate(user string) bool {
	table.Lock()
	defer table.Unlock()
	count := 0
	for _, v := range table.peers {
		if v.user == user {
			count++
		}
	}
	return count < 6 && len(table.peers) < 96
}
func allocated(_, _ net.Addr, _, user, _ string, a net.Addr, _ int) {
	table.Lock()
	defer table.Unlock()
	if v := table.peers[a.(*net.UDPAddr).Port]; v != nil {
		v.user = user
	}
}
func linked(a, b *route) bool {
	if a == nil || b == nil || a == b {
		return false
	}
	broker.Lock()
	defer broker.Unlock()
	x, y := broker.users[a.user], broker.users[b.user]
	return x != nil && y != nil && x.room == y.room && x.role != y.role && x.paired && y.paired
}
func (r *route) WriteTo(data []byte, addr net.Addr) (int, error) {
	a, ok := addr.(*net.UDPAddr)
	if !ok || !a.IP.Equal(virtual) {
		return len(data), nil
	}
	table.Lock()
	defer table.Unlock()
	dst := table.peers[a.Port]
	if !linked(r, dst) {
		return len(data), nil
	}
	if time.Since(r.window) >= time.Second {
		r.used = 0
		r.window = time.Now()
	}
	if r.used+len(data) > 512*1024 {
		return len(data), nil
	}
	r.used += len(data)
	return r.PacketConn.WriteTo(data, dst.PacketConn.LocalAddr())
}
func (r *route) ReadFrom(buf []byte) (int, net.Addr, error) {
	for {
		n, a, err := r.PacketConn.ReadFrom(buf)
		if err != nil {
			return 0, nil, err
		}
		port := a.(*net.UDPAddr).Port
		table.Lock()
		ok := linked(r, table.peers[port])
		table.Unlock()
		if ok {
			return n, &net.UDPAddr{IP: virtual, Port: port}, nil
		}
	}
}

var _ turn.RelayAddressGenerator = routes{}
