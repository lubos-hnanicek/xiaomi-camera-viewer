package miss

import "testing"

func TestDualHighProfiles(t *testing.T) {
	for _, model := range []string{"chuangmi.camera.072ae2", "chuangmi.camera.075ae1"} {
		for _, tc := range []struct{ channel, a, b, want string }{
			{"", "hd", "", `{"videoquality":3,"enableaudio":0}`},
			{"1", "hd", "", `{"videoquality":-1,"videoquality2":3,"enableaudio":0}`},
			{"both", "", "hd", `{"videoquality":3,"videoquality2":3,"enableaudio":0}`},
			{"both", "2", "hd", `{"videoquality":2,"videoquality2":3,"enableaudio":0}`},
			{"both", "hd", "2", `{"videoquality":3,"videoquality2":2,"enableaudio":0}`},
			{"both", "auto", "sd", `{"videoquality":0,"videoquality2":1,"enableaudio":0}`},
		} {
			if got := mediaStartBody(model, tc.channel, tc.a, tc.b, false); got != tc.want {
				t.Errorf("%s: got %s, want %s", model, got, tc.want)
			}
		}
	}
}

func TestResolveQuality(t *testing.T) {
	tests := []struct {
		name    string
		model   string
		quality string
		want    string
	}{
		{"default is hd", "chuangmi.camera.ipc019", "", "2"},
		{"explicit hd", "chuangmi.camera.ipc019", "hd", "2"},
		{"sd", "chuangmi.camera.ipc019", "sd", "1"},
		{"auto", "chuangmi.camera.ipc019", "auto", "0"},

		// Measured: quality 2 sends nothing on the CW400 and only the 640x360
		// substream on the CW500, so hd must resolve to 3 for both.
		{"cw400 hd", ModelHLC8, "hd", "3"},
		{"cw400a hd", ModelHLC8A, "hd", "3"},
		{"cw400a default", ModelHLC8A, "", "3"},
		{"c400 hd", ModelC400, "hd", "3"},
		{"c400 default", ModelC400, "", "3"},
		{"cw500 hd", Model500DH, "hd", "3"},
		{"cw500 default", Model500DH, "", "3"},
		{"cw501d hd", ModelCW501D, "hd", "3"},
		{"cw501d default", ModelCW501D, "", "3"},
		{"mod11 hd", ModelMod11, "hd", "3"},
		{"c200 hd", ModelC200, "hd", "3"},
		{"c300 hd", ModelC300, "hd", "3"},

		// A published CW300 go2rtc setup works without a subtype override on
		// profile 2, which is what this bridge used to default to as well. A
		// hardware sweep against a real global/EU CW300 (scripts/probe-quality.ps1)
		// found that profile 2 gives only 848x480, while profile 3 gives the full
		// 2560x1440 -- so that model now matches the CW400/CW500 mapping instead.
		// The China variant has not had its own sweep and keeps the old default.
		{"cw300 china hd", ModelMoc001, "hd", "2"},
		{"cw300 china default", ModelMoc001, "", "2"},
		{"cw300 global hd", ModelMoc006, "hd", "3"},
		{"cw300 global default", ModelMoc006, "", "3"},

		// No hardware profile sweep has been published for the CW700S. Keep the
		// ordinary MISS default until scripts/probe-quality.ps1 can measure one.
		{"cw700s hd", Model700SA, "hd", "2"},
		{"cw700s default", Model700SA, "", "2"},

		// sd and auto are not model specific, even for the odd models.
		{"cw400a sd", ModelHLC8A, "sd", "1"},
		{"cw400a auto", ModelHLC8A, "auto", "0"},
		{"cw500 sd", Model500DH, "sd", "1"},

		// A numeric profile is an escape hatch and must pass through as given.
		{"numeric passthrough", ModelHLC8A, "5", "5"},
		{"numeric passthrough on known model", Model500DH, "4", "4"},
	}

	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			if got := resolveQuality(tt.model, tt.quality); got != tt.want {
				t.Errorf("resolveQuality(%q, %q) = %q, want %q",
					tt.model, tt.quality, got, tt.want)
			}
		})
	}
}

func TestResolveTransport(t *testing.T) {
	tests := []struct {
		name      string
		model     string
		transport string
		want      string
	}{
		{"automatic for other model", ModelC200, "", ""},
		{"automatic for hlc7", ModelHLC7, "", "udp"},
		{"explicit udp for hlc7", ModelHLC7, "udp", "udp"},
		{"explicit tcp for hlc7", ModelHLC7, "tcp", "tcp"},
	}

	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			if got := resolveTransport(tt.model, tt.transport); got != tt.want {
				t.Errorf("resolveTransport(%q, %q) = %q, want %q",
					tt.model, tt.transport, got, tt.want)
			}
		})
	}
}

func TestMediaStartBody(t *testing.T) {
	tests := []struct {
		name      string
		channel   string
		primary   string
		secondary string
		audio     bool
		want      string
	}{
		{
			name:    "primary",
			channel: "",
			primary: "hd",
			audio:   true,
			want:    `{"videoquality":3,"enableaudio":1}`,
		},
		{
			name:    "secondary",
			channel: "1",
			primary: "sd",
			want:    `{"videoquality":-1,"videoquality2":1,"enableaudio":0}`,
		},
		{
			name:      "both",
			channel:   "both",
			primary:   "hd",
			secondary: "sd",
			audio:     true,
			want:      `{"videoquality":3,"videoquality2":1,"enableaudio":1}`,
		},
	}

	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			got := mediaStartBody(Model500DH, tt.channel, tt.primary, tt.secondary, tt.audio)
			if got != tt.want {
				t.Errorf("mediaStartBody() = %q, want %q", got, tt.want)
			}
		})
	}
}
