package main

import (
	"bytes"
	"image/jpeg"
	"net"
	"sync"
	"sync/atomic"
	"time"
)

// Divide a common egress budget across concurrent viewer connections.
var audience atomic.Int32

// One publisher per personal stream. Viewers read the latest immutable frame independently.
type broadcast struct {
	end chan struct{}
	key [16]byte
	sync.Mutex
	inputs    *replayStream // guarded by lobby lock
	publisher bool
	viewers   int
	replays   int
	latest    []byte
}

func (l *lobby) watch(c net.Conn, op, id string) {
	publish := op == "LBP1"
	n := 4
	if publish {
		n = 16
	}
	key := read(c, n)
	if key == nil {
		return
	}
	l.Lock()
	p := l.rooms[id]
	if p == nil || (!p.playing && !p.solo && !p.roaming) || p.live == nil ||
		(publish && !bytes.Equal(key, p.live.key[:])) || (!publish && !p.auth(string(key))) {
		l.Unlock()
		send(c, []byte{0})
		return
	}
	l.Unlock()
	b := p.live
	b.Lock()
	if publish && b.publisher || !publish && b.viewers >= 8 {
		b.Unlock()
		send(c, []byte{0})
		return
	}
	if publish {
		b.publisher = true
	} else {
		b.viewers++
		audience.Add(1)
	}
	b.Unlock()
	defer func() {
		b.Lock()
		defer b.Unlock()
		if publish {
			b.publisher = false
			b.latest = nil
		} else {
			b.viewers--
			audience.Add(-1)
		}
	}()
	if !send(c, []byte{1}) {
		return
	}
	if publish {
		b.capture(c, p.done)
	} else {
		b.view(c, p.done)
	}
}

func (b *broadcast) capture(c net.Conn, done <-chan struct{}) {
	delay := time.Duration(0)
	for {
		select {
		case <-b.end:
			return
		case <-done:
			return
		case <-time.After(delay):
		}
		b.Lock()
		people := b.viewers
		b.Unlock()
		c.SetDeadline(time.Now().Add(6 * time.Second))
		if people == 0 {
			if !send(c, []byte{0}) {
				return
			}
			delay = 400 * time.Millisecond
			continue
		}
		start := time.Now()
		if !send(c, []byte{1}) {
			return
		}
		h := read(c, 4)
		if h == nil || be.Uint32(h) > 65536 {
			return
		}
		if be.Uint32(h) == 0 {
			delay = 40 * time.Millisecond
			continue
		}
		jpg := read(c, int(be.Uint32(h)))
		if jpg == nil {
			return
		}
		cfg, e := jpeg.DecodeConfig(bytes.NewReader(jpg))
		if e != nil || cfg.Width != 240 || cfg.Height != 160 {
			return
		}
		b.Lock()
		b.latest = append(h, jpg...)
		b.Unlock()
		// Reserve capacity for game input and TLS overhead.
		delay = min(5*time.Second, max(66*time.Millisecond, time.Duration(len(jpg)*max(people, int(audience.Load())))*time.Second/240000)) - time.Since(start)
	}
}

func (b *broadcast) view(c net.Conn, done <-chan struct{}) {
	var last []byte
	lastSent := time.Now()
	for {
		select {
		case <-b.end:
			return
		case <-done:
			return
		case <-time.After(16 * time.Millisecond):
		}
		b.Lock()
		frame := b.latest
		b.Unlock()
		if time.Since(lastSent) > 9*time.Second {
			return
		}
		if frame == nil || (last != nil && &last[0] == &frame[0]) {
			continue
		}
		c.SetDeadline(time.Now().Add(6 * time.Second))
		if !send(c, frame) || !bytes.Equal(read(c, 1), []byte{1}) {
			return
		}
		last = frame
		lastSent = time.Now()
	}
}
