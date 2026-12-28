package main

import (
	"fmt"
	"sync"
	"time"
)

// A response too large for the caller's buffer is kept here for the caller's
// retry. The C side sizes its buffer by the length the first attempt reports
// and makes the same call again, and running the call twice is not harmless:
// a recording catalogue or an event index is asked of the camera a second
// time, a cloud event list fetched twice, and the second answer can differ in
// length from the first (an index read that ends on its quiet timeout, a page
// of the first read arriving late), which the C side can only report as an
// error. With the response kept, every call runs once and the retry gets the
// very bytes whose length it was told.

// heldFor is how long a kept response waits for its retry, which follows at
// once; it only bounds what a retry that never comes leaves behind.
const heldFor = 5 * time.Second

type heldResponse struct {
	payload []byte
	at      time.Time
}

type responseHold struct {
	mu      sync.Mutex
	entries map[string]heldResponse
	now     func() time.Time
}

func newResponseHold() *responseHold {
	return &responseHold{entries: map[string]heldResponse{}, now: time.Now}
}

var held = newResponseHold()

// respond answers a call for a buffer of capacity bytes. The retry of a call
// whose response did not fit gets that response back without running again;
// any other call runs, and its response is kept if it does not fit.
func (h *responseHold) respond(key string, capacity int, run func() []byte) []byte {
	if payload, ok := h.take(key); ok {
		return payload
	}
	payload := run()
	if len(payload) > capacity {
		h.keep(key, payload)
	}
	return payload
}

func (h *responseHold) take(key string) ([]byte, bool) {
	h.mu.Lock()
	defer h.mu.Unlock()
	entry, ok := h.entries[key]
	if !ok {
		return nil, false
	}
	delete(h.entries, key)
	if h.now().Sub(entry.at) > heldFor {
		return nil, false
	}
	return entry.payload, true
}

func (h *responseHold) keep(key string, payload []byte) {
	h.mu.Lock()
	defer h.mu.Unlock()
	now := h.now()
	for k, entry := range h.entries {
		if now.Sub(entry.at) > heldFor {
			delete(h.entries, k)
		}
	}
	h.entries[key] = heldResponse{payload: payload, at: now}
}

// callKey names a call for the hold: its session handle (0 for an account
// call), its method and its request, so only the same call gets the kept
// response.
func callKey(handle uintptr, method string, request []byte) string {
	return fmt.Sprintf("%x\x00%s\x00%s", handle, method, request)
}
