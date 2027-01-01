package cs2

// Opt-in CS2 relay transport. Wire format used for interoperability:
// https://github.com/eugeneRover/micam (CS2 relay and session linking).
// Routing metadata comes only from the signed-in account's MISS provisioning.
// Authentication, key agreement and the video session remain in package miss.
import (
	"encoding/binary"
	"encoding/hex"
	"errors"
	"net"
	"net/netip"
	"os"
	"strconv"
	"strings"
	"time"
)

type RelayError string

func (e RelayError) Error() string { return string(e) }

func peerBytes(id string) (out [20]byte, ok bool) {
	part := strings.Split(id, "-")
	if len(part) != 3 || len(part[0]) < 1 || len(part[0]) > 8 || len(part[2]) < 1 || len(part[2]) > 8 {
		return
	}
	n, err := strconv.ParseUint(part[1], 10, 32)
	if err != nil {
		return
	}
	copy(out[:8], part[0])
	binary.BigEndian.PutUint32(out[8:], uint32(n))
	copy(out[12:], part[2])
	return out, true
}

func publicIPv4(ip netip.Addr) bool {
	if !ip.Is4() || !ip.IsGlobalUnicast() || ip.IsPrivate() {
		return false
	}
	a := ip.As4()
	return a[0] != 0 && a[0] < 224 && !(a[0] == 100 && a[1] >= 64 && a[1] <= 127) &&
		!(a[0] == 198 && (a[1] == 18 || a[1] == 19)) && !(a[0] == 192 && a[1] == 0 && a[2] <= 2) &&
		!(a[0] == 198 && a[1] == 51 && a[2] == 100) && !(a[0] == 203 && a[1] == 0 && a[2] == 113)
}

// Standard PPPP init-string address encoding. No account keys are used here.
func directory(init string) []netip.AddrPort {
	enc, _, _ := strings.Cut(init, ":")
	if len(enc) == 0 || len(enc) > 512 || len(enc)%2 != 0 {
		return nil
	}
	alphabet, _ := hex.DecodeString("4959433db5bf6da347534f6165e371e9677f02030badb3892b2f35c16b8b959711e5a70deff1050783fb9d3bc5c713171d1f2529d3df")
	data := make([]byte, len(enc)/2)
	state := byte(57)
	for i := range data {
		hi, lo := enc[2*i]-'A', enc[2*i+1]-'A'
		if hi > 15 || lo > 15 {
			return nil
		}
		data[i] = state ^ alphabet[i%len(alphabet)] ^ (hi<<4 | lo)
		state ^= data[i]
	}
	var list []netip.AddrPort
	seen := map[netip.Addr]bool{}
	for _, s := range strings.Split(strings.TrimRight(string(data), "\x00"), ",") {
		ip, err := netip.ParseAddr(strings.TrimSpace(s))
		if err == nil && publicIPv4(ip) && !seen[ip] {
			seen[ip] = true
			list = append(list, netip.AddrPortFrom(ip, 32100))
			if len(list) == 6 {
				break
			}
		}
	}
	return list
}

func block(ap netip.AddrPort) (b [16]byte) {
	b[1] = 2
	binary.LittleEndian.PutUint16(b[2:], ap.Port())
	a := ap.Addr().As4()
	for i, v := range a {
		b[7-i] = v
	}
	return
}
func parseBlock(b []byte) netip.AddrPort {
	return netip.AddrPortFrom(netip.AddrFrom4([4]byte{b[7], b[6], b[5], b[4]}), binary.LittleEndian.Uint16(b[2:]))
}
func envelope(t byte, p []byte) []byte {
	return append([]byte{magic, t, byte(len(p) >> 8), byte(len(p))}, p...)
}
func validFrame(b []byte) bool {
	return len(b) >= 4 && b[0] == magic && int(binary.BigEndian.Uint16(b[2:])) == len(b)-4
}
func linkAnswer(p []byte, local netip.AddrPort) []byte {
	if len(p) != 88 || p[1] != 1 {
		return nil
	}
	out := append([]byte(nil), p...)
	out[1] = 2
	copy(out[56:], []byte{254, 255, 255, 255, p[7], p[6], p[5], p[4]})
	addr := block(local)
	copy(out[64:], addr[:])
	for i, src := range []int{1, 0, 3, 2, 7, 6, 5, 4} {
		out[80+i] = p[40+src]
	}
	return envelope(0x28, out)
}

type relaySocket struct {
	*net.UDPConn
	peer, local netip.AddrPort
}

