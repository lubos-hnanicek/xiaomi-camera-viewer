package cs2

import (
	"bytes"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"net"
	"testing"
	"time"
)

func TestUDPUsesIPv4Socket(t *testing.T) {
	conn, err := newUDPConn("127.0.0.1", 32108)
	if err != nil {
		t.Fatal(err)
	}
	defer conn.Close()

	if ip := conn.LocalAddr().(*net.UDPAddr).IP; ip.To4() == nil {
		t.Errorf("IPv4 destination uses a non-IPv4 socket: %s", ip)
	}
	if ip := conn.RemoteAddr().(*net.UDPAddr).IP; len(ip) != net.IPv4len {
		t.Errorf("remote IP has %d bytes, want normalized IPv4", len(ip))
	}
}

func TestDialSendsUDPKeepaliveAndClose(t *testing.T) {
	peer, err := net.ListenUDP("udp4", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Fatal(err)
	}
	defer peer.Close()
	if err = peer.SetDeadline(time.Now().Add(3 * time.Second)); err != nil {
		t.Fatal(err)
	}

	originalTimeout := HandshakeTimeout
	HandshakeTimeout = 2 * time.Second
	t.Cleanup(func() { HandshakeTimeout = originalTimeout })

	handshakeResult := make(chan error, 1)
	go func() {
		buf := make([]byte, 1200)
		for _, exchange := range []struct{ request, response byte }{
			{msgLanSearch, msgPunchPkt},
			{msgPunchPkt, msgP2PRdyUDP},
		} {
			n, addr, err := peer.ReadFromUDP(buf)
			if err != nil {
				handshakeResult <- err
				return
			}
			if n < 4 || buf[0] != magic || buf[1] != exchange.request {
				handshakeResult <- fmt.Errorf("unexpected handshake request: %x", buf[:n])
				return
			}
			response := make([]byte, 16)
			response[0], response[1] = magic, exchange.response
			if _, err = peer.WriteToUDP(response, addr); err != nil {
				handshakeResult <- err
				return
			}
		}
		handshakeResult <- nil
	}()

	conn, err := Dial(peer.LocalAddr().String(), "udp")
	serverErr := <-handshakeResult
	if err != nil {
		t.Fatal(err)
	}
	defer conn.Close()
	if serverErr != nil {
		t.Fatal(serverErr)
	}

	buf := make([]byte, 1200)
	n, _, err := peer.ReadFromUDP(buf)
	if err != nil {
		t.Fatalf("no keepalive arrived without incoming media: %v", err)
	}
	if !bytes.Equal(buf[:n], []byte{magic, msgPing, 0, 0}) {
		t.Fatalf("keepalive = %x, want a CS2 ping", buf[:n])
	}
	if err = conn.Close(); err != nil {
		t.Fatal(err)
	}
	n, _, err = peer.ReadFromUDP(buf)
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(buf[:n], []byte{magic, msgClose, 0, 0}) {
		t.Fatalf("close notification = %x, want a CS2 close", buf[:n])
	}
	if err = conn.Close(); err != nil {
		t.Fatalf("repeated close failed: %v", err)
	}
	select {
	case <-conn.closed:
	case <-time.After(time.Second):
		t.Fatal("transport worker did not stop after closing the socket")
	}
}

func TestCloseSendsFramedTCPNotification(t *testing.T) {
	listener, err := net.ListenTCP("tcp4", &net.TCPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Fatal(err)
	}
	defer listener.Close()
	client, err := net.DialTCP("tcp4", nil, listener.Addr().(*net.TCPAddr))
	if err != nil {
		t.Fatal(err)
	}
	defer client.Close()
	peer, err := listener.AcceptTCP()
	if err != nil {
		t.Fatal(err)
	}
	defer peer.Close()
	if err := peer.SetDeadline(time.Now().Add(2 * time.Second)); err != nil {
		t.Fatal(err)
	}
	conn := &Conn{Conn: &tcpConn{TCPConn: client}}
	if err = conn.Close(); err != nil {
		t.Fatal(err)
	}
	header := make([]byte, 8)
	if _, err = io.ReadFull(peer, header); err != nil {
		t.Fatalf("no framed close notification: %v", err)
	}
	if binary.BigEndian.Uint16(header) != 4 || header[2] != magicTCP {
		t.Fatalf("TCP header = %x, want a four-byte CS2 payload", header)
	}
	message := make([]byte, 4)
	if _, err = io.ReadFull(peer, message); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(message, []byte{magic, msgClose, 0, 0}) {
		t.Fatalf("close notification = %x, want a CS2 close", message)
	}
	if _, err = peer.Read(message); err != io.EOF {
		t.Fatalf("socket was not closed after the notification: %v", err)
	}
}

