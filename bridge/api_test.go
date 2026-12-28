package main

import (
	"crypto/rc4"
	"crypto/sha256"
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"slices"
	"strings"
	"testing"

	"github.com/spec8472/xiaomi-viewer/bridge/internal/cloud"
	"github.com/spec8472/xiaomi-viewer/bridge/internal/miss/cs2"
	"github.com/spec8472/xiaomi-viewer/bridge/internal/stream"
)

func decode(t *testing.T, payload []byte) map[string]any {
	t.Helper()
	var out map[string]any
	if err := json.Unmarshal(payload, &out); err != nil {
		t.Fatalf("response is not valid JSON: %v (%s)", err, payload)
	}
	return out
}

// Every response, success or failure, must carry an "ok" member: the C side
// has exactly one code path for reading results.
func TestHandleCallAlwaysReturnsEnvelope(t *testing.T) {
	methods := []string{
		"login.begin",
		"login.captcha",
		"login.verify",
		"login.token",
		"account.forget",
		"device.list",
		"device.diagnostics",
		"miot.get",
		"miot.set",
		"miot.action",
		"nonsense.method",
	}

	for _, method := range methods {
		t.Run(method, func(t *testing.T) {
			out := decode(t, handleCall(method, []byte("{}")))
			if _, present := out["ok"]; !present {
				t.Errorf("response for %s has no ok member: %v", method, out)
			}
		})
	}
}

func TestUnknownMethodIsRejected(t *testing.T) {
	out := decode(t, handleCall("does.not.exist", nil))

	if out["ok"] != false {
		t.Errorf("expected ok=false, got %v", out["ok"])
	}
	if out["error"] == nil || out["error"] == "" {
		t.Error("expected an explanatory error message")
	}
}

func TestMalformedRequestIsRejected(t *testing.T) {
	out := decode(t, handleCall("login.begin", []byte("{not json")))

	if out["ok"] != false {
		t.Errorf("expected ok=false for malformed JSON, got %v", out["ok"])
	}
}

// An empty request body is treated as an empty object rather than crashing,
// because the C caller may legitimately pass NULL for a no-argument method.
func TestEmptyRequestIsTreatedAsEmptyObject(t *testing.T) {
	out := decode(t, handleCall("account.forget", nil))

	if out["ok"] != true {
		t.Errorf("expected account.forget with no arguments to succeed, got %v", out)
	}
}

func TestIsDualLensModel(t *testing.T) {
	tests := []struct {
		model string
		want  bool
	}{
		{"isa.camera.500dh", true},
		{"isa.camera.cw501d", true},
		{"isa.camera.hlmax", true},
		{"mxiang.camera.c500os", true},
		{"vendor.camera.CW500", true},
		{"chuangmi.camera.068ac1", true},
		{"isa.camera.hlc8a", false},
		// CW700S uses two focal lengths for one hybrid-zoom view. Do not put it
		// through the CW500 independent-channel and packet-tag path without a
		// hardware capture proving that it exposes both feeds that way.
		{"isa.camera.700sa", false},
		{"chuangmi.camera.046c04", false},
	}

	for _, tt := range tests {
		if got := isDualLensModel(tt.model); got != tt.want {
			t.Errorf("isDualLensModel(%q) = %v, want %v", tt.model, got, tt.want)
		}
	}
}

func TestLensListAcceptsAScalarOrAnArray(t *testing.T) {
	var l lensList
	if err := json.Unmarshal([]byte(`1`), &l); err != nil {
		t.Fatalf("scalar: %v", err)
	}
	if len(l) != 1 || l[0] != 1 {
		t.Fatalf("scalar = %v, want [1]", l)
	}
	if err := json.Unmarshal([]byte(`[0,1]`), &l); err != nil {
		t.Fatalf("array: %v", err)
	}
	if len(l) != 2 || l[0] != 0 || l[1] != 1 {
		t.Fatalf("array = %v, want [0 1]", l)
	}
}

func TestLoginRequiresCredentials(t *testing.T) {
	out := decode(t, handleCall("login.begin", []byte(`{"username":"","password":""}`)))

	if out["ok"] != false {
		t.Error("expected empty credentials to be rejected before any network call")
	}
}

func TestCallsAgainstAnUnknownAccountFail(t *testing.T) {
	for _, method := range []string{"device.list", "device.diagnostics", "miot.get", "miot.set", "miot.action"} {
		t.Run(method, func(t *testing.T) {
			out := decode(t, handleCall(method, []byte(`{"user_id":"nobody","did":"1"}`)))
			if out["ok"] != false {
				t.Errorf("expected %s to fail for an account that is not signed in", method)
			}
		})
	}
}

