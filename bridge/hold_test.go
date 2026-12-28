package main

import (
	"fmt"
	"testing"
	"time"
)

func TestHoldRunsAnOversizedCallOnceForItsRetry(t *testing.T) {
	h := newResponseHold()
	runs := 0
	run := func() []byte {
		runs++
		// A different answer each time, as a second camera read can be.
		return []byte(fmt.Sprintf(`{"ok":true,"run":%d,"pad":"0123456789"}`, runs))
	}
	key := callKey(0x10, "stream.command", []byte(`{"method":"recordings.events"}`))

	first := h.respond(key, 8, run)
	again := h.respond(key, len(first), run)
	if runs != 1 {
		t.Fatalf("ran %d times, want 1", runs)
	}
	if string(again) != string(first) {
		t.Fatalf("retry got %s, want %s", again, first)
	}

	// The kept response is handed back once; the next call runs again.
	h.respond(key, 1<<20, run)
	if runs != 2 {
		t.Fatalf("ran %d times after the retry, want 2", runs)
	}
}

func TestHoldKeepsNothingThatFits(t *testing.T) {
	h := newResponseHold()
	runs := 0
	run := func() []byte { runs++; return []byte(`{"ok":true}`) }
	key := callKey(0, "miot.get", []byte(`{}`))
	h.respond(key, 64, run)
	h.respond(key, 64, run)
	if runs != 2 {
		t.Fatalf("ran %d times, want 2", runs)
	}
}

func TestHoldTellsCallsApart(t *testing.T) {
	h := newResponseHold()
	big := []byte(`{"ok":true,"pad":"0123456789"}`)
	h.respond(callKey(1, "stream.command", []byte(`{"day":"20261227"}`)), 4, func() []byte { return big })

	runs := 0
	run := func() []byte { runs++; return []byte(`{"ok":true}`) }
	h.respond(callKey(1, "stream.command", []byte(`{"day":"20261226"}`)), 1<<20, run)
	h.respond(callKey(2, "stream.command", []byte(`{"day":"20261227"}`)), 1<<20, run)
	if runs != 2 {
		t.Fatalf("another request or session got the kept response; ran %d times, want 2", runs)
	}
}

func TestHoldDropsAResponseWhoseRetryNeverCame(t *testing.T) {
	h := newResponseHold()
	now := time.Unix(1767000000, 0)
	h.now = func() time.Time { return now }
	key := callKey(0, "camera.events", []byte(`{"day":"20261228"}`))
	h.respond(key, 4, func() []byte { return []byte(`{"ok":true,"events":[]}`) })

	now = now.Add(heldFor + time.Second)
	runs := 0
	h.respond(key, 1<<20, func() []byte { runs++; return []byte(`{"ok":true}`) })
	if runs != 1 {
		t.Fatalf("a stale response was handed back; ran %d times, want 1", runs)
	}
}