func TestCloseStillClosesSocketWhenNotificationFails(t *testing.T) {
	client, peer := net.Pipe()
	defer client.Close()
	defer peer.Close()
	if err := peer.SetDeadline(time.Now().Add(3 * time.Second)); err != nil {
		t.Fatal(err)
	}
	conn := &Conn{Conn: client}
	start := time.Now()
	err := conn.Close()
	if elapsed := time.Since(start); elapsed > 2*time.Second {
		t.Errorf("Close waited %v for an unread notification, want a bounded wait", elapsed)
	}
	var timeout net.Error
	if !errors.As(err, &timeout) || !timeout.Timeout() {
		t.Fatalf("Close error = %v, want the notification timeout", err)
	}
	if repeatErr := conn.Close(); !errors.Is(repeatErr, err) {
		t.Errorf("repeated Close error = %v, want the original notification failure", repeatErr)
	}
	if _, readErr := peer.Read(make([]byte, 1)); readErr != io.EOF {
		t.Fatalf("socket was not closed after the notification failed: %v", readErr)
	}
}

func TestWriteUntilRetriesAfterUnicastSendFailure(t *testing.T) {
	peer, err := net.ListenUDP("udp4", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Fatal(err)
	}
	defer peer.Close()
	if err = peer.SetDeadline(time.Now().Add(2500 * time.Millisecond)); err != nil {
		t.Fatal(err)
	}
	socket, err := net.ListenUDP("udp4", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Fatal(err)
	}
	conn := &udpConn{UDPConn: socket, addr: &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1), Port: -1}}
	defer conn.Close()
	if err = conn.SetDeadline(time.Now().Add(2500 * time.Millisecond)); err != nil {
		t.Fatal(err)
	}
	request := []byte{magic, msgLanSearch, 0, 0}
	if _, err = conn.Write(request); err == nil {
		t.Fatal("fixture's invalid unicast port did not cause a send failure")
	}

	serverResult := make(chan error, 1)
	go func() {
		buf := make([]byte, 1200)
		for i := 0; i < 2; i++ {
			n, addr, err := peer.ReadFromUDP(buf)
			if err != nil {
				serverResult <- err
				return
			}
			if !bytes.Equal(buf[:n], request) {
				serverResult <- fmt.Errorf("probe = %x, want %x", buf[:n], request)
				return
			}
			if i == 1 {
				response := make([]byte, 16)
				response[0], response[1] = magic, msgPunchPkt
				_, err = peer.WriteToUDP(response, addr)
				serverResult <- err
			}
		}
	}()

	response, err := conn.WriteUntil(request, []*net.UDPAddr{peer.LocalAddr().(*net.UDPAddr)},
		func(response []byte) bool { return response[1] == msgPunchPkt })
	serverErr := <-serverResult
	if err != nil {
		t.Fatalf("retry did not recover through the additional destination: %v", err)
	}
	if serverErr != nil {
		t.Fatal(serverErr)
	}
	if len(response) != 16 || conn.addr.Port != peer.LocalAddr().(*net.UDPAddr).Port {
		t.Fatalf("response/address = %x/%s, want the responding peer", response, conn.addr)
	}
}

func TestDialClassifiesHandshakeTimeout(t *testing.T) {
	silent, err := net.ListenUDP("udp4", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Fatal(err)
	}
	defer silent.Close()

	originalTimeout := HandshakeTimeout
	HandshakeTimeout = 50 * time.Millisecond
	t.Cleanup(func() { HandshakeTimeout = originalTimeout })

	conn, err := Dial(silent.LocalAddr().String(), "udp")
	if conn != nil {
		conn.Close()
		t.Fatal("connected to a peer that never answered")
	}
	var dialErr *DialError
	if !errors.As(err, &dialErr) {
		t.Fatalf("error = %v, want a transport DialError", err)
	}
	var timeout net.Error
	if !errors.As(err, &timeout) || !timeout.Timeout() {
		t.Fatalf("error = %v, want the underlying timeout to be preserved", err)
	}
}

