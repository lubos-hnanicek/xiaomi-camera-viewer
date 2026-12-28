package main

import (
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"log"
	"net"
	"os"
	"strings"
	"sync"
	"time"

	"github.com/spec8472/xiaomi-viewer/bridge/internal/cloud"
	"github.com/spec8472/xiaomi-viewer/bridge/internal/lan"
	"github.com/spec8472/xiaomi-viewer/bridge/internal/miss/cs2"
	"github.com/spec8472/xiaomi-viewer/bridge/internal/recordings"
	"github.com/spec8472/xiaomi-viewer/bridge/internal/stream"
)

// Version is reported by xmb_version and stamped into the app's about box. It is
// set at link time from the project version by scripts/build-bridge.ps1, so it is
// a var rather than a const; the fallback only shows up in a bare `go build`.
var Version = "0.0.0-dev"

var (
	registry    = cloud.NewRegistry()
	dualStreams = stream.NewSharedPool()

	// The login conversation spans several calls, but the region is only known
	// at the start, so it is parked here until the account can be completed.
	pendingMu     sync.Mutex
	pendingRegion string
)

// --- Response helpers -------------------------------------------------------

func okResponse(fields map[string]any) []byte {
	if fields == nil {
		fields = map[string]any{}
	}
	fields["ok"] = true
	b, err := json.Marshal(fields)
	if err != nil {
		return errResponse(err)
	}
	return b
}

func errResponse(err error) []byte {
	b, marshalErr := json.Marshal(map[string]any{"ok": false, "error": err.Error()})
	if marshalErr != nil {
		// Last resort: hand back something the caller can still parse.
		return []byte(`{"ok":false,"error":"bridge: failed to encode error"}`)
	}
	return b
}

func errString(format string, args ...any) []byte {
	return errResponse(fmt.Errorf(format, args...))
}

// permanentError marks a failure that retrying cannot fix, so the caller can
// stop reconnecting and leave the reason on screen.
func permanentError(format string, args ...any) []byte {
	b, err := json.Marshal(map[string]any{
		"ok":        false,
		"error":     fmt.Sprintf(format, args...),
		"permanent": true,
	})
	if err != nil {
		return errString(format, args...)
	}
	return b
}

// --- Control plane ----------------------------------------------------------

// handleCall dispatches one control-plane request. It never returns an error;
// failures are encoded into the JSON response so the C side has one code path.
func handleCall(method string, request []byte) []byte {
	if len(request) == 0 {
		request = []byte("{}")
	}

	switch method {
	case "login.begin":
		return handleLoginBegin(request)
	case "login.captcha":
		return handleLoginCaptcha(request)
	case "login.verify":
		return handleLoginVerify(request)
	case "login.token":
		return handleLoginToken(request)
	case "account.forget":
		return handleAccountForget(request)
	case "device.list":
		return handleDeviceList(request)
	case "device.diagnostics":
		return handleDeviceDiagnostics(request)
	case "miot.get":
		return handleMiotGet(request)
	case "miot.set":
		return handleMiotSet(request)
	case "miot.action":
		return handleMiotAction(request)
	case "camera.events":
		return handleCameraEvents(request)
	case "cloud.raw":
		return handleCloudRaw(request)
	default:
		return errString("bridge: unknown method %q", method)
	}
}

func handleLoginBegin(request []byte) []byte {
	var req struct {
		Username string `json:"username"`
		Password string `json:"password"`
		Region   string `json:"region"`
	}
	if err := json.Unmarshal(request, &req); err != nil {
		return errResponse(err)
	}
	if req.Username == "" || req.Password == "" {
		return errString("bridge: username and password are required")
	}

	pendingMu.Lock()
	pendingRegion = req.Region
	pendingMu.Unlock()

	return loginResult(registry.BeginLogin(req.Username, req.Password))
}

func handleLoginCaptcha(request []byte) []byte {
	var req struct {
		Code string `json:"code"`
	}
	if err := json.Unmarshal(request, &req); err != nil {
		return errResponse(err)
	}
	return loginResult(registry.SubmitCaptcha(req.Code))
}

func handleLoginVerify(request []byte) []byte {
	var req struct {
		Ticket string `json:"ticket"`
	}
	if err := json.Unmarshal(request, &req); err != nil {
		return errResponse(err)
	}
	return loginResult(registry.SubmitVerify(req.Ticket))
}

