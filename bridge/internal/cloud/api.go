package cloud

import (
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"log"
	"strings"
	"sync"

	"github.com/spec8472/xiaomi-viewer/bridge/internal/crypto"
)

// GetBaseURL maps a Mi account region onto its IoT API host. Accounts created
// outside mainland China live in a regional shard and will 404 on the default.
func GetBaseURL(region string) string {
	switch region {
	case "de", "i2", "ru", "sg", "us":
		return "https://" + region + ".api.io.mi.com/app"
	}
	return "https://api.io.mi.com/app"
}

// Account is a signed-in Mi account bound to a region.
type Account struct {
	UserID string
	Region string
	Token  string

	cloud *Cloud
}

func (a *Account) request(apiURL, params string) ([]byte, error) {
	return a.cloud.Request(GetBaseURL(a.Region), apiURL, params, nil)
}

// Device is one entry from the account's device list.
type Device struct {
	Did   string `json:"did"`
	Name  string `json:"name"`
	Model string `json:"model"`
	MAC   string `json:"mac"`
	IP    string `json:"localip"`
}

// IsCamera reports whether a device exposes a video stream. Doorbells use the
// `.cateye.` infix rather than `.camera.`.
func (d *Device) IsCamera() bool {
	return strings.Contains(d.Model, ".camera.") || strings.Contains(d.Model, ".cateye.")
}

// Devices returns cameras owned by the account and shared with it.
func (a *Account) Devices() ([]*Device, error) {
	res, err := a.request("/v2/home/device_list_page", "{}")
	if err != nil {
		return nil, err
	}

	var v struct {
		List []*Device `json:"list"`
	}
	if err = json.Unmarshal(res, &v); err != nil {
		return nil, err
	}

	shared, err := a.sharedDevices()
	if err != nil {
		log.Printf("xiaomi: shared-camera discovery failed; returning owned cameras only: %v", err)
	}
	return cameraDevices(v.List, shared), nil
}

type sharedHome struct {
	HomeID    json.Number `json:"home_id"`
	HomeOwner json.Number `json:"home_owner"`
}

type sharedHomesResponse struct {
	Share struct {
		ShareFamily []sharedHome `json:"share_family"`
	} `json:"share"`
}

type sharedHomeDevicesResponse struct {
	DeviceInfo []*Device `json:"device_info"`
}

func (a *Account) sharedDevices() ([]*Device, error) {
	res, err := a.request("/v2/user/get_device_cnt", `{"fetch_own":false,"fetch_share":true}`)
	if err != nil {
		return nil, fmt.Errorf("list shared homes: %w", err)
	}

	var homes sharedHomesResponse
	if err = json.Unmarshal(res, &homes); err != nil {
		return nil, fmt.Errorf("decode shared homes: %w", err)
	}

	var devices []*Device
	for _, home := range homes.Share.ShareFamily {
		params, err := json.Marshal(struct {
			HomeOwner        json.Number `json:"home_owner"`
			HomeID           json.Number `json:"home_id"`
			Limit            int         `json:"limit"`
			GetSplitDevice   bool        `json:"get_split_device"`
			SupportSmartHome bool        `json:"support_smart_home"`
		}{
			HomeOwner:        home.HomeOwner,
			HomeID:           home.HomeID,
			Limit:            200,
			GetSplitDevice:   true,
			SupportSmartHome: true,
		})
		if err != nil {
			return nil, fmt.Errorf("encode shared home request: %w", err)
		}

		res, err = a.request("/v2/home/home_device_list", string(params))
		if err != nil {
			return nil, fmt.Errorf("list shared-home devices: %w", err)
		}

		var homeDevices sharedHomeDevicesResponse
		if err = json.Unmarshal(res, &homeDevices); err != nil {
			return nil, fmt.Errorf("decode shared-home devices: %w", err)
		}
		devices = append(devices, homeDevices.DeviceInfo...)
	}

	return devices, nil
}

func cameraDevices(deviceGroups ...[]*Device) []*Device {
	var cameras []*Device
	seen := make(map[string]struct{})
	for _, group := range deviceGroups {
		for _, device := range group {
			if device == nil || !device.IsCamera() {
				continue
			}
			if device.Did != "" {
				if _, exists := seen[device.Did]; exists {
					continue
				}
				seen[device.Did] = struct{}{}
			}
			cameras = append(cameras, device)
		}
	}
	return cameras
}

// MissSession is everything needed to open a peer-to-peer media session: the
// transport to use and the key material to authenticate and decrypt it with.
//
// This is the one step that unavoidably needs the internet. The video itself
// never leaves the LAN, but the camera will not hand it over without a key that
// only Xiaomi's cloud can vouch for, and a fresh one is issued per session.
type MissSession struct {
	Vendor        string // "cs2", "tutk", "agora" or "mtp"
	UID           string // TUTK peer id, only set for vendor "tutk"
	DevicePublic  string
	ClientPublic  string
	ClientPrivate string
	Sign          string
}