func TestMarshalCmd(t *testing.T) {
	payload := []byte(`{"videoquality":2}`)
	req := marshalCmd(0, 7, cmdForTest, payload)

	if got, want := len(req), 16+len(payload); got != want {
		t.Fatalf("length = %d, want %d", got, want)
	}
	if req[0] != magic || req[1] != msgDrw {
		t.Errorf("message header = %x %x, want %x %x", req[0], req[1], magic, msgDrw)
	}
	if got, want := binary.BigEndian.Uint16(req[2:]), uint16(12+len(payload)); got != want {
		t.Errorf("size field = %d, want %d", got, want)
	}
	if req[4] != magicDrw || req[5] != 0 {
		t.Errorf("data header = %x channel %d, want %x channel 0", req[4], req[5], magicDrw)
	}
	if got := binary.BigEndian.Uint16(req[6:]); got != 7 {
		t.Errorf("sequence = %d, want 7", got)
	}
	if got, want := binary.BigEndian.Uint32(req[8:]), uint32(4+len(payload)); got != want {
		t.Errorf("payload size = %d, want %d", got, want)
	}
	if got := binary.BigEndian.Uint32(req[12:]); got != cmdForTest {
		t.Errorf("command = %d, want %d", got, cmdForTest)
	}
	if string(req[16:]) != string(payload) {
		t.Errorf("payload = %q, want %q", req[16:], payload)
	}
}

const cmdForTest = 0x102

// A command id must read back the way it was written. Upstream writes this field
// big-endian and reads it little-endian, which turns the 0x1001 envelope every
// reply arrives in into 0x01100000 and makes every reply unrecognisable.
func TestReadCommandMatchesMarshalEndianness(t *testing.T) {
	payload := []byte(`{"ret":0}`)
	req := marshalCmd(0, 0, cmdForTest, payload)

	// The command id and payload as a data channel hands them over, which is
	// everything after the 12-byte transport and length headers.
	c := &Conn{channels: [4]*dataChannel{newDataChannel(0, 1), nil, nil, nil}}
	c.channels[0].popBuf <- req[12:]

	cmd, data, err := c.ReadCommand()
	if err != nil {
		t.Fatalf("ReadCommand returned %v", err)
	}
	if cmd != cmdForTest {
		t.Errorf("command = %#x, want %#x", cmd, cmdForTest)
	}
	if string(data) != string(payload) {
		t.Errorf("payload = %q, want %q", data, payload)
	}
}

// A message on another channel is framed exactly like a command bar the command
// id, which is what lets the speaker backchannel and the command channel share
// one marshaller. Getting the length field wrong would make the far end
// reassemble from the wrong offset for the rest of the session.
func TestMarshalDataFramesAnyChannel(t *testing.T) {
	payload := []byte("IOTC")
	req := marshalData(1, 3, nil, payload)

	if got, want := len(req), 12+len(payload); got != want {
		t.Fatalf("length = %d, want %d", got, want)
	}
	if req[5] != 1 {
		t.Errorf("channel = %d, want 1", req[5])
	}
	if got := binary.BigEndian.Uint16(req[6:]); got != 3 {
		t.Errorf("sequence = %d, want 3", got)
	}
	if got, want := binary.BigEndian.Uint32(req[8:]), uint32(len(payload)); got != want {
		t.Errorf("message size = %d, want %d", got, want)
	}
	if string(req[12:]) != string(payload) {
		t.Errorf("payload = %q, want %q", req[12:], payload)
	}
}

// Each channel numbers its messages independently, so one counter shared across
// all of them would make every channel but the first start mid-sequence.
func TestSequenceIsPerChannel(t *testing.T) {
	c := &Conn{}

	if got := c.nextSeq(0); got != 0 {
		t.Errorf("first sequence on channel 0 = %d, want 0", got)
	}
	if got := c.nextSeq(0); got != 1 {
		t.Errorf("second sequence on channel 0 = %d, want 1", got)
	}
	if got := c.nextSeq(1); got != 0 {
		t.Errorf("first sequence on channel 1 = %d, want 0", got)
	}
}

