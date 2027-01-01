package miss

import (
	"encoding/binary"
	"testing"
)

func TestVoiceFrame(t *testing.T) {
	h := speakerHeader(CodecOPUS, 122, 123456789)
	if len(h) != 32 || binary.LittleEndian.Uint32(h) != 122 || binary.LittleEndian.Uint32(h[4:]) != 1032 || binary.LittleEndian.Uint64(h[16:]) != 123456789 {
		t.Fatal("header")
	}
	var c Client
	if c.Speaker("talk.frame", CodecOPUS, nil) == nil || c.Speaker("talk.frame", CodecH264, []byte{1}) == nil || c.Speaker("talk.frame", CodecPCM, make([]byte, 1201)) == nil {
		t.Fatal("validation")
	}
}
