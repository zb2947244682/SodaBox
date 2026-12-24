package main

import (
	"net"
	"sync"
	"time"
)

// Each join takes a new checkpoint. Only simultaneous waiters share it;
// existing viewers continue receiving the input timeline without rewinding.
type subscriber struct {
	out  chan []byte
	slow chan struct{}
}
type replayStream struct {
	sync.Mutex
	end  chan struct{}
	wait map[*subscriber]bool
}

func (r *replayStream) view(c net.Conn, done, off <-chan struct{}) {
	s := &subscriber{make(chan []byte, 128), make(chan struct{})}
	r.Lock()
	r.wait[s] = true
	r.Unlock()
	defer func() { r.Lock(); delete(r.wait, s); r.Unlock() }()
	for {
		select {
		case <-r.end:
			return
		case <-done:
			return
		case <-off:
			return
		case <-s.slow:
			return
		case <-time.After(10 * time.Second):
			return
		case data := <-s.out:
			c.SetWriteDeadline(time.Now().Add(10 * time.Second))
			if !send(c, data) {
				return
			}
		}
	}
}

var replaySlots = make(chan struct{}, 8)

func (r *replayStream) capture(c net.Conn, done, off <-chan struct{}) {
	delay := time.Duration(0)
	for {
		select {
		case <-done:
			return
		case <-off:
			return
		case <-time.After(delay):
		}
		r.Lock()
		var cmd byte
		batch := make(map[*subscriber]bool)
		for s, pending := range r.wait {
			if pending {
				batch[s] = true
				cmd = 2
			} else if cmd == 0 {
				cmd = 1
			}
		}
		r.Unlock()
		c.SetDeadline(time.Now().Add(8 * time.Second))
		if !send(c, []byte{cmd}) {
			return
		}
		if cmd == 0 {
			delay = 250 * time.Millisecond
			continue
		}
		delay = 25 * time.Millisecond
		h := read(c, 4)
		if h == nil {
			return
		}
		n := int(be.Uint32(h))
		if n == 0 {
			continue
		}
		if n < 5 || n > 1500000 {
			return
		}
		kind := read(c, 1)
		if kind == nil {
			return
		}
		if kind[0] == 2 {
			if cmd != 2 || n < 14 {
				return
			}
			select {
			case replaySlots <- struct{}{}:
			default:
				return
			}
		} else if kind[0] != 1 || (n-5)%6 != 0 || n > 5+600*6 {
			return
		}
		payload := read(c, n-1)
		if kind[0] == 2 {
			<-replaySlots
		}
		if payload == nil {
			return
		}
		packet := append(append(h, kind...), payload...)
		r.Lock()
		for s, pending := range r.wait {
			if kind[0] == 2 {
				if !batch[s] {
					continue
				}
				r.wait[s] = false
			} else if pending {
				continue
			}
			select {
			case s.out <- packet:
			default:
				delete(r.wait, s)
				close(s.slow)
			}
		}
		r.Unlock()
	}
}