// loginResult maps the three possible outcomes of a login step onto one shape.
// A challenge is not a failure, so captcha and verification are reported as
// successful calls with a status the caller acts on.
func loginResult(err error) []byte {
	var challenge *cloud.LoginError
	if errors.As(err, &challenge) {
		switch {
		case len(challenge.Captcha) > 0:
			return okResponse(map[string]any{
				"status":      "captcha",
				"captcha_png": base64.StdEncoding.EncodeToString(challenge.Captcha),
			})
		default:
			return okResponse(map[string]any{
				"status":       "verify",
				"verify_phone": challenge.VerifyPhone,
				"verify_email": challenge.VerifyEmail,
			})
		}
	}

	if err != nil {
		return errResponse(err)
	}

	pendingMu.Lock()
	region := pendingRegion
	pendingMu.Unlock()

	acc, err := registry.CompletePending(region)
	if err != nil {
		return errResponse(err)
	}

	return okResponse(map[string]any{
		"status": "success",
		"account": map[string]any{
			"user_id": acc.UserID,
			"token":   acc.Token,
			"region":  acc.Region,
		},
	})
}

func handleLoginToken(request []byte) []byte {
	var req struct {
		UserID string `json:"user_id"`
		Region string `json:"region"`
		Token  string `json:"token"`
	}
	if err := json.Unmarshal(request, &req); err != nil {
		return errResponse(err)
	}
	if req.UserID == "" || req.Token == "" {
		return errString("bridge: user_id and token are required")
	}

	acc, err := registry.Restore(req.UserID, req.Region, req.Token)
	if err != nil {
		return errResponse(err)
	}

	return okResponse(map[string]any{
		"status": "success",
		"account": map[string]any{
			"user_id": acc.UserID,
			"token":   acc.Token,
			"region":  acc.Region,
		},
	})
}

func handleAccountForget(request []byte) []byte {
	var req struct {
		UserID string `json:"user_id"`
	}
	if err := json.Unmarshal(request, &req); err != nil {
		return errResponse(err)
	}
	registry.Forget(req.UserID)
	return okResponse(nil)
}

func handleDeviceList(request []byte) []byte {
	var req struct {
		UserID string `json:"user_id"`
	}
	if err := json.Unmarshal(request, &req); err != nil {
		return errResponse(err)
	}

	acc, err := registry.Get(req.UserID)
	if err != nil {
		return errResponse(err)
	}

	devices, err := acc.Devices()
	if err != nil {
		return errResponse(err)
	}

	list := make([]map[string]any, 0, len(devices))
	for _, d := range devices {
		list = append(list, map[string]any{
			"did":   d.Did,
			"name":  d.Name,
			"model": d.Model,
			"ip":    d.IP,
			"mac":   d.MAC,
		})
	}

	return okResponse(map[string]any{"devices": list})
}

func handleDeviceDiagnostics(request []byte) []byte {
	var req struct {
		UserID string `json:"user_id"`
		Did    string `json:"did"`
	}
	if err := json.Unmarshal(request, &req); err != nil {
		return errResponse(err)
	}
	if req.Did == "" {
		return errString("bridge: did is required")
	}
	acc, err := registry.Get(req.UserID)
	if err != nil {
		return errResponse(err)
	}
	session, err := acc.MissVendor(req.Did)
	if err != nil {
		return errResponse(err)
	}
	return transportDiagnostics(session)
}

func transportDiagnostics(session *cloud.MissSession) []byte {
	return okResponse(map[string]any{
		"vendor":             session.Vendor,
		"implemented":        session.Vendor == "cs2",
		"key_exchange_ready": session.DevicePublic != "" && session.Sign != "",
		"peer_id_available":  session.UID != "",
	})
}

// --- MIoT -------------------------------------------------------------------

type miotRequest struct {
	UserID string `json:"user_id"`
	Did    string `json:"did"`
	Props  []struct {
		Siid  int `json:"siid"`
		Piid  int `json:"piid"`
		Value any `json:"value"`
	} `json:"props"`
	Siid int   `json:"siid"`
	Aiid int   `json:"aiid"`
	In   []any `json:"in"`
}

