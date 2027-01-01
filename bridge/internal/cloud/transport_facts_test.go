package cloud

import (
	"encoding/json"
	"strings"
	"testing"
)

func TestSafeTransportFacts(t *testing.T) {
	raw := []byte(`{"public_key":"private-value","vendor":{"vendor_params":{"p2p_id":"private-peer","list":[{"relay_server":"private-relay","server_list":["private-server"]}]}}}`)
	f := summarizeTransport(raw, "cs2", true, true)
	if !f.Peer || !f.Signed || !f.Relay || !f.Server || f.Params != 2 {
		t.Fatal(f)
	}
	b, _ := json.Marshal(f)
	if strings.Contains(string(b), "private") {
		t.Fatal("data leaked")
	}
	var a, bAccount Account
	a.transportFacts.Store("a", f)
	if _, ok := bAccount.LastTransport("a"); ok {
		t.Fatal("cross-account leak")
	}
	if _, ok := a.LastTransport("b"); ok {
		t.Fatal("wrong camera")
	}
	if got, ok := a.LastTransport("a"); !ok || got != f {
		t.Fatal("missing record")
	}
	empty := summarizeTransport([]byte(`{"vendor":{"vendor":4},"relay":null,"servers":[],"server":"","turn":false}`), "cs2", false, true)
	if empty.Relay || empty.Server || empty.Params != 0 || empty.Peer {
		t.Fatal(empty)
	}
}

func TestCS2Schema(t *testing.T) {
	raw := []byte(`{"vendor":{"vendor_params":{"p2p_id":"ABCDEF-123456-GHIJK","init_string":"hidden-init","license":"hidden-license","crc_key":"hidden-key","hidden-name":"hidden-data"}}}`)
	f := summarizeTransport(raw, "cs2", true, true)
	if !f.Init || !f.PeerShape || f.Params != 5 || f.Relay || f.Server || f.Fields != "crc_key, init_string, license, other, p2p_id" {
		t.Fatal(f)
	}
	b, _ := json.Marshal(f)
	if strings.Contains(string(b), "hidden") || strings.Contains(string(b), "ABCDEF") {
		t.Fatal("private data")
	}
	for _, val := range []string{`null`, `""`, `"   "`, `false`, `{}`} {
		bad := summarizeTransport([]byte(`{"vendor":{"vendor_params":{"init_string":`+val+`,"p2p_id":"a-xx-b"}}}`), "cs2", true, true)
		if bad.Init || bad.PeerShape {
			t.Fatal(bad)
		}
	}
}