// MissVendor negotiates a media session for one device.
func (a *Account) MissVendor(did string) (*MissSession, error) {
	clientPublic, clientPrivate, err := crypto.GenerateKey()
	if err != nil {
		return nil, err
	}

	params := fmt.Sprintf(
		`{"app_pubkey":"%x","did":"%s","support_vendors":"TUTK_CS2_MTP"}`,
		clientPublic, did,
	)

	res, err := a.request("/v2/device/miss_get_vendor", params)
	if err != nil {
		return nil, err
	}

	var v struct {
		Vendor struct {
			ID     byte `json:"vendor"`
			Params struct {
				UID string `json:"p2p_id"`
			} `json:"vendor_params"`
		} `json:"vendor"`
		PublicKey string `json:"public_key"`
		Sign      string `json:"sign"`
	}
	if err = json.Unmarshal(res, &v); err != nil {
		return nil, err
	}

	return &MissSession{
		Vendor:        vendorName(v.Vendor.ID),
		UID:           v.Vendor.Params.UID,
		DevicePublic:  v.PublicKey,
		ClientPublic:  hex.EncodeToString(clientPublic),
		ClientPrivate: hex.EncodeToString(clientPrivate),
		Sign:          v.Sign,
	}, nil
}

func vendorName(i byte) string {
	switch i {
	case 1:
		return "tutk"
	case 3:
		return "agora"
	case 4:
		return "cs2"
	case 6:
		return "mtp"
	}
	return fmt.Sprintf("%d", i)
}

// CameraEvent is one detection from the cloud's alarm event list.
type CameraEvent struct {
	Start    int64   // Unix seconds
	Types    string  // "ObjectMotion", or several joined by ':'
	Duration float64 // seconds of uploaded clip
	// The lens on a two-lens camera, as its storage channel ("0", "10", or
	// "1" and "11" for standard quality); empty when the list does not say.
	Channel string
}

// businessBaseURL is the smart-camera business API host for a region. A
// Taiwan account's camera data lives on the Singapore host; the tw prefix
// does not resolve. Measured with a mijia.camera.v1 in 2026-12.
func businessBaseURL(region string) string {
	switch region {
	case "tw":
		return "https://sg.business.smartcamera.api.io.mi.com"
	case "de", "i2", "ru", "sg", "us":
		return "https://" + region + ".business.smartcamera.api.io.mi.com"
	}
	return "https://business.smartcamera.api.io.mi.com"
}

// CameraEvents lists the alarm events a camera uploaded between begin and end
// (Unix seconds), as Mi Home's camera plugin reads them for its timeline. Only
// motion detected while the camera's alarm is on, within its hours, is there.
// Mi Home's plugins for the IMILAB EC3 (1002859) and EC6 Dual Pro (1018838)
// read their timelines with this same request; the EC3's days before
// CameraAlarmUpgrade come from DeviceMotionEvents instead.
func (a *Account) CameraEvents(did, model string, begin, end int64) ([]CameraEvent, error) {
	var events []CameraEvent
	endMs := end * 1000
	for page := 0; page < cameraEventPages; page++ {
		params := fmt.Sprintf(
			`{"did":"%s","model":"%s","eventType":"Default","beginTime":%d,"endTime":%d,"limit":40,"needMerge":true}`,
			did, model, begin*1000, endMs)
		body, err := a.cloud.RequestGet(businessBaseURL(a.Region), "/common/app/get/eventlist", params)
		if err != nil {
			return events, err
		}

		var v struct {
			Code        int    `json:"code"`
			Description string `json:"description"`
			Data        struct {
				Units []struct {
					CreateTime int64           `json:"createTime"`
					EventType  string          `json:"eventType"`
					Duration   float64         `json:"duration"`
					Channel    json.RawMessage `json:"channel"`
				} `json:"thirdPartPlayUnits"`
				NextTime   int64 `json:"nextTime"`
				IsContinue bool  `json:"isContinue"`
			} `json:"data"`
		}
		if err = json.Unmarshal(body, &v); err != nil {
			return events, err
		}
		if v.Code != 0 {
			return events, fmt.Errorf("xiaomi: event list: %s (%d)", v.Description, v.Code)
		}
		for _, u := range v.Data.Units {
			events = append(events, CameraEvent{
				Start:    u.CreateTime / 1000,
				Types:    u.EventType,
				Duration: u.Duration,
				Channel:  eventChannel(u.Channel),
			})
		}
		// The next page is asked for with the same begin and the end moved to
		// nextTime, as the plugin does.
		if !v.Data.IsContinue || v.Data.NextTime <= 0 || v.Data.NextTime >= endMs {
			break
		}
		endMs = v.Data.NextTime
	}
	return events, nil
}