func (r *miotRequest) props() []cloud.MiotProp {
	out := make([]cloud.MiotProp, len(r.Props))
	for i, p := range r.Props {
		out[i] = cloud.MiotProp{Siid: p.Siid, Piid: p.Piid, Value: p.Value}
	}
	return out
}

func parseMiot(request []byte) (*cloud.Account, *miotRequest, error) {
	var req miotRequest
	if err := json.Unmarshal(request, &req); err != nil {
		return nil, nil, err
	}
	if req.Did == "" {
		return nil, nil, errors.New("bridge: did is required")
	}
	acc, err := registry.Get(req.UserID)
	if err != nil {
		return nil, nil, err
	}
	return acc, &req, nil
}

// handleCloudRaw signs an arbitrary IoT API call. The escape hatch for the
// cloud, matching miss.raw for the camera: most of Xiaomi's endpoints are
// undocumented, and the only way to learn what one answers is to call it.
func handleCloudRaw(request []byte) []byte {
	var req struct {
		UserID string `json:"user_id"`
		Path   string `json:"path"`
		Params string `json:"params"`
	}
	if err := json.Unmarshal(request, &req); err != nil {
		return errResponse(err)
	}
	if req.Path == "" {
		return errString("bridge: path is required")
	}

	acc, err := registry.Get(req.UserID)
	if err != nil {
		return errResponse(err)
	}

	res, err := acc.Raw(req.Path, req.Params)
	if err != nil {
		return errResponse(err)
	}
	return okResponse(map[string]any{"result": json.RawMessage(res)})
}

// handleCameraEvents answers one local day of a camera's cloud alarm events,
// with each event's kinds folded into the SD event codes the viewer uses
// (recordings.Event's kind: 0 motion, 1 person, 3 pet, 4 face, 5 known face,
// 7 baby crying; 100 vehicle and 101 non-motor vehicle, which only the cloud
// names; -1 anything else) and the lens it came from on a two-lens camera.
//
// A camera whose plugin keeps older events in the account's device data has
// the day read from both: device data before the camera's alarm upgrade time,
// the event list from it on. The answer then also gives that time and how many
// events the device data had, for the log.
func handleCameraEvents(request []byte) []byte {
	var req struct {
		UserID string `json:"user_id"`
		Did    string `json:"did"`
		Model  string `json:"model"`
		Day    string `json:"day"` // YYYYMMDD, local
	}
	if err := json.Unmarshal(request, &req); err != nil {
		return errResponse(err)
	}
	day, err := time.ParseInLocation("20060102", req.Day, time.Local)
	if err != nil || req.Did == "" {
		return errString("bridge: did and a YYYYMMDD day are required")
	}
	acc, err := registry.Get(req.UserID)
	if err != nil {
		return errResponse(err)
	}

	begin, end := day.Unix(), day.AddDate(0, 0, 1).Unix()
	reply := map[string]any{}
	split := begin // where the event list takes over from the device data
	if keepsOlderEventsAsDeviceData(req.Model) {
		upgrade := cameraAlarmUpgrade(acc, req.Did, req.Model)
		split = min(max(upgrade, begin), end)
		reply["upgrade_time"] = upgrade
	}

	var events []cloud.CameraEvent
	var failure error
	if split > begin {
		older, err := acc.DeviceMotionEvents(req.Did, begin, split-1)
		events = append(events, older...)
		failure = err
		reply["older_events"] = len(older)
	}
	if split < end {
		newer, err := acc.CameraEvents(req.Did, req.Model, split, end)
		events = append(events, newer...)
		if err != nil {
			failure = err
		}
	}
	if failure != nil && len(events) == 0 {
		return errResponse(failure)
	}
	out := make([]map[string]any, 0, len(events))
	for _, e := range events {
		out = append(out, map[string]any{
			"start":    e.Start,
			"kind":     cloudEventKind(e.Types),
			"duration": e.Duration,
			"channel":  e.Channel,
		})
	}
	reply["events"] = out
	return okResponse(reply)
}

// keepsOlderEventsAsDeviceData is whether a model's Mi Home plugin reads the
// days before the camera's alarm upgrade from the account's device data: the
// IMILAB EC3's (1002859). Its owner in #19 saw no events at all from the event
// list alone.
func keepsOlderEventsAsDeviceData(model string) bool {
	return model == "chuangmi.camera.025b02"
}

