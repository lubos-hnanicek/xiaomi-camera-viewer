package cloud

import (
	"encoding/json"
	"testing"
)

func TestSharedHomesResponsePreservesNumericIDs(t *testing.T) {
	var response sharedHomesResponse
	err := json.Unmarshal([]byte(`{
		"share": {
			"share_family": [
				{"home_id": 123456789012345, "home_owner": 987654321098765}
			]
		}
	}`), &response)
	if err != nil {
		t.Fatal(err)
	}

	homes := response.Share.ShareFamily
	if len(homes) != 1 {
		t.Fatalf("got %d shared homes, want 1", len(homes))
	}
	if homes[0].HomeID != "123456789012345" || homes[0].HomeOwner != "987654321098765" {
		t.Fatalf("shared home IDs = (%s, %s)", homes[0].HomeID, homes[0].HomeOwner)
	}
}

func TestSharedHomeDevicesResponse(t *testing.T) {
	var response sharedHomeDevicesResponse
	err := json.Unmarshal([]byte(`{
		"device_info": [
			{
				"did": "shared-camera",
				"name": "Shared camera",
				"model": "xiaomi.camera.test",
				"mac": "00:11:22:33:44:55",
				"localip": "192.168.1.20"
			}
		]
	}`), &response)
	if err != nil {
		t.Fatal(err)
	}

	if len(response.DeviceInfo) != 1 {
		t.Fatalf("got %d shared devices, want 1", len(response.DeviceInfo))
	}
	device := response.DeviceInfo[0]
	if device.Did != "shared-camera" || device.Model != "xiaomi.camera.test" ||
		device.MAC != "00:11:22:33:44:55" || device.IP != "192.168.1.20" {
		t.Fatalf("unexpected shared device: %+v", device)
	}
}

func TestCameraDevicesMergesSharedAndOwnedWithoutDuplicates(t *testing.T) {
	owned := &Device{Did: "owned", Model: "xiaomi.camera.indoor"}
	shared := &Device{Did: "shared", Model: "xiaomi.cateye.doorbell"}
	duplicate := &Device{Did: "owned", Model: "xiaomi.camera.indoor"}
	nonCamera := &Device{Did: "plug", Model: "xiaomi.plug.v1"}

	got := cameraDevices(
		[]*Device{owned, nonCamera},
		[]*Device{shared, duplicate, nil},
	)
	if len(got) != 2 {
		t.Fatalf("got %d cameras, want 2: %+v", len(got), got)
	}
	if got[0] != owned || got[1] != shared {
		t.Fatalf("camera order/results = %+v, want owned then shared", got)
	}
}

func TestEventChannelTakesAStringOrANumber(t *testing.T) {
	cases := map[string]string{`"10"`: "10", `0`: "0", `null`: "", ``: ""}
	for in, want := range cases {
		if got := eventChannel(json.RawMessage(in)); got != want {
			t.Errorf("eventChannel(%s) = %q, want %q", in, got, want)
		}
	}
}

func TestBusinessBaseURL(t *testing.T) {
	cases := map[string]string{
		"tw": "https://sg.business.smartcamera.api.io.mi.com",
		"de": "https://de.business.smartcamera.api.io.mi.com",
		"cn": "https://business.smartcamera.api.io.mi.com",
		"":   "https://business.smartcamera.api.io.mi.com",
	}
	for region, want := range cases {
		if got := businessBaseURL(region); got != want {
			t.Errorf("businessBaseURL(%q) = %q, want %q", region, got, want)
		}
	}
}

func TestParseDeviceEventsReadsTimesAndTheOldest(t *testing.T) {
	page := []byte(`[
		{"uid":"1","did":"2","type":"event","key":"motion","value":"[\"a.mp4\",\"k\",\"a.jpg\",\"k\"]","time":1767000300},
		{"uid":"1","did":"2","type":"event","key":"motion","value":"[]","time":1767000100},
		{"uid":"1","did":"2","type":"event","key":"motion","value":"[]","time":0}
	]`)
	events, oldest, err := parseDeviceEvents(page)
	if err != nil {
		t.Fatal(err)
	}
	if len(events) != 2 || events[0].Start != 1767000300 || events[1].Start != 1767000100 {
		t.Fatalf("events = %+v", events)
	}
	if events[0].Types != "ObjectMotion" {
		t.Errorf("types = %q, want ObjectMotion", events[0].Types)
	}
	if oldest != 1767000100 {
		t.Errorf("oldest = %d, want 1767000100", oldest)
	}
	if events, _, err := parseDeviceEvents([]byte(`[]`)); err != nil || len(events) != 0 {
		t.Errorf("empty page = %+v, %v", events, err)
	}
}

func TestAlarmRegionIsCNOnlyOnTheMainland(t *testing.T) {
	for region, want := range map[string]string{"": "CN", "cn": "CN", "de": "US", "sg": "US", "us": "US"} {
		if got := alarmRegion(region); got != want {
			t.Errorf("alarmRegion(%q) = %q, want %q", region, got, want)
		}
	}
}