// The tap is the whole point of probing another channel: a message that arrives
// where nothing is listening has to be readable afterwards, verbatim, since the
// framing it uses is what the probe is trying to establish.
func TestTapKeepsMessagesAndDrains(t *testing.T) {
	c := &Conn{}
	c.tap(1, 5, []byte{0xDE, 0xAD})

	got := c.Tap()
	if len(got) != 1 {
		t.Fatalf("tapped %d messages, want 1", len(got))
	}
	if got[0].Channel != 1 || got[0].Seq != 5 {
		t.Errorf("tapped channel %d seq %d, want channel 1 seq 5", got[0].Channel, got[0].Seq)
	}
	if string(got[0].Data) != "\xde\xad" {
		t.Errorf("tapped data = %x, want dead", got[0].Data)
	}

	if rest := c.Tap(); len(rest) != 0 {
		t.Errorf("a second read returned %d messages, want none", len(rest))
	}
}

// msgClose and msgCloseAck are distinct values upstream; conflating them makes
// the worker treat a close as an unknown message.
func TestCloseConstantsAreDistinct(t *testing.T) {
	if msgClose == msgCloseAck {
		t.Fatalf("msgClose and msgCloseAck are both %#x", msgClose)
	}
	if msgClose != 0xF0 || msgCloseAck != 0xF1 {
		t.Errorf("close constants = %#x/%#x, want 0xF0/0xF1", msgClose, msgCloseAck)
	}
}

func TestSeqOrderReordersAndDropsRetransmissions(t *testing.T) {
	// A UDP-only camera's RDT reply arrives out of order and with resends;
	// the tap must see each message once, in the order it was sent.
	o := newSeqOrder(8)
	var got []uint16
	deliver := func(seq uint16, data []byte) {
		if int(data[0]) != int(seq) {
			t.Fatalf("seq %d delivered payload %d", seq, data[0])
		}
		got = append(got, seq)
	}

	for _, seq := range []uint16{0, 2, 3, 1, 1, 0, 5, 4} {
		if n := o.push(seq, []byte{byte(seq)}, deliver); n < 0 {
			t.Fatalf("seq %d refused", seq)
		}
	}
	want := []uint16{0, 1, 2, 3, 4, 5}
	if len(got) != len(want) {
		t.Fatalf("delivered %v, want %v", got, want)
	}
	for i := range want {
		if got[i] != want[i] {
			t.Fatalf("delivered %v, want %v", got, want)
		}
	}
}

func TestSeqOrderRefusesBeyondDepth(t *testing.T) {
	// A datagram that cannot be held must be refused, so it is not acked and
	// the camera sends it again, rather than silently lost.
	o := newSeqOrder(2)
	noop := func(uint16, []byte) {}
	if o.push(1, []byte{1}, noop) != 0 || o.push(2, []byte{2}, noop) != 0 {
		t.Fatal("early datagrams within depth should be held")
	}
	if o.push(3, []byte{3}, noop) != -1 {
		t.Fatal("a datagram beyond depth should be refused")
	}
	if o.push(0, []byte{0}, noop) != 3 {
		t.Fatal("filling the gap should deliver the held run")
	}
}

func TestPushSeqFlushOutlastsAFullPopBuffer(t *testing.T) {
	// A gap held 77 packets on a camera on weak Wi-Fi; filling it released
	// them all at once into a 100-slot queue. More than the queue holds must
	// still get through while a reader is taking them.
	c := newDataChannel(1024, 4)
	message := func(n byte) []byte {
		return append(binary.BigEndian.AppendUint32(nil, 1), n)
	}
	for seq := uint16(1); seq <= 40; seq++ {
		if n, err := c.PushSeq(seq, message(byte(seq))); n != 0 || err != nil {
			t.Fatalf("early seq %d: %d, %v", seq, n, err)
		}
	}

	got := make(chan []byte, 64)
	go func() {
		for i := 0; i < 41; i++ {
			data, ok := c.Pop()
			if !ok {
				return
			}
			time.Sleep(time.Millisecond)
			got <- data
		}
		close(got)
	}()

	if n, err := c.PushSeq(0, message(0)); err != nil || n != 41 {
		t.Fatalf("filling the gap: %d, %v", n, err)
	}
	i := 0
	for data := range got {
		if len(data) != 1 || int(data[0]) != i {
			t.Fatalf("message %d is %v", i, data)
		}
		i++
	}
	if i != 41 {
		t.Fatalf("read %d messages, want 41", i)
	}
}