// eventChannel reads an event's lens, which the list may send as a string or
// as a number, and gives "" when it sends neither.
func eventChannel(raw json.RawMessage) string {
	s := strings.Trim(strings.TrimSpace(string(raw)), `"`)
	if s == "null" {
		return ""
	}
	return s
}

// cameraEventPages bounds the pages read for one span, 40 events each.
const cameraEventPages = 50

// CameraAlarmUpgrade reads when a camera's alarm events moved to the event
// list (Unix seconds). Mi Home's plugin for the IMILAB EC3 (1002859) reads
// days before it from the account's device data instead, with
// DeviceMotionEvents, and the day it falls on from both sides of it. 0 means
// every day is on the event list.
func (a *Account) CameraAlarmUpgrade(did, model string) (int64, error) {
	params := fmt.Sprintf(`{"did":"%s","model":"%s","region":"%s"}`, did, model,
		alarmRegion(a.Region))
	body, err := a.cloud.RequestGet(businessBaseURL(a.Region),
		"/miot/camera/app/v2/get/alarmSwitch", params)
	if err != nil {
		return 0, err
	}
	var v struct {
		Code        int    `json:"code"`
		Description string `json:"description"`
		Data        struct {
			UpgradeTime int64 `json:"upgradeTime"`
		} `json:"data"`
	}
	if err = json.Unmarshal(body, &v); err != nil {
		return 0, err
	}
	if v.Code != 0 {
		return 0, fmt.Errorf("xiaomi: alarm switch: %s (%d)", v.Description, v.Code)
	}
	return v.Data.UpgradeTime, nil
}

// alarmRegion is the region the plugin names in its smart-camera calls: "CN"
// on the mainland servers and "US" everywhere else. The plugin goes by the
// phone's language; the account's region says the same for the viewer.
func alarmRegion(region string) string {
	if region == "" || region == "cn" {
		return "CN"
	}
	return "US"
}

// DeviceMotionEvents lists the motion events a camera kept in the account's
// device data between begin and end (Unix seconds, both included), where Mi
// Home's older alarm list reads them. They say only that something moved.
func (a *Account) DeviceMotionEvents(did string, begin, end int64) ([]CameraEvent, error) {
	var events []CameraEvent
	for page := 0; page < cameraEventPages && end >= begin; page++ {
		params := fmt.Sprintf(
			`{"did":"%s","type":"event","key":"motion","time_start":%d,"time_end":%d,"limit":%d}`,
			did, begin, end, deviceEventLimit)
		res, err := a.request("/user/get_user_device_data", params)
		if err != nil {
			return events, err
		}
		found, oldest, err := parseDeviceEvents(res)
		if err != nil {
			return events, err
		}
		events = append(events, found...)
		// Newest first, so the next page ends just before the oldest so far,
		// as the plugin asks for it.
		if len(found) < deviceEventLimit {
			break
		}
		end = oldest - 1
	}
	return events, nil
}

// deviceEventLimit is the page size the plugin asks the device data for.
const deviceEventLimit = 50

// parseDeviceEvents reads one page of device data events and the oldest time
// on it.
func parseDeviceEvents(res []byte) ([]CameraEvent, int64, error) {
	var items []struct {
		Time int64 `json:"time"`
	}
	if err := json.Unmarshal(res, &items); err != nil {
		return nil, 0, err
	}
	events := make([]CameraEvent, 0, len(items))
	var oldest int64
	for _, item := range items {
		if item.Time <= 0 {
			continue
		}
		events = append(events, CameraEvent{Start: item.Time, Types: "ObjectMotion"})
		if oldest == 0 || item.Time < oldest {
			oldest = item.Time
		}
	}
	return events, oldest, nil
}

// WakeUp nudges a battery-powered camera or doorbell awake before connecting.
func (a *Account) WakeUp(did string) error {
	const params = `{"id":1,"method":"wakeup","params":{"video":"1"}}`
	_, err := a.request("/home/rpc/"+did, params)
	return err
}

// --- MIoT ------------------------------------------------------------------
//
// Camera settings and PTZ presets are ordinary MIoT properties and actions, so
// they ride the same authenticated session as everything else rather than
// needing a separately extracted device token.

// MiotProp addresses one property, optionally carrying a value to write.
type MiotProp struct {
	Did   string `json:"did"`
	Siid  int    `json:"siid"`
	Piid  int    `json:"piid"`
	Value any    `json:"value,omitempty"`
}

