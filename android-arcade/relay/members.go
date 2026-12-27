package main

import (
	"bytes"
	"crypto/rand"
	"net"
	"sort"
	"time"
)

// All membership mutations are serialized by the lobby mutex. No I/O under the lock.
type person struct {
	key    [16]byte
	live   *broadcast
	state  byte
	ticket uint32
}
type membership struct {
	owner          person
	secret         [16]byte
	people         map[uint32]*person
	next, approved uint32
}

func (m *membership) add(state byte) uint32 {
	m.next++
	m.people[m.next] = &person{state: state}
	return m.next
}
func (p *pairing) roster(me uint32) []byte {
	// 0 waiting, 1 independent, 2 linked, 3 watching. Owner always has ID zero.
	state := byte(0)
	if p.roaming || p.solo {
		state = 1
	}
	if p.playing {
		state = 2
	}
	if p.owner.live != nil {
		state |= 128
	}
	b := be.AppendUint32([]byte{4, byte(len(p.people) + 1)}, me)
	b = append(b, 0, 0, 0, 0, state, 0, 0, 0, 0)
	ids := make([]int, 0, len(p.people))
	for id := range p.people {
		ids = append(ids, int(id))
	}
	sort.Ints(ids)
	for _, uid := range ids {
		id := uint32(uid)
		v := p.people[id]
		b = be.AppendUint32(b, id)
		s := v.state
		if v.live != nil {
			s |= 128
		}
		b = append(b, s)
		b = be.AppendUint32(b, v.ticket)
	}
	return b
}
func (l *lobby) member(c net.Conn, op, id string) {
	owner := op == "LBC1"
	size := 36
	if owner {
		size = 16
	}
	key := read(c, size)
	if key == nil {
		return
	}
	l.Lock()
	p := l.rooms[id]
	if owner && p != nil && p.membership != nil && p.playing {
		for uid, v := range p.people {
			if v.state == 2 && bytes.Equal(key, v.key[:]) {
				l.Unlock()
				for {
					c.SetDeadline(time.Now().Add(8 * time.Second))
					if read(c, 4) == nil {
						return
					}
					l.Lock()
					if l.rooms[id] != p {
						l.Unlock()
						return
					}
					data := p.roster(uid)
					l.Unlock()
					if !send(c, data) {
						return
					}
					select {
					case <-p.done:
						return
					case <-time.After(100 * time.Millisecond):
					}
				}
			}
		}
	}
	if p == nil || p.membership == nil || (owner && !bytes.Equal(key, p.secret[:])) ||
		(!owner && (!p.auth(string(key[:4])) || !bytes.Equal(key[4:], p.meta[4:36]) || len(p.people) >= 24)) {
		l.Unlock()
		send(c, []byte{0})
		return
	}
	var me uint32
	var token [16]byte
	if !owner {
		me = p.add(1)
		if _, err := rand.Read(p.people[me].key[:]); err != nil {
			delete(p.people, me)
			l.Unlock()
			return
		}
		token = p.people[me].key
	}
	l.Unlock()
	if !owner {
		defer func() {
			l.Lock()
			if t := p.people[me].ticket; t != 0 && p.approved == t {
				p.approved = 0
			}
			if b := p.people[me].live; b != nil {
				close(b.end)
			}
			delete(p.people, me)
			l.Unlock()
		}()
		if !send(c, append([]byte{7}, token[:]...)) {
			return
		}
	}
	for {
		c.SetDeadline(time.Now().Add(8 * time.Second))
		cmd := read(c, 4)
		if cmd == nil {
			return
		}
		value := be.Uint32(cmd)
		l.Lock()
		if l.rooms[id] != p {
			l.Unlock()
			return
		}
		if !p.playing {
			if owner {
				if value != 0 && p.approved == 0 {
					for _, v := range p.people {
						if v.ticket == value {
							p.approved = value
							break
						}
					}
				}
			} else {
				v := p.people[me]
				switch value {
				case 1:
					if v.ticket == 0 {
						p.next++
						v.ticket = p.next
					}
				case 2:
					if v.ticket == p.approved {
						p.approved = 0
					}
					v.ticket = 0
				case 0:
				default:
					l.Unlock()
					return
				}
				// Only this member's next live poll can transfer its socket to the game.
				if v.ticket != 0 && p.approved == v.ticket && !p.busy {
					p.playing = true
					v.state = 2
					for _, other := range p.people {
						other.ticket = 0
					}
					p.meta = append([]byte{}, p.meta...)
					p.meta[68] = p.meta[68]&83 | 8
					clear(p.meta[36:68])
					p.guest <- c
					l.Unlock()
					<-p.done
					return
				}
			}
		}
		data := p.roster(me)
		l.Unlock()
		if !send(c, data) {
			return
		}
		select {
		case <-p.done:
			return
		case <-time.After(100 * time.Millisecond):
		}
	}
}

