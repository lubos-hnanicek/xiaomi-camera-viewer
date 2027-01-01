package cloud

import (
	"encoding/json"
	"sort"
	"strings"
)

// A field name alone is not proof of an available remote connection.
type TransportFacts struct {
	Fields    string `json:"fields"`
	Init      bool   `json:"init_present"`
	PeerShape bool   `json:"peer_format"`
	Vendor    string `json:"vendor"`
	Peer      bool   `json:"peer"`
	Signed    bool   `json:"signed"`
	Params    int    `json:"params"`
	Relay     bool   `json:"relay"`
	Server    bool   `json:"server"`
}

func (a *Account) LastTransport(did string) (TransportFacts, bool) {
	v, ok := a.transportFacts.Load(did)
	if !ok {
		return TransportFacts{}, false
	}
	return v.(TransportFacts), true
}
func summarizeTransport(raw []byte, vendor string, peer, signed bool) TransportFacts {
	f := TransportFacts{Vendor: vendor, Peer: peer, Signed: signed}
	var obj map[string]any
	if json.Unmarshal(raw, &obj) != nil {
		return f
	}
	v, _ := obj["vendor"].(map[string]any)
	params, _ := v["vendor_params"].(map[string]any)
	f.Params = len(params)
	// Report schema only. Never copy arbitrary parameter names or their values.
	names := make([]string, 0)
	for k, item := range params {
		label := "other"
		switch k {
		case "p2p_id", "init_string", "license", "crc_key", "p2p_key", "p2p_type", "p2p_uid", "p2p_pwd", "vendor", "region", "version", "key", "device_id", "uid", "server", "server_list", "relay", "relay_server", "token", "password", "auth_key", "channel", "type", "app_id", "sdk_version", "is_support_tcp", "p2p_license", "p2p_init_string", "device_type":
			label = k
		}
		switch x := item.(type) {
		case string:
			if strings.TrimSpace(x) == "" {
				label += " (empty)"
			}
		case nil:
			label += " (null)"
		case map[string]any:
			label += " (object)"
		case []any:
			label += " (array)"
		case bool:
			label += " (bool)"
		case float64:
			label += " (number)"
		}
		if len(names) < 32 {
			names = append(names, label)
		}
	}
	sort.Strings(names)
	f.Fields = strings.Join(names, ", ")
	id, _ := params["p2p_id"].(string)
	parts := strings.Split(id, "-")
	f.PeerShape = len(parts) == 3 && len(parts[0]) > 0 && len(parts[1]) > 0 && len(parts[2]) > 0
	if f.PeerShape {
		for _, c := range parts[1] {
			if c < '0' || c > '9' {
				f.PeerShape = false
				break
			}
		}
	}
	var visit func(any)
	visit = func(value any) {
		switch m := value.(type) {
		case []any:
			for _, item := range m {
				visit(item)
			}
		case map[string]any:
			for k, item := range m {
				if item == nil {
					continue
				}
				switch x := item.(type) {
				case string:
					if strings.TrimSpace(x) == "" {
						continue
					}
				case bool:
					if !x {
						continue
					}
				case []any:
					if len(x) == 0 {
						continue
					}
				case map[string]any:
					if len(x) == 0 {
						continue
					}
				}
				switch strings.ToLower(strings.ReplaceAll(k, "-", "_")) {
				case "init_string", "p2p_init_string":
					if str, ok := item.(string); ok && strings.TrimSpace(str) != "" {
						f.Init = true
					}
				case "relay", "relay_server", "relay_servers", "relay_addr", "relay_url", "relay_host", "turn", "turn_server", "turn_servers":
					f.Relay = true
				case "p2p_server", "p2p_servers", "server", "servers", "server_list", "server_addr", "stun", "stun_server", "stun_servers", "rendezvous", "ice_servers":
					f.Server = true
				}
				visit(item)
			}
		}
	}
	visit(obj)
	return f
}