func TestTransportDiagnosticsExcludeKeyMaterial(t *testing.T) {
	for _, vendor := range []string{"cs2", "tutk", "agora", "mtp", "99"} {
		t.Run(vendor, func(t *testing.T) {
			payload := transportDiagnostics(&cloud.MissSession{
				Vendor:        vendor,
				UID:           "sensitive-peer-id",
				DevicePublic:  "sensitive-device-key",
				ClientPublic:  "sensitive-client-key",
				ClientPrivate: "sensitive-private-key",
				Sign:          "sensitive-signature",
			})
			if strings.Contains(string(payload), "sensitive-") {
				t.Fatalf("diagnostics leaked credentials: %s", payload)
			}
			out := decode(t, payload)
			if out["vendor"] != vendor || out["implemented"] != (vendor == "cs2") ||
				out["key_exchange_ready"] != true || out["peer_id_available"] != true {
				t.Fatalf("diagnostics lost negotiation evidence: %s", payload)
			}
		})
	}
}

func TestStreamOpenRequiresDidAndAddress(t *testing.T) {
	session, response := openStream([]byte(`{"user_id":"nobody"}`))

	if session != nil {
		t.Error("expected no session for an incomplete request")
	}
	out := decode(t, response)
	if out["ok"] != false {
		t.Errorf("expected ok=false, got %v", out)
	}
}

func TestStreamOpenDoesNotTrustSavedIP(t *testing.T) {
	tests := []struct {
		name        string
		savedIP     string
		cloudFails  bool
		doorbell    bool
		unsupported bool
		wantError   string
	}{
		{name: "stale", savedIP: "203.0.113.7",
			wantError: "bridge: the cloud no longer lists this camera"},
		{name: "missing", wantError: "bridge: the cloud no longer lists this camera"},
		{name: "unspecified", savedIP: "0.0.0.0",
			wantError: "bridge: the cloud no longer lists this camera"},
		{name: "lookup failure", savedIP: "203.0.113.7", cloudFails: true,
			wantError: "bridge: looking up where the camera is: 503 Service Unavailable"},
		{name: "doorbell", savedIP: "203.0.113.7", doorbell: true,
			wantError: "bridge: the cloud no longer lists this camera"},
		{name: "unsupported transport", savedIP: "203.0.113.7", unsupported: true,
			wantError: `camera negotiated the "tutk" transport, which this build does not implement`},
	}

	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			deviceLookups := 0
			woke := false
			originalTransport := http.DefaultTransport
			t.Cleanup(func() {
				http.DefaultTransport = originalTransport
				registry.Forget("test-user")
			})
			http.DefaultTransport = testRoundTripper(func(req *http.Request) (*http.Response, error) {
				status := http.StatusOK
				header := http.Header{}
				body := ""
				switch req.URL.Path {
				case "/pass/serviceLogin":
					body = `&&&START&&&{"ssecurity":"dGVzdA==","passToken":"test-token","location":"https://session.invalid/"}`
				case "/":
					header["Set-Cookie"] = []string{
						"userId=test-user; Path=/",
						"serviceToken=test-session; Path=/",
					}
				case "/app/v2/home/device_list_page":
					deviceLookups++
					if tt.doorbell && !woke {
						t.Error("searched for a sleeping doorbell before waking it")
					}
					if tt.cloudFails {
						status = http.StatusServiceUnavailable
					} else {
						body = `{"code":0,"result":{"list":[]}}`
					}
				case "/app/v2/user/get_device_cnt":
					body = `{"code":0,"result":{"share":{"share_family":[]}}}`
				case "/app/home/rpc/camera":
					woke = true
					body = `{"code":0,"result":{}}`
				case "/app/v2/device/miss_get_vendor":
					vendor := 4
					if tt.unsupported {
						vendor = 1
					}
					body = fmt.Sprintf(`{"code":0,"result":{"vendor":{"vendor":%d}}}`, vendor)
				default:
					t.Errorf("unexpected request: %s", req.URL)
					status = http.StatusInternalServerError
				}
				if req.Method == http.MethodPost && status == http.StatusOK {
					if err := req.ParseForm(); err != nil {
						t.Fatal(err)
					}
					nonce, err := base64.StdEncoding.DecodeString(req.Form.Get("_nonce"))
					if err != nil {
						t.Fatal(err)
					}
					key := sha256.Sum256(append([]byte("test"), nonce...))
					cipher, err := rc4.NewCipher(key[:])
					if err != nil {
						t.Fatal(err)
					}
					discard := make([]byte, 1024)
					cipher.XORKeyStream(discard, discard)
					encrypted := make([]byte, len(body))
					cipher.XORKeyStream(encrypted, []byte(body))
					body = base64.StdEncoding.EncodeToString(encrypted)
				}
				return &http.Response{
					StatusCode: status,
					Status:     fmt.Sprintf("%d %s", status, http.StatusText(status)),
					Header:     header,
					Body:       io.NopCloser(strings.NewReader(body)),
					Request:    req,
				}, nil
			})

			if _, err := registry.Restore("test-user", "", "test-token"); err != nil {
				t.Fatal(err)
			}
			model := "isa.camera.500dh"
			if tt.doorbell {
				model = "xiaomi.cateye.test"
			}
			session, response := openStream([]byte(fmt.Sprintf(
				`{"user_id":"test-user","did":"camera","ip":%q,"model":%q}`, tt.savedIP, model)))
			if session != nil {
				session.Close()
				t.Fatal("opened a stream without finding the camera")
			}
			out := decode(t, response)
			if out["ok"] != false || out["error"] != tt.wantError {
				t.Errorf("response = %v, want discovery error %q", out, tt.wantError)
			}
			wantLookups := 1
			if tt.unsupported {
				wantLookups = 0
				if out["permanent"] != true {
					t.Error("unsupported transport was not reported as permanent")
				}
			}
			if deviceLookups != wantLookups {
				t.Errorf("device lookups = %d, want %d", deviceLookups, wantLookups)
			}
		})
	}
}