// Raw performs an arbitrary signed call against the account's regional IoT API
// and returns the decrypted result.
//
// The named calls above are the endpoints this app needs. Xiaomi has many more,
// none of them documented, and reaching one means signing a request the same way
// a named call does. Firmware lookup is the reason it exists: the OTA image a
// camera would install is the only published artifact containing the camera's
// own side of the protocol.
func (a *Account) Raw(apiURL, params string) (json.RawMessage, error) {
	if params == "" {
		params = "{}"
	}
	return a.request(apiURL, params)
}

func (a *Account) MiotGet(did string, props []MiotProp) (json.RawMessage, error) {
	for i := range props {
		props[i].Did = did
	}
	body, err := json.Marshal(map[string]any{"params": props})
	if err != nil {
		return nil, err
	}
	return a.request("/miotspec/prop/get", string(body))
}

func (a *Account) MiotSet(did string, props []MiotProp) (json.RawMessage, error) {
	for i := range props {
		props[i].Did = did
	}
	body, err := json.Marshal(map[string]any{"params": props})
	if err != nil {
		return nil, err
	}
	return a.request("/miotspec/prop/set", string(body))
}

func (a *Account) MiotAction(did string, siid, aiid int, in []any) (json.RawMessage, error) {
	if in == nil {
		in = []any{}
	}
	body, err := json.Marshal(map[string]any{
		"params": map[string]any{
			"did": did, "siid": siid, "aiid": aiid, "in": in,
		},
	})
	if err != nil {
		return nil, err
	}
	return a.request("/miotspec/action", string(body))
}

// --- Registry --------------------------------------------------------------

// Registry keeps the signed-in accounts and the in-progress login, so the
// bridge's stateless JSON API can still model a multi-step conversation.
type Registry struct {
	mu       sync.Mutex
	accounts map[string]*Account
	pending  *Cloud
}

func NewRegistry() *Registry {
	return &Registry{accounts: map[string]*Account{}}
}

// BeginLogin starts a fresh username/password login, discarding any previous
// half-finished attempt.
func (r *Registry) BeginLogin(username, password string) error {
	r.mu.Lock()
	r.pending = NewCloud(AppXiaomiHome)
	c := r.pending
	r.mu.Unlock()

	return c.Login(username, password)
}

func (r *Registry) SubmitCaptcha(code string) error {
	c, err := r.pendingCloud()
	if err != nil {
		return err
	}
	return c.LoginWithCaptcha(code)
}

func (r *Registry) SubmitVerify(ticket string) error {
	c, err := r.pendingCloud()
	if err != nil {
		return err
	}
	return c.LoginWithVerify(ticket)
}

func (r *Registry) pendingCloud() (*Cloud, error) {
	r.mu.Lock()
	defer r.mu.Unlock()
	if r.pending == nil {
		return nil, errors.New("xiaomi: no login is in progress")
	}
	return r.pending, nil
}

// CompletePending promotes a finished login into a stored account. Region is
// not discoverable from the login itself, so the caller supplies it.
func (r *Registry) CompletePending(region string) (*Account, error) {
	r.mu.Lock()
	defer r.mu.Unlock()

	if r.pending == nil {
		return nil, errors.New("xiaomi: no login is in progress")
	}

	userID, token := r.pending.UserToken()
	if userID == "" {
		return nil, errors.New("xiaomi: login did not complete")
	}

	acc := &Account{UserID: userID, Region: region, Token: token, cloud: r.pending}
	r.accounts[userID] = acc
	r.pending = nil
	return acc, nil
}

// Restore signs in from a saved pass token.
func (r *Registry) Restore(userID, region, token string) (*Account, error) {
	c := NewCloud(AppXiaomiHome)
	if err := c.LoginWithToken(userID, token); err != nil {
		return nil, err
	}

	newID, newToken := c.UserToken()
	if newID == "" {
		newID = userID
	}
	if newToken == "" {
		newToken = token
	}

	acc := &Account{UserID: newID, Region: region, Token: newToken, cloud: c}

	r.mu.Lock()
	r.accounts[newID] = acc
	r.mu.Unlock()

	return acc, nil
}

// Get returns a signed-in account, or an error naming the missing one.
func (r *Registry) Get(userID string) (*Account, error) {
	r.mu.Lock()
	defer r.mu.Unlock()

	if acc := r.accounts[userID]; acc != nil {
		return acc, nil
	}
	return nil, fmt.Errorf("xiaomi: account %s is not signed in", userID)
}

func (r *Registry) Forget(userID string) {
	r.mu.Lock()
	delete(r.accounts, userID)
	r.mu.Unlock()
}