// alarmUpgrades keeps each camera's alarm upgrade time once read; it does not
// change while the app runs, and every day opened would otherwise ask again.
var alarmUpgrades sync.Map // did -> int64

// cameraAlarmUpgrade is the camera's alarm upgrade time, read once. A failed
// read counts as 0, every day on the event list, and is tried again next time.
func cameraAlarmUpgrade(acc *cloud.Account, did, model string) int64 {
	if at, ok := alarmUpgrades.Load(did); ok {
		return at.(int64)
	}
	at, err := acc.CameraAlarmUpgrade(did, model)
	if err != nil {
		return 0
	}
	alarmUpgrades.Store(did, at)
	return at
}

// cloudEventKind picks the most telling of an event's types, in Mi Home's own
// order of importance, and returns its SD event code.
func cloudEventKind(types string) int {
	best, kind := -1, -1
	for _, t := range strings.Split(types, ":") {
		rank, code := -1, -1
		switch t {
		case "CarDetected":
			rank, code = 130, 100
		case "NonmotorDetected":
			rank, code = 125, 101
		case "BabyCry":
			rank, code = 100, 7
		case "KnownFace":
			rank, code = 80, 5
		case "Face":
			rank, code = 60, 4
		case "PeopleMotion":
			rank, code = 50, 1
		case "Pet":
			rank, code = 40, 3
		case "ObjectMotion":
			rank, code = 30, 0
		}
		if rank > best {
			best, kind = rank, code
		}
	}
	return kind
}

func handleMiotGet(request []byte) []byte {
	acc, req, err := parseMiot(request)
	if err != nil {
		return errResponse(err)
	}
	res, err := acc.MiotGet(req.Did, req.props())
	if err != nil {
		return errResponse(err)
	}
	return okResponse(map[string]any{"result": json.RawMessage(res)})
}

func handleMiotSet(request []byte) []byte {
	acc, req, err := parseMiot(request)
	if err != nil {
		return errResponse(err)
	}
	res, err := acc.MiotSet(req.Did, req.props())
	if err != nil {
		return errResponse(err)
	}
	return okResponse(map[string]any{"result": json.RawMessage(res)})
}

func handleMiotAction(request []byte) []byte {
	acc, req, err := parseMiot(request)
	if err != nil {
		return errResponse(err)
	}
	res, err := acc.MiotAction(req.Did, req.Siid, req.Aiid, req.In)
	if err != nil {
		return errResponse(err)
	}
	return okResponse(map[string]any{"result": json.RawMessage(res)})
}

// --- Media plane ------------------------------------------------------------

type openRequest struct {
	UserID    string `json:"user_id"`
	Did       string `json:"did"`
	Model     string `json:"model"`
	IP        string `json:"ip"`
	Channel   string `json:"channel"`
	Quality   string `json:"quality"`
	Transport string `json:"transport"`
	Audio     bool   `json:"audio"`
}

// openStream resolves the cloud key material and brings up a media session.
func openStream(request []byte) (*stream.Session, []byte) {
	var req openRequest
	if err := json.Unmarshal(request, &req); err != nil {
		return nil, errResponse(err)
	}
	if req.Did == "" {
		return nil, errString("bridge: did is required")
	}

	acc, err := registry.Get(req.UserID)
	if err != nil {
		return nil, errResponse(err)
	}

	// Battery-powered doorbells sleep and must be woken over the cloud before
	// they will answer a peer-to-peer handshake.
	if strings.Contains(req.Model, ".cateye.") {
		_ = acc.WakeUp(req.Did)
	}

	// Check the transport before connecting or searching for a CS2 reply.
	sess, err := acc.MissVendor(req.Did)
	if err != nil {
		return nil, errResponse(err)
	}
	if sess.Vendor != "cs2" {
		return nil, permanentError(
			"camera negotiated the %q transport, which this build does not implement",
			sess.Vendor)
	}

	dev, err := lookupCamera(acc, req.Did)
	if err != nil {
		return nil, errResponse(err)
	}

	cfg := stream.Config{
		Transport:     req.Transport,
		Model:         req.Model,
		Channel:       req.Channel,
		Quality:       req.Quality,
		Audio:         req.Audio,
		DevicePublic:  sess.DevicePublic,
		ClientPublic:  sess.ClientPublic,
		ClientPrivate: sess.ClientPrivate,
		Sign:          sess.Sign,
	}

	dual := isDualLensModel(req.Model)
	open := func(host string) (*stream.Session, error) {
		cfg.Host = host
		if dual {
			sharedKey := strings.Join(
				[]string{req.UserID, req.Did, host, req.Transport, req.Model}, "\x00")
			if s, found, attachErr := dualStreams.Attach(sharedKey, cfg); found {
				if attachErr != nil {
					return nil, fmt.Errorf("shared dual-lens stream: %w", attachErr)
				}
				return s, nil
			}
			return dualStreams.Open(sharedKey, cfg)
		}
		return stream.Open(cfg)
	}

	s, host, err := connectCamera(dev.IP, open, func() (string, error) {
		return locateOnLAN(dev)
	})
	if err != nil {
		return nil, errString("bridge: vendor %s: %s", sess.Vendor, err)
	}

	return s, streamOpenResponse(s, sess.Vendor, host, dual)
}