func (s *relaySocket) RemoteAddr() net.Addr        { return net.UDPAddrFromAddrPort(s.peer) }
func (s *relaySocket) Write(b []byte) (int, error) { return s.WriteToUDPAddrPort(b, s.peer) }
func (s *relaySocket) Read(b []byte) (int, error) {
	for {
		n, addr, err := s.ReadFromUDPAddrPort(b)
		if err != nil {
			return 0, err
		}
		if addr != s.peer || !validFrame(b[:n]) {
			continue
		}
		switch b[1] {
		case 0x28:
			if answer := linkAnswer(b[4:n], s.local); answer != nil {
				_, _ = s.Write(answer)
			}
			continue
		case msgDrw:
			if n < 8 || b[4] != magicDrw {
				continue
			}
		case msgClose:
			return 0, errors.New("relay closed")
		}
		return n, nil
	}
}

// These counters describe just the greeting stage. No addresses, tickets or packet bodies.
type GreetingStats struct {
	Relays        int
	Tickets       int
	Registrations int
	Greetings     int
	WriteErrors   int
	ReadErrors    int
	Received      int
	Invalid       int
	WrongPort     int
	Other         int
	Unrelated     int
	Padded        int
}
type GreetingFailure struct{ Stats GreetingStats }

func (*GreetingFailure) Error() string { return "CS2-04" }
func (*GreetingFailure) Unwrap() error { return RelayError("CS2-04") }

// Only zero alignment bytes after a complete control message may be discarded.
// Strict framing is unchanged for the subsequent authenticated media session.
func controlFrame(b []byte) ([]byte, bool) {
	if len(b) < 4 || b[0] != magic {
		return nil, false
	}
	end := 4 + int(binary.BigEndian.Uint16(b[2:4]))
	if end > len(b) || len(b)-end > 16 {
		return nil, false
	}
	for _, v := range b[end:] {
		if v != 0 {
			return nil, false
		}
	}
	return b[:end], true
}

type destination = netip.AddrPort
type ticket struct {
	addr  destination
	token [4]byte
}

