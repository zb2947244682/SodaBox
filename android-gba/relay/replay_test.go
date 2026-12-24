package main

import (
	"bytes"
	"net"
	"testing"
)

func TestReplayJoin(t *testing.T) {
	l := newLobby()
	host := pair(t, l)
	meta := make([]byte, 70)
	be.PutUint32(meta, 192)
	meta[68] = 33
	meta[69] = 5
	send(host, append([]byte("LBR3000000000"), append(meta, "a.gba\x00"+"0421"...)...))
	id := string(read(host, 9))
	key := read(host, 16)
	jpeg := pair(t, l)
	send(jpeg, append([]byte("LBP2"+id), key...))
	expect(t, jpeg, []byte{1})
	join := func(pass string, ok byte) net.Conn {
		v := pair(t, l)
		send(v, be.AppendUint32([]byte("LBV1"+id+pass), 0))
		expect(t, v, []byte{ok})
		return v
	}
	join("0421", 0)
	bad := pair(t, l)
	send(bad, append([]byte("LBU1"+id), make([]byte, 16)...))
	expect(t, bad, []byte{0})
	pub := pair(t, l)
	send(pub, append([]byte("LBU1"+id), key...))
	expect(t, pub, []byte{1, 0})
	join("1234", 0)
	frame := func(kind byte, n byte) []byte {
		size := 11
		if kind == 2 {
			size = 14
		}
		packet := append(be.AppendUint32(nil, uint32(size)), kind)
		packet = append(packet, bytes.Repeat([]byte{n}, size-1)...)
		for {
			cmd := read(pub, 1)
			if cmd == nil {
				t.Fatal("timeout")
			}
			if cmd[0] == kind {
				break
			}
			if cmd[0] == 1 {
				send(pub, make([]byte, 4))
			} else if cmd[0] != 0 {
				t.Fatal("unexpected request")
			}
		}
		send(pub, packet)
		return packet
	}
	a := join("0421", 1)
	expect(t, a, frame(2, 1))
	expect(t, a, frame(1, 2))
	b := join("0421", 1)
	expect(t, b, frame(2, 3))
	expect(t, jpeg, []byte{0, 0}) // no JPEG traffic when everyone replays
	data := frame(1, 4)
	expect(t, b, data)
	expect(t, a, data)
	pub.Close()
	if read(a, 1) != nil {
		t.Fatal("publisher left")
	}
}