func connectCamera(cloudIP string, open func(string) (*stream.Session, error),
	discover func() (string, error)) (*stream.Session, string, error) {
	var directErr error
	if hasAddress(cloudIP) {
		s, err := open(cloudIP)
		if err == nil {
			return s, cloudIP, nil
		}
		var dialErr *cs2.DialError
		if !errors.As(err, &dialErr) {
			return nil, cloudIP, err
		}
		directErr = err
		log.Printf("bridge: direct connection to %s failed: %v; rediscovering on LAN", cloudIP, err)
	}

	host, err := discover()
	if err != nil {
		if directErr != nil {
			err = fmt.Errorf("direct connection to %s failed: %w; rediscovery failed: %w",
				cloudIP, directErr, err)
		}
		return nil, "", err
	}

	s, err := open(host)
	if err != nil && directErr != nil {
		err = fmt.Errorf("direct connection to %s failed: %w; connection to rediscovered %s failed: %w",
			cloudIP, directErr, host, err)
	}
	return s, host, err
}

func streamOpenResponse(s *stream.Session, vendor, host string, shared bool) []byte {
	return okResponse(map[string]any{
		"protocol":    s.Protocol,
		"remote_addr": s.RemoteAddr,
		"vendor":      vendor,
		"host":        host,
		"shared":      shared,
	})
}

func isDualLensModel(model string) bool {
	model = strings.ToLower(model)
	return strings.Contains(model, ".hlmax") ||
		strings.Contains(model, "500dh") ||
		strings.Contains(model, "cw500") ||
		strings.Contains(model, "cw501d") ||
		model == "mxiang.camera.c500os"
}

// lanSearchTimeout bounds the broadcast search. Cameras answer within a second,
// so this is mostly patience for a device that is booting.
const lanSearchTimeout = 8 * time.Second

func lookupCamera(acc *cloud.Account, did string) (*cloud.Device, error) {
	devices, err := acc.Devices()
	if err != nil {
		return nil, fmt.Errorf("bridge: looking up where the camera is: %w", err)
	}

	for _, d := range devices {
		if d.Did == did {
			return d, nil
		}
	}
	return nil, fmt.Errorf("bridge: the cloud no longer lists this camera")
}

// locateOnLAN is the fallback when the current cloud address is absent or fails.
// Its result is not cached: a DHCP lease can change between stream sessions.
func locateOnLAN(dev *cloud.Device) (string, error) {
	if dev.MAC == "" && !hasAddress(dev.IP) {
		return "", fmt.Errorf(
			"bridge: the cloud has neither an address nor a MAC for this camera")
	}

	ip, err := lan.Find(net.ParseIP(dev.IP), dev.MAC, lanSearchTimeout)
	if err != nil {
		cloudIP := "none"
		if hasAddress(dev.IP) {
			cloudIP = dev.IP
		}
		return "", fmt.Errorf(
			"bridge: could not find this camera on the local network "+
				"(cloud address %s, MAC %s): %w", cloudIP, dev.MAC, err)
	}

	return ip.String(), nil
}

// hasAddress reports whether the cloud gave a real address rather than the
// 0.0.0.0 it hands back for a camera it has not heard from.
func hasAddress(ip string) bool {
	return ip != "" && ip != "0.0.0.0"
}