func relayHandshake(sock *net.UDPConn, servers []destination, id [20]byte, window time.Duration, allowed func(netip.Addr) bool) (destination, error) {
	var zero destination
	var stats GreetingStats
	measuring := false
	endpoints := map[destination]bool{}
	relayIPs := map[netip.Addr]bool{}
	send := func(addr destination, kind byte, body []byte) {
		_, err := sock.WriteToUDPAddrPort(envelope(kind, body), addr)
		if measuring {
			if err != nil {
				stats.WriteErrors++
			} else if kind == 0x83 {
				stats.Registrations++
			} else if kind == 0x70 {
				stats.Greetings++
			}
		}
	}
	fan := func(kind byte, body []byte) {
		for _, d := range servers {
			send(d, kind, body)
		}
	}
	listen := func(duration time.Duration, accept func(destination, byte, []byte) bool) bool {
		until := time.Now().Add(duration)
		_ = sock.SetReadDeadline(until)
		var buf [2048]byte
		for time.Now().Before(until) {
			n, from, err := sock.ReadFromUDPAddrPort(buf[:])
			if err != nil {
				if measuring && !errors.Is(err, os.ErrDeadlineExceeded) {
					stats.ReadErrors++
				}
				if errors.Is(err, net.ErrClosed) || errors.Is(err, os.ErrDeadlineExceeded) {
					break
				}
				continue
			}
			packet, ok := controlFrame(buf[:n])
			if measuring {
				switch {
				case endpoints[from]:
					stats.Received++
					if !ok {
						stats.Invalid++
					} else {
						if len(packet) != n {
							stats.Padded++
						}
						if packet[1] != 0x71 {
							stats.Other++
						}
					}
				case relayIPs[from.Addr()] && ok && packet[1] == 0x71:
					stats.WrongPort++
				default:
					stats.Unrelated++
				}
			}
			if ok && accept(from, packet[1], packet[4:]) {
				return true
			}
		}
		return false
	}
	directorySet := map[destination]bool{}
	for _, d := range servers {
		directorySet[d] = true
	}
	candidates := map[ticket]bool{}
	for i := 0; i < 2 && len(candidates) == 0; i++ {
		fan(0x67, id[:])
		listen(window, func(from destination, t byte, p []byte) bool {
			if !directorySet[from] || t != 0x82 || len(p) < 20 || len(candidates) >= 16 {
				return false
			}
			ap := parseBlock(p)
			if allowed(ap.Addr()) && ap.Port() == 25000 {
				candidates[ticket{ap, [4]byte(p[16:20])}] = true
				endpoints[ap] = true
				relayIPs[ap.Addr()] = true
			}
			return false
		})
	}
	if len(candidates) == 0 {
		return zero, RelayError("CS2-03")
	}
	register := func(d destination, key [4]byte) {
		// Both the discovery and media registrations end with four reserved zero bytes.
		var body [4 + 20 + 4]byte
		copy(body[:], key[:])
		copy(body[4:], id[:])
		send(d, 0x83, body[:])
	}
	stats.Relays = len(endpoints)
	stats.Tickets = len(candidates)
	measuring = true
	var chosen destination
	for i := 0; i < 4 && !chosen.IsValid(); i++ {
		for candidate := range candidates {
			for repeat := 0; repeat < 4; repeat++ {
				register(candidate.addr, candidate.token)
			}
		}
		// Allow registrations to be processed before sending the greeting.
		time.Sleep(min(100*time.Millisecond, window/10))
		for d := range endpoints {
			send(d, 0x70, nil)
		}
		listen(window, func(from destination, t byte, p []byte) bool {
			if !endpoints[from] || t != 0x71 {
				return false
			}
			chosen = from
			return true
		})
	}
	if !chosen.IsValid() {
		return zero, &GreetingFailure{Stats: stats}
	}
	measuring = false
	var peer destination
	var token [4]byte
	for i := 0; i < 3 && !peer.IsValid(); i++ {
		send(chosen, 0x72, nil)
		listen(window/2, func(from destination, t byte, p []byte) bool {
			if from != chosen || t != 0x73 || len(p) < 6 {
				return false
			}
			port := binary.BigEndian.Uint16(p[4:])
			if port < 1024 {
				return false
			}
			peer = netip.AddrPortFrom(from.Addr(), port)
			copy(token[:], p[:4])
			return true
		})
	}
	if !peer.IsValid() {
		return zero, RelayError("CS2-05")
	}
	target := block(peer)
	body := append(append(id[:], target[:]...), token[:]...)
	for i := 0; i < 5; i++ {
		fan(0x80, body)
		for j := 0; j < 4; j++ {
			for repeat := 0; repeat < 6; repeat++ {
				register(peer, token)
			}
			if listen(window/4, func(from destination, t byte, p []byte) bool { return from == peer && t == 0x84 }) {
				return peer, nil
			}
		}
	}
	return zero, RelayError("CS2-06")
}

func DialRelay(uid, init string) (*Conn, error) {
	id, ok := peerBytes(uid)
	servers := directory(init)
	if !ok || len(servers) == 0 {
		return nil, RelayError("CS2-01")
	}
	sock, err := net.ListenUDP("udp4", nil)
	if err != nil {
		return nil, RelayError("CS2-02")
	}
	keep := false
	defer func() {
		if !keep {
			sock.Close()
		}
	}()
	_ = sock.SetWriteDeadline(time.Now().Add(35 * time.Second))
	peer, err := relayHandshake(sock, servers, id, 2500*time.Millisecond, publicIPv4)
	if err != nil {
		return nil, err
	}
	route, err := net.DialUDP("udp4", nil, net.UDPAddrFromAddrPort(peer))
	if err != nil {
		return nil, RelayError("CS2-02")
	}
	ip := route.LocalAddr().(*net.UDPAddr).AddrPort().Addr()
	route.Close()
	local := netip.AddrPortFrom(ip, sock.LocalAddr().(*net.UDPAddr).AddrPort().Port())
	wire := &relaySocket{sock, peer, local}
	_ = wire.SetDeadline(time.Now().Add(6 * time.Second))
	buf := make([]byte, 2048)
	for {
		n, from, e := sock.ReadFromUDPAddrPort(buf)
		if e != nil {
			return nil, RelayError("CS2-07")
		}
		if from != peer || !validFrame(buf[:n]) {
			continue
		}
		if buf[1] == msgPing {
			_, _ = wire.Write(envelope(msgPong, nil))
			continue
		}
		if buf[1] != 0x28 {
			continue
		}
		if reply := linkAnswer(buf[4:n], local); reply != nil {
			if _, err = wire.Write(reply); err != nil {
				return nil, RelayError("CS2-07")
			}
			break
		}
	}
	_ = wire.SetDeadline(time.Now().Add(9 * time.Second))
	keep = true
	return newFramedConn(wire)
}
