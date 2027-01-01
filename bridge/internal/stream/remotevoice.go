package stream

import (
	"errors"
	"sync"
	"time"

	"github.com/spec8472/xiaomi-viewer/bridge/internal/miss"
)

// Remote talk has an independent receiver-side lifetime. No voice frame is
// accepted without an explicit start, and a stalled client cannot leave the
// camera's speaker session open indefinitely. The timer never starts audio.
const remoteVoiceIdle = 2 * time.Second
const remoteVoiceLimit = 30 * time.Second

type speakerSend func(string, uint32, []byte) error

type remoteVoiceGate struct {
	mu               sync.Mutex
	active, closed   bool
	idleUntil, limit time.Time
	generation       uint64
	timer            *time.Timer
}

func (v *remoteVoiceGate) stopLocked(send speakerSend) error {
	if !v.active {
		return nil
	}
	v.active = false
	v.generation++
	if v.timer != nil {
		v.timer.Stop()
		v.timer = nil
	}
	return send("talk.stop", 0, nil)
}

func (v *remoteVoiceGate) watchLocked(send speakerSend) {
	deadline := v.idleUntil
	if v.limit.Before(deadline) {
		deadline = v.limit
	}
	token := v.generation
	v.timer = time.AfterFunc(time.Until(deadline), func() {
		v.mu.Lock()
		defer v.mu.Unlock()
		if !v.active || v.generation != token {
			return
		}
		now := time.Now()
		if !now.Before(v.idleUntil) || !now.Before(v.limit) {
			_ = v.stopLocked(send)
		} else {
			v.watchLocked(send)
		}
	})
}

func (v *remoteVoiceGate) command(action string, codec uint32, frame []byte, send speakerSend) error {
	v.mu.Lock()
	defer v.mu.Unlock()
	if v.closed {
		return ErrClosed
	}
	now := time.Now()
	switch action {
	case "talk.start":
		if v.active {
			return errors.New("CS2: talk session already active")
		}
		if err := send(action, 0, nil); err != nil {
			_ = send("talk.stop", 0, nil)
			return err
		}
		now = time.Now()
		v.generation++
		v.active = true
		v.idleUntil = now.Add(remoteVoiceIdle)
		v.limit = now.Add(remoteVoiceLimit)
		v.watchLocked(send)
		return nil
	case "talk.stop":
		return v.stopLocked(send)
	case "talk.frame":
		if !v.active {
			return errors.New("CS2: talk has not been started")
		}
		if !now.Before(v.idleUntil) || !now.Before(v.limit) {
			_ = v.stopLocked(send)
			return errors.New("CS2: talk session expired")
		}
		if len(frame) == 0 || len(frame) > 1200 ||
			(codec != miss.CodecOPUS && codec != miss.CodecPCMA &&
				codec != miss.CodecPCMU && codec != miss.CodecPCM) {
			return errors.New("CS2: invalid voice frame")
		}
		if err := send(action, codec, frame); err != nil {
			_ = v.stopLocked(send)
			return err
		}
		v.idleUntil = time.Now().Add(remoteVoiceIdle)
		return nil
	default:
		return errors.New("CS2: invalid talk action")
	}
}

func (v *remoteVoiceGate) close(send speakerSend) {
	v.mu.Lock()
	defer v.mu.Unlock()
	v.closed = true
	_ = v.stopLocked(send)
}