// lensList is playback.start's lens field. The camera wants an array on the
// wire; this type also accepts a bare number so a caller that unwraps a
// one-element array (PowerShell's ConvertTo-Json) still names the right lens
// instead of failing the command.
type lensList []int

func (l *lensList) UnmarshalJSON(data []byte) error {
	if len(data) == 0 || string(data) == "null" {
		return nil
	}
	if data[0] == '[' {
		var inner []int
		if err := json.Unmarshal(data, &inner); err != nil {
			return err
		}
		*l = inner
		return nil
	}
	var n int
	if err := json.Unmarshal(data, &n); err != nil {
		return err
	}
	*l = []int{n}
	return nil
}

// handleStreamCommand runs an in-band command against a live session.
func handleStreamCommand(s *stream.Session, request []byte) []byte {
	var req struct {
		Method    string `json:"method"`
		Direction string `json:"direction"`
		Body      string `json:"body"`
		Cmd       uint32 `json:"cmd"`
		Channel   byte   `json:"channel"`
		Encrypt   *bool  `json:"encrypt"`
		Envelope  *bool  `json:"envelope"`
		Start     int64  `json:"start"`
		End       int64  `json:"end"`
		Lenses    lensList `json:"lenses"`
		// Per-firmware playback options; see recordings.PlaybackOptions.
		Offset           int64 `json:"offset"`
		AutoSwitchToLive *bool `json:"autoswitchtolive"`
		ResumeLive       bool  `json:"resume_live"`
		Speed            int   `json:"speed"`
		Day              string `json:"day"`
		Raw              bool   `json:"raw"`
	}
	if err := json.Unmarshal(request, &req); err != nil {
		return errResponse(err)
	}

	switch req.Method {
	// What the camera holds on its SD card: every clip, oldest first. This is
	// the only way to learn a clip's start, and a start is the only thing
	// playback.start accepts.
	//
	// Slow by the standards of everything else here -- a full card's catalogue
	// is around 170 kB reassembled from a couple of hundred pieces, and takes
	// seconds -- so a caller on a UI thread will stall for as long as it takes.
	case "recordings.list":
		clips, err := s.Recordings(uint32(req.Channel))
		if err != nil {
			return errResponse(err)
		}
		return okResponse(map[string]any{"clips": clips})

	// One day's event index: which kind of detection each event clip holds.
	// day is the camera's local date as YYYYMMDD.
	case "recordings.events":
		events, pages, err := s.Events(req.Day)
		if err != nil {
			return errResponse(err)
		}
		out := map[string]any{"events": events}
		if req.Raw {
			raw := make([]string, len(pages))
			for i, p := range pages {
				raw[i] = hex.EncodeToString(p)
			}
			out["pages"] = raw
		}
		return okResponse(out)

	// Histogram of one raw index. A CW500's second lens is not marked here:
	// only the event bit appears above the duration, and channels 1 and 2
	// answer empty.
	case "recordings.inspect":
		info, err := s.InspectIndex(uint32(req.Channel))
		if err != nil {
			return errResponse(err)
		}
		return okResponse(map[string]any{"index": info})

	// Downloads one recorded MP4 by timestamp. Channel 0 is the only index
	// the camera will look up; a 7 MB recording must not come back through
	// the JSON command buffer, so the file is written to a temp path the
	// caller deletes when it is done.
	case "recordings.file":
		data, err := s.FetchRecording(req.Start, uint32(req.Channel))
		if err != nil {
			return errResponse(err)
		}
		if len(data) == 0 {
			return okResponse(map[string]any{"found": false})
		}
		file, err := os.CreateTemp("", "xiaomi-viewer-sd-*.mp4")
		if err != nil {
			return errResponse(err)
		}
		path := file.Name()
		if _, err := file.Write(data); err != nil {
			_ = file.Close()
			_ = os.Remove(path)
			return errResponse(err)
		}
		if err := file.Close(); err != nil {
			_ = os.Remove(path)
			return errResponse(err)
		}
		return okResponse(map[string]any{
			"found": true,
			"path":  path,
			"size":  len(data),
		})

	// Sends a recording instead of the live picture. The frames arrive on the
	// ordinary media path, so a caller already reading frames need do nothing
	// else; the camera stops sending live video as soon as it accepts.
	//
	// start must be a clip's exact start as recordings.list gave it. This is
	// not a seek: any other instant, including a round minute or one the clip
	// plainly covers, is answered "filenotfound" by a camera that holds the
	// footage.
	case "playback.start":
		opt := recordings.PlaybackOptions{Offset: req.Offset, Speed: req.Speed}
		if req.AutoSwitchToLive != nil && !*req.AutoSwitchToLive {
			opt.NoAutoSwitch = true
		}
		status, err := s.Play(req.Start, req.End, []int(req.Lenses), opt)
		if err != nil {
			return errResponse(err)
		}
		return okResponse(map[string]any{
			"found":    status.Found(),
			"status":   status.Status,
			"start":    status.Start,
			"duration": status.Duration,
			"lens":     status.Lens,
		})

	case "playback.pause":
		if err := s.PausePlayback(); err != nil {
			return errResponse(err)
		}
		return okResponse(nil)

	case "playback.stop":
		if err := s.StopPlayback(req.ResumeLive); err != nil {
			return errResponse(err)
		}
		return okResponse(nil)
	// One step per call. The camera has no notion of a movement that continues
	// until stopped, so there is no matching ptz.stop.
	case "ptz.step":
		if err := s.Step(req.Direction); err != nil {
			return errResponse(err)
		}
		return okResponse(nil)

	// A diagnostic: sends an arbitrary motor payload so a candidate shape can be
	// tried against real hardware without a rebuild. Payloads vary by model and
	// none of them are documented, so this stays available for the next model
	// that needs working out. See scripts/probe-ptz.ps1.
	case "ptz.raw":
		if err := s.Motor(req.Body); err != nil {
			return errResponse(err)
		}
		return okResponse(nil)

	// The same escape hatch one level lower: the command id is the probe's to
	// choose. Most of the protocol is undocumented, and the only way to learn
	// what a command wants is to send candidates to a camera and read what comes
	// back with the replies command. See scripts/probe-playback.ps1.
	case "miss.raw":
		if err := s.Raw(req.Cmd, req.Body); err != nil {
			return errResponse(err)
		}
		return okResponse(nil)

	// The same again, one level lower still: the transport channel is the
	// probe's to choose as well. Channel 0 carries commands and 2 carries media;
	// what the other two do is the open question behind SD card playback, and
	// nothing can answer it without sending on them. Encryption defaults to on,
	// as it is on the command channel. See scripts/probe-rdt.ps1.
	case "miss.channel":
		encrypt := req.Encrypt == nil || *req.Encrypt
		// The command channel's envelope is the default because that is what
		// this bridge speaks everywhere else, but the RDT channel does without
		// one, so a probe has to be able to say so.
		envelope := req.Envelope == nil || *req.Envelope
		if err := s.RawChannel(req.Channel, req.Cmd, req.Body, encrypt, envelope); err != nil {
			return errResponse(err)
		}
		return okResponse(nil)

	// Binary RDT, for payloads that cannot travel as a JSON string. A recording
	// timestamp has bytes above 0x7F; putting those in miss.channel UTF-8s them
	// and the camera reads a different time. Body is hex. See FileRequest.
	case "rdt.send":
		raw := strings.ReplaceAll(req.Body, " ", "")
		raw = strings.TrimPrefix(strings.ToLower(raw), "hex:")
		payload, err := hex.DecodeString(raw)
		if err != nil {
			return errResponse(err)
		}
		if err := s.SendRDT(req.Cmd, payload); err != nil {
			return errResponse(err)
		}
		return okResponse(nil)

	case "replies":
		return okResponse(map[string]any{
			"replies":   s.Replies(),
			"unhandled": s.Unhandled(),
			"tap":       s.Tap(),
		})

	// Header-only evidence also survives codecs the viewer cannot decode.
	case "media.headers":
		return okResponse(map[string]any{"headers": s.MediaHeaders()})

	case "stats":
		st := s.Stats()
		return okResponse(map[string]any{
			"frames":      st.Frames,
			"bytes":       st.Bytes,
			"dropped":     st.Dropped,
			"replies":     st.Replies,
			"last_reply":  st.LastReply,
			"audio_asked": st.AudioAsked,
			"error":       st.Error,
		})

	default:
		return errString("bridge: unknown stream command %q", req.Method)
	}
}
