package cs2

import (
	"bytes"
	"encoding/binary"
	"net"
	"net/netip"
	"testing"
	"time"
)

func TestRemoteWire(t *testing.T) {
	id, ok := peerBytes("TEST-16909060-LOCAL")
	if !ok || string(id[:4]) != "TEST" || !bytes.Equal(id[8:12], []byte{1, 2, 3, 4}) || string(id[12:17]) != "LOCAL" {
		t.Fatal("uid")
	}
	for _, bad := range []string{"", "a-x-b", "ABC-4294967296-X", "TOOLONGNAME-42-Z"} {
		if _, ok := peerBytes(bad); ok {
			t.Fatal("invalid id")
		}
	}
	for _, bad := range []string{"192.168.1.1", "10.0.0.1", "100.64.1.1", "127.0.0.1", "169.254.169.254", "224.0.0.1", "::1"} {
		if publicIPv4(netip.MustParseAddr(bad)) {
			t.Fatal("invalid route")
		}
	}
	for _, bad := range []string{"", "A", "QQ", "ZZZZ", "ABCD"} {
		if len(directory(bad)) != 0 {
			t.Fatal("invalid directory")
		}
	}
	local := netip.MustParseAddrPort("192.168.1.2:12345")
	addr := block(local)
	if !bytes.Equal(addr[:8], []byte{0, 2, 57, 48, 2, 1, 168, 192}) || parseBlock(addr[:]) != local {
		t.Fatal("address")
	}
	req := make([]byte, 88)
	req[1] = 1
	copy(req[4:], []byte{1, 2, 3, 4})
	copy(req[40:], addr[:])
	reply := linkAnswer(req, local)
	if !validFrame(reply) || reply[5] != 2 || req[1] != 1 || !bytes.Equal(reply[60:68], []byte{254, 255, 255, 255, 4, 3, 2, 1}) || !bytes.Equal(reply[84:], []byte{2, 0, 48, 57, 192, 168, 1, 2}) {
		t.Fatal("link")
	}
	if linkAnswer(req[:87], local) != nil || validFrame([]byte{magic, 0, 0, 1}) {
		t.Fatal("short packet")
	}
}

// Local mock only. No account session or outbound Internet traffic.
func TestRelayHandshakeLoopback(t *testing.T) {
	for _, mode := range []string{"normal", "padding", "no-ack"} {
		t.Run(mode, func(t *testing.T) { exerciseLoopback(t, mode) })
	}
}
func exerciseLoopback(t *testing.T, mode string) {
	listen := func(port int) *net.UDPConn {
		c, e := net.ListenUDP("udp4", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1), Port: port})
		if e != nil {
			t.Fatal(e)
		}
		t.Cleanup(func() { c.Close() })
		_ = c.SetDeadline(time.Now().Add(4 * time.Second))
		return c
	}
	client, dir, relay, media := listen(0), listen(0), listen(25000), listen(0)
	endpoint := func(c *net.UDPConn) destination { return c.LocalAddr().(*net.UDPAddr).AddrPort() }
	id, _ := peerBytes("UNIT-123-TEST")
	type outcome struct {
		peer destination
		err  error
	}
	done := make(chan outcome, 1)
	go func() {
		d, e := relayHandshake(client, []destination{endpoint(dir)}, id, 300*time.Millisecond, func(ip netip.Addr) bool { return ip.IsLoopback() })
		done <- outcome{d, e}
	}()
	read := func(c *net.UDPConn, kind byte) []byte {
		b := make([]byte, 512)
		n, addr, e := c.ReadFromUDPAddrPort(b)
		if e != nil || addr != endpoint(client) || !validFrame(b[:n]) || b[1] != kind {
			t.Fatalf("expected type %x: %v", kind, e)
		}
		return b[4:n]
	}
	send := func(c *net.UDPConn, k byte, p []byte) {
		if _, e := c.WriteToUDPAddrPort(envelope(k, p), endpoint(client)); e != nil {
			t.Fatal(e)
		}
	}
	if !bytes.Equal(read(dir, 0x67), id[:]) {
		t.Fatal("wrong peer")
	}
	target := block(endpoint(relay))
	send(dir, 0x82, append(target[:], 1, 2, 3, 4))
	// Independent fixture: token, 8-byte prefix, 32-bit serial, 8-byte suffix, 4 reserved bytes.
	expected := []byte{1, 2, 3, 4, 'U', 'N', 'I', 'T', 0, 0, 0, 0, 0, 0, 0, 123, 'T', 'E', 'S', 'T', 0, 0, 0, 0, 0, 0, 0, 0}
	for i := 0; i < 4; i++ {
		if reg := read(relay, 0x83); !bytes.Equal(reg, expected) {
			t.Fatalf("registration mismatch: got %d bytes, expected %d", len(reg), len(expected))
		}
	}
	read(relay, 0x70)
	switch mode {
	case "padding":
		_, _ = relay.WriteToUDPAddrPort([]byte{0xf1, 0x71, 0, 0, 0, 0}, endpoint(client))
	case "no-ack":
		send(media, 0x71, nil)
		send(relay, 0x70, nil)
		_, _ = relay.WriteToUDPAddrPort([]byte{0xf1, 0x71, 0, 2, 1}, endpoint(client))
		got := <-done
		fail, ok := got.err.(*GreetingFailure)
		if !ok {
			t.Fatalf("expected greeting error: %v", got.err)
		}
		s := fail.Stats
		if s.Relays != 1 || s.Tickets != 1 || s.Registrations != 16 || s.Greetings != 4 || s.Received != 2 || s.Invalid != 1 || s.Other != 1 || s.WrongPort != 1 || s.WriteErrors != 0 || s.ReadErrors != 0 {
			t.Fatal(s)
		}
		return
	default:
		send(relay, 0x71, nil)
	}
	read(relay, 0x72)
	send(relay, 0x73, binary.BigEndian.AppendUint16([]byte{5, 6, 7, 8}, endpoint(media).Port()))
	if join := read(dir, 0x80); len(join) != 40 || parseBlock(join[20:]) != endpoint(media) || join[36] != 5 {
		t.Fatal("join")
	}
	copy(expected[:4], []byte{5, 6, 7, 8})
	if !bytes.Equal(read(media, 0x83), expected) {
		t.Fatal("wrong session")
	}
	send(dir, 0x84, nil)
	select {
	case <-done:
		t.Fatal("accepted wrong source")
	case <-time.After(5 * time.Millisecond):
	}
	send(media, 0x84, nil)
	got := <-done
	if got.err != nil || got.peer != endpoint(media) {
		t.Fatal(got)
	}
}

func TestControlFrameBounds(t *testing.T) {
	for _, bad := range [][]byte{{}, {0xf1, 0x71, 0}, {0x01, 0x71, 0, 0}, {0xf1, 0x71, 0, 2, 0}, {0xf1, 0x71, 0, 0, 1}, append([]byte{0xf1, 0x71, 0, 0}, make([]byte, 17)...)} {
		if _, ok := controlFrame(bad); ok {
			t.Fatal("accepted malformed frame")
		}
	}
	if validFrame([]byte{0xf1, 0x71, 0, 0, 0}) {
		t.Fatal("changed media parser")
	}
}