type testRoundTripper func(*http.Request) (*http.Response, error)

func (f testRoundTripper) RoundTrip(req *http.Request) (*http.Response, error) {
	return f(req)
}

func TestConnectCameraTriesCurrentAddressBeforeRediscovery(t *testing.T) {
	dialErr := fmt.Errorf("opening stream: %w", &cs2.DialError{Err: errors.New("transport timed out")})
	authErr := errors.New("miss: auth rejected")
	discoveryErr := errors.New("lan: camera not found")
	retryErr := &cs2.DialError{Err: errors.New("rediscovered address timed out")}

	tests := []struct {
		name            string
		cloudIP         string
		openErrors      []error
		discoveryError  error
		wantHosts       []string
		wantDiscoveries int
		wantErrors      []error
	}{
		{name: "direct success", cloudIP: "192.0.2.1",
			wantHosts: []string{"192.0.2.1"}},
		{name: "stale cloud address", cloudIP: "192.0.2.1", openErrors: []error{dialErr},
			wantHosts: []string{"192.0.2.1", "192.0.2.2"}, wantDiscoveries: 1},
		{name: "missing address",
			wantHosts: []string{"192.0.2.2"}, wantDiscoveries: 1},
		{name: "unspecified address", cloudIP: "0.0.0.0",
			wantHosts: []string{"192.0.2.2"}, wantDiscoveries: 1},
		{name: "authentication failure", cloudIP: "192.0.2.1", openErrors: []error{authErr},
			wantHosts: []string{"192.0.2.1"}, wantErrors: []error{authErr}},
		{name: "rediscovery failure", cloudIP: "192.0.2.1", openErrors: []error{dialErr},
			discoveryError: discoveryErr, wantHosts: []string{"192.0.2.1"},
			wantDiscoveries: 1, wantErrors: []error{dialErr, discoveryErr}},
		{name: "retry failure", cloudIP: "192.0.2.1", openErrors: []error{dialErr, retryErr},
			wantHosts:       []string{"192.0.2.1", "192.0.2.2"},
			wantDiscoveries: 1, wantErrors: []error{dialErr, retryErr}},
	}

	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			var hosts []string
			discoveries := 0
			session := &stream.Session{}
			got, host, err := connectCamera(tt.cloudIP, func(host string) (*stream.Session, error) {
				hosts = append(hosts, host)
				attempt := len(hosts) - 1
				if attempt < len(tt.openErrors) && tt.openErrors[attempt] != nil {
					return nil, tt.openErrors[attempt]
				}
				return session, nil
			}, func() (string, error) {
				discoveries++
				return "192.0.2.2", tt.discoveryError
			})
			if !slices.Equal(hosts, tt.wantHosts) {
				t.Errorf("connection targets = %v, want %v", hosts, tt.wantHosts)
			}
			if discoveries != tt.wantDiscoveries {
				t.Errorf("discoveries = %d, want %d", discoveries, tt.wantDiscoveries)
			}
			if len(tt.wantErrors) == 0 {
				if err != nil || got != session || host != tt.wantHosts[len(tt.wantHosts)-1] {
					t.Errorf("connection = (%p, %q, %v), want the session at %q",
						got, host, err, tt.wantHosts[len(tt.wantHosts)-1])
				}
			} else {
				if got != nil {
					t.Error("returned a session after a failed connection")
				}
				for _, want := range tt.wantErrors {
					if !errors.Is(err, want) {
						t.Errorf("error = %v, want it to retain %v", err, want)
					}
				}
			}
		})
	}
}

func TestErrorResponseIsAlwaysParseable(t *testing.T) {
	out := decode(t, errString("failure with %q and %d", "quotes\"inside", 42))

	if out["ok"] != false {
		t.Error("expected ok=false")
	}
	if out["error"] == nil {
		t.Error("expected an error member")
	}
}

func TestCloudEventKind(t *testing.T) {
	cases := map[string]int{
		"ObjectMotion":              0,
		"PeopleMotion":              1,
		"ObjectMotion:PeopleMotion": 1,
		"PeopleMotion:BabyCry":      7,
		"Pet":                       3,
		"KnownFace:Face":            5,
		"PeopleMotion:CarDetected":  100,
		"NonmotorDetected":          101,
		"":                          -1,
		"AI":                        -1,
	}
	for in, want := range cases {
		if got := cloudEventKind(in); got != want {
			t.Errorf("cloudEventKind(%q) = %d, want %d", in, got, want)
		}
	}
}
