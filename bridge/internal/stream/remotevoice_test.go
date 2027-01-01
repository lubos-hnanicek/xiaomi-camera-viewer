package stream

import (
	"github.com/spec8472/xiaomi-viewer/bridge/internal/miss"
	"sync"
	"testing"
	"time"
)

func TestRemoteVoiceGate(t *testing.T) {
	var v remoteVoiceGate
	var actions []string
	var mu sync.Mutex
	send := func(action string, codec uint32, data []byte) error {
		mu.Lock()
		defer mu.Unlock()
		actions = append(actions, action)
		return nil
	}
	if v.command("talk.frame", miss.CodecOPUS, []byte{1}, send) == nil {
		t.Fatal("frame without start")
	}
	if err := v.command("talk.start", 0, nil, send); err != nil {
		t.Fatal(err)
	}
	if v.command("talk.start", 0, nil, send) == nil {
		t.Fatal("duplicate start")
	}
	if v.command("talk.frame", miss.CodecH264, []byte{1}, send) == nil {
		t.Fatal("non-audio accepted")
	}
	if v.command("talk.frame", miss.CodecOPUS, make([]byte, 1201), send) == nil {
		t.Fatal("oversize accepted")
	}
	if err := v.command("talk.frame", miss.CodecOPUS, []byte{1}, send); err != nil {
		t.Fatal(err)
	}
	if err := v.command("talk.stop", 0, nil, send); err != nil {
		t.Fatal(err)
	}
	if v.command("talk.frame", miss.CodecOPUS, []byte{1}, send) == nil {
		t.Fatal("frame after stop")
	}
	if err := v.command("talk.start", 0, nil, send); err != nil {
		t.Fatal(err)
	}
	v.close(send)
	if v.command("talk.start", 0, nil, send) == nil {
		t.Fatal("closed gate reopened")
	}
	mu.Lock()
	defer mu.Unlock()
	want := []string{"talk.start", "talk.frame", "talk.stop", "talk.start", "talk.stop"}
	if len(actions) != len(want) {
		t.Fatalf("actions %v", actions)
	}
	for i, a := range actions {
		if a != want[i] {
			t.Fatalf("actions %v", actions)
		}
	}
}

func TestRemoteVoiceWatchdog(t *testing.T) {
	var v remoteVoiceGate
	stopped := make(chan struct{}, 1)
	send := func(action string, codec uint32, data []byte) error {
		if action == "talk.stop" {
			stopped <- struct{}{}
		}
		return nil
	}
	if err := v.command("talk.start", 0, nil, send); err != nil {
		t.Fatal(err)
	}
	v.mu.Lock()
	v.timer.Stop()
	v.idleUntil = time.Now().Add(20 * time.Millisecond)
	v.watchLocked(send)
	v.mu.Unlock()
	select {
	case <-stopped:
	case <-time.After(2 * time.Second):
		t.Fatal("watchdog never stopped")
	}
	if v.command("talk.frame", miss.CodecOPUS, []byte{1}, send) == nil {
		t.Fatal("expired gate accepted frame")
	}
	v.close(send)
}

func TestRemoteVoiceLimit(t *testing.T) {
	var v remoteVoiceGate
	send := func(string, uint32, []byte) error { return nil }
	if err := v.command("talk.start", 0, nil, send); err != nil {
		t.Fatal(err)
	}
	v.mu.Lock()
	v.limit = time.Now().Add(-1 * time.Second)
	v.mu.Unlock()
	if v.command("talk.frame", miss.CodecOPUS, []byte{1}, send) == nil {
		t.Fatal("expired length accepted")
	}
	v.close(send)
}