func (m *membership) liveCount() byte {
	n := byte(0)
	if m.owner.live != nil {
		n++
	}
	for _, v := range m.people {
		if v.live != nil {
			n++
		}
	}
	return n
}
func (l *lobby) inspect(c net.Conn, id string) {
	pass := read(c, 4)
	if pass == nil {
		return
	}
	l.Lock()
	p := l.rooms[id]
	if p == nil || p.membership == nil || !p.auth(string(pass)) || len(p.people) >= 24 {
		l.Unlock()
		send(c, []byte{0})
		return
	}
	me := p.add(4)
	l.Unlock()
	defer func() { l.Lock(); delete(p.people, me); l.Unlock() }()
	for {
		c.SetDeadline(time.Now().Add(10 * time.Second))
		l.Lock()
		if l.rooms[id] != p {
			l.Unlock()
			return
		}
		data := p.roster(me)
		l.Unlock()
		if !send(c, data) || read(c, 1) == nil {
			return
		}
		select {
		case <-p.done:
			return
		case <-time.After(500 * time.Millisecond):
		}
	}
}
func (l *lobby) personal(c net.Conn, op, id string) {
	upload := op == "LBU1"
	replay := op == "LBV1"
	pub := op == "LBP2" || upload
	n := 8
	if pub {
		n = 16
	}
	key := read(c, n)
	if key == nil {
		return
	}
	l.Lock()
	p := l.rooms[id]
	var who *person
	if p != nil && p.membership != nil {
		if pub {
			if bytes.Equal(key, p.secret[:]) {
				who = &p.owner
			}
			for _, v := range p.people {
				if v.state <= 2 && bytes.Equal(key, v.key[:]) {
					who = v
				}
			}
		} else if p.auth(string(key[:4])) && len(p.people) < 24 {
			uid := be.Uint32(key[4:])
			who = p.people[uid]
			if uid == 0 {
				who = &p.owner
			}
		}
	}
	independent := who != nil && who.state == 1
	if who != nil && who == &p.owner {
		independent = !p.playing && (p.solo || p.roaming)
	}
	if upload {
		if who == nil || who.live == nil || who.live.inputs != nil || !independent {
			l.Unlock()
			send(c, []byte{0})
			return
		}
		b := who.live
		stream := &replayStream{end: make(chan struct{}), wait: make(map[*subscriber]bool)}
		b.inputs = stream
		l.Unlock()
		defer func() { l.Lock(); b.inputs = nil; close(stream.end); l.Unlock() }()
		if send(c, []byte{1}) {
			stream.capture(c, p.done, b.end)
		}
		return
	}
	if who == nil || pub == (who.live != nil) || (replay && (!independent || who.live.inputs == nil)) {
		l.Unlock()
		send(c, []byte{0})
		return
	}
	var viewer uint32
	if pub {
		who.live = &broadcast{end: make(chan struct{})}
	} else {
		who.live.Lock()
		if who.live.viewers+who.live.replays >= 8 {
			who.live.Unlock()
			l.Unlock()
			send(c, []byte{0})
			return
		}
		if replay {
			who.live.replays++
		} else {
			who.live.viewers++
			audience.Add(1)
		}
		who.live.Unlock()
		viewer = p.add(3)
	}
	b := who.live
	inputs := b.inputs
	l.Unlock()
	defer func() {
		l.Lock()
		defer l.Unlock()
		if pub {
			if who.live == b {
				who.live = nil
				select {
				case <-b.end:
				default:
					close(b.end)
				}
			}
		} else {
			delete(p.people, viewer)
			b.Lock()
			if replay {
				b.replays--
			} else {
				b.viewers--
				audience.Add(-1)
			}
			b.Unlock()
		}
	}()
	if !send(c, []byte{1}) {
		return
	}
	if pub {
		b.capture(c, p.done)
	} else if replay {
		inputs.view(c, p.done, b.end)
	} else {
		b.view(c, p.done)
	}
}
