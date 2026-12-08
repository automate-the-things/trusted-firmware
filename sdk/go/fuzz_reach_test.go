package tfw

import (
	"reflect"
	"sort"
	"testing"
)

// fuzzExempt is every exported Device method FuzzReplyParsers does not call,
// with the reason. A method is here because it reads no reply payload (its
// reply carries nothing, or it hands the payload back untouched to a caller
// that parses it), or because another row owns its parser.
var fuzzExempt = map[string]string{
	// Nothing in the reply is read: only Do's status, which FuzzDecode covers.
	"Reset":           "no reply payload read",
	"SetPinMode":      "no reply payload read",
	"DigitalWrite":    "no reply payload read",
	"TimerCancel":     "no reply payload read",
	"SetADCReference": "no reply payload read",
	"EEPROMWrite":     "no reply payload read",
	"PWMWrite":        "no reply payload read",
	"Tone":            "no reply payload read",
	"NoTone":          "no reply payload read",
	"SetI2CClock":     "no reply payload read",
	"ConfigureSPI":    "no reply payload read",
	"OneWireWrite":    "no reply payload read",
	"WriteNetConfig":  "no reply payload read",
	"ProvWriteConfig": "no reply payload read",
	"ProvLock":        "no reply payload read",
	"ProvSeedUDS":     "no reply payload read",
	"AuthResponse":    "no reply payload read",
	"Do":              "returns the decoded frame unparsed; FuzzDecode covers the decoder",
	"Events":          "sends nothing; returns events Do already decoded",

	// Row #618 (OTA) owns these parsers.
	"OTAInfo":     "row #618",
	"OTAActivate": "row #618",
	"OTAAuth":     "row #618",
	"OTAConfirm":  "row #618",
	"OTABegin":    "row #618",
	"OTAData":     "row #618",
	"OTAEnd":      "row #618",
	"OTAStatus":   "row #618",
	"Activate":    "row #618",
	"Confirm":     "row #618",
	"StageImage":  "row #618",
	"Upload":      "row #618",

	// Rows #50 and #283 (HSM) own these parsers.
	"HSMHeartbeat":     "rows #50 and #283",
	"HSMReport":        "rows #50 and #283",
	"HSMVerdict":       "rows #50 and #283",
	"HSMSelect":        "rows #50 and #283",
	"HSMLoad":          "rows #50 and #283",
	"HSMRecordRead":    "rows #50 and #283",
	"HSMRecordReadAll": "rows #50 and #283",
}

// TestFuzzReachCoversEveryDeviceMethod fails when an exported Device method is
// neither driven by FuzzReplyParsers nor exempt with a reason, so a new method
// that parses a reply cannot skip the fuzz target silently. It also fails on
// a stale entry: a name in either list that is no longer a method, or one in
// both.
func TestFuzzReachCoversEveryDeviceMethod(t *testing.T) {
	methods := map[string]bool{}
	typ := reflect.TypeOf(&Device{})
	for i := range typ.NumMethod() {
		methods[typ.Method(i).Name] = true
	}

	fuzzed := map[string]bool{}
	for _, p := range replyParsers {
		if fuzzed[p.name] {
			t.Errorf("replyParsers lists %s twice", p.name)
		}
		fuzzed[p.name] = true
		if !methods[p.name] {
			t.Errorf("replyParsers lists %s, which is not an exported Device method", p.name)
		}
	}
	for name, why := range fuzzExempt {
		switch {
		case !methods[name]:
			t.Errorf("fuzzExempt lists %s, which is not an exported Device method", name)
		case fuzzed[name]:
			t.Errorf("%s is both fuzzed and exempt", name)
		case why == "":
			t.Errorf("fuzzExempt gives %s no reason", name)
		}
	}

	var missing []string
	for name := range methods {
		if !fuzzed[name] && fuzzExempt[name] == "" {
			missing = append(missing, name)
		}
	}
	sort.Strings(missing)
	for _, name := range missing {
		t.Errorf("Device.%s is neither in replyParsers (fuzz_test.go) nor in fuzzExempt with a reason", name)
	}
}
