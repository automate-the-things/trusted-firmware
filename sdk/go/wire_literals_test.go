// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package tfw

import (
	"fmt"
	"regexp"
	"sort"
	"testing"

	"github.com/stretchr/testify/require"
)

// The mirror tests compare the Go constants with the C headers, so a number
// changed on both sides at once passes them. This table states each wire
// number a third time, as a literal: a failure here is a wire break, not a
// table to update. A new command or status is added to it (#1713).

type wireLiteral struct {
	name  string
	value uint64
}

// wireStatusLiterals is every member of tfw_status_t.
var wireStatusLiterals = []wireLiteral{
	{"TFW_OK", 0},
	{"TFW_ERR_CRC", 1},
	{"TFW_ERR_FRAMING", 2},
	{"TFW_ERR_TOO_LONG", 3},
	{"TFW_ERR_UNKNOWN_CMD", 4},
	{"TFW_ERR_BAD_ARGC", 5},
	{"TFW_ERR_BAD_PIN", 6},
	{"TFW_ERR_UNSUPPORTED", 7},
	{"TFW_ERR_BUSY", 8},
	{"TFW_ERR_TIMEOUT", 9},
	{"TFW_ERR_NACK", 10},
	{"TFW_ERR_RANGE", 11},
	{"TFW_ERR_NO_SLOT", 12},
	{"TFW_ERR_RESERVED_PIN", 13},
	{"TFW_ERR_CRYPTO", 14},
	{"TFW_ERR_NOT_PROVISIONED", 15},
	{"TFW_ERR_PROTECTED_REGION", 16},
	{"TFW_ERR_AUTH_REQUIRED", 17},
	{"TFW_ERR_INTERNAL", 18},
	{"TFW_ERR_BAD_STATE", 19},
	{"TFW_ERR_NO_STORE", 20},
}

// wireCommandLiterals is every TFW_CMD_* id.
var wireCommandLiterals = []wireLiteral{
	{"TFW_CMD_CAPS", 0x00},
	{"TFW_CMD_PING", 0x01},
	{"TFW_CMD_RESET", 0x02},
	{"TFW_CMD_SYS_INFO", 0x03},
	{"TFW_CMD_WDT_SET", 0x04},
	{"TFW_CMD_SLEEP", 0x05},
	{"TFW_CMD_APP_INFO", 0x06},
	{"TFW_CMD_APP_CMD", 0x07},
	{"TFW_CMD_PIN_MODE", 0x10},
	{"TFW_CMD_DIGITAL_READ", 0x11},
	{"TFW_CMD_DIGITAL_WRITE", 0x12},
	{"TFW_CMD_TIMER_SET", 0x14},
	{"TFW_CMD_TIMER_CANCEL", 0x15},
	{"TFW_CMD_TIMER_QUERY", 0x16},
	{"TFW_CMD_ANALOG_READ", 0x20},
	{"TFW_CMD_ADC_REF", 0x21},
	{"TFW_CMD_PWM_WRITE", 0x22},
	{"TFW_CMD_TONE", 0x23},
	{"TFW_CMD_NO_TONE", 0x24},
	{"TFW_CMD_PULSE_IN", 0x30},
	{"TFW_CMD_PULSE_COUNT_START", 0x31},
	{"TFW_CMD_PULSE_COUNT_READ", 0x32},
	{"TFW_CMD_PULSE_COUNT_STOP", 0x33},
	{"TFW_CMD_PULSE_CAPTURE", 0x34},
	{"TFW_CMD_EEPROM_READ", 0x40},
	{"TFW_CMD_EEPROM_WRITE", 0x41},
	{"TFW_CMD_I2C_XFER", 0x50},
	{"TFW_CMD_SPI_XFER", 0x51},
	{"TFW_CMD_ONEWIRE_RESET", 0x52},
	{"TFW_CMD_ONEWIRE_WRITE", 0x53},
	{"TFW_CMD_ONEWIRE_READ", 0x54},
	{"TFW_CMD_I2C_CONFIG", 0x55},
	{"TFW_CMD_SPI_CONFIG", 0x56},
	{"TFW_CMD_ATTEST", 0x60},
	{"TFW_CMD_AUTH_CHALLENGE", 0x61},
	{"TFW_CMD_AUTH_RESPONSE", 0x62},
	{"TFW_CMD_ATTEST_CERT", 0x63},
	{"TFW_CMD_ATTEST_CSR", 0x64},
	{"TFW_CMD_OTA_BEGIN", 0x68},
	{"TFW_CMD_OTA_DATA", 0x69},
	{"TFW_CMD_OTA_END", 0x6A},
	{"TFW_CMD_OTA_STATUS", 0x6B},
	{"TFW_CMD_OTA_INFO", 0x6C},
	{"TFW_CMD_OTA_ACTIVATE", 0x6D},
	{"TFW_CMD_OTA_CONFIRM", 0x6E},
	{"TFW_CMD_OTA_AUTH", 0x6F},
	{"TFW_CMD_PROV_INFO", 0x70},
	{"TFW_CMD_PROV_WRITE_CONFIG", 0x71},
	{"TFW_CMD_PROV_LOCK", 0x72},
	{"TFW_CMD_PROV_GENKEY", 0x73},
	{"TFW_CMD_PROV_PUBKEY", 0x74},
	{"TFW_CMD_PROV_SEED_UDS", 0x75},
	{"TFW_CMD_HSM_HEARTBEAT", 0x76},
	{"TFW_CMD_HSM_REPORT", 0x77},
	{"TFW_CMD_HSM_VERDICT", 0x78},
	{"TFW_CMD_HSM_SELECT", 0x79},
	{"TFW_CMD_HSM_LOAD", 0x7A},
	{"TFW_CMD_PROV_WRITE_PUBKEY", 0x7B},
	{"TFW_CMD_HSM_RECORD_READ", 0x7C},
}

// wireCommandNames returns every TFW_CMD_* macro protocolH defines, whatever
// the spelling of its value.
func wireCommandNames(protocolH []byte) []string {
	var names []string
	for _, m := range regexp.MustCompile(`(?m)^#define[ \t]+(TFW_CMD_\w+)\b`).FindAllSubmatch(protocolH, -1) {
		names = append(names, string(m[1]))
	}
	return names
}

// wireLiteralDrift lists, sorted, every way the two headers differ from the
// literal tables: a wrong value, a name the header lacks or gives no plain
// number, and a header name the table lacks. Empty when they agree.
func wireLiteralDrift(protocolH, statusH []byte) []string {
	var out []string
	check := func(table []wireLiteral, names []string, value func(string) (uint64, bool), format string) {
		pinned := map[string]bool{}
		for _, l := range table {
			pinned[l.name] = true
			got, ok := value(l.name)
			if !ok {
				out = append(out, l.name+": pinned but not a number in the header")
				continue
			}
			if got != l.value {
				out = append(out, fmt.Sprintf("%s: "+format+" in the header, pinned as "+format, l.name, got, l.value))
			}
		}
		for _, name := range names {
			if !pinned[name] {
				out = append(out, name+": in the header but not pinned")
			}
		}
	}
	check(wireCommandLiterals, wireCommandNames(protocolH),
		func(name string) (uint64, bool) { return protoHeaderDefine(protocolH, name) }, "0x%02X")
	check(wireStatusLiterals, statusEnumMembers(statusH),
		func(name string) (uint64, bool) { return headerEnumValue(statusH, name) }, "%d")
	sort.Strings(out)
	return out
}

func TestWireNumbersMatchTheirLiterals(t *testing.T) {
	drift := wireLiteralDrift(mirrorReadHeader(t, protoProtocolH), mirrorReadHeader(t, mirrorStatusH))
	require.Emptyf(t, drift, "a wire number moved: command ids and status codes extend, they never renumber")
}

func TestWireLiteralsSeeADrift(t *testing.T) {
	protocolH := mirrorReadHeader(t, protoProtocolH)
	statusH := mirrorReadHeader(t, mirrorStatusH)

	for _, tc := range []struct {
		name          string
		inStatus      bool
		pattern, repl string
		want          string
	}{
		{"a moved command", false, `(?m)^(#define TFW_CMD_PING\s+)0x01u`, "${1}0x0Fu",
			"TFW_CMD_PING: 0x0F in the header, pinned as 0x01"},
		{"an added command", false, `(?m)^(#define TFW_CMD_PING\s.*)$`, "${1}\n#define TFW_CMD_NEW_THING 0x7Du",
			"TFW_CMD_NEW_THING: in the header but not pinned"},
		{"a moved status", true, `(?m)^(\s*TFW_ERR_BUSY\s*=\s*)8,`, "${1}30,",
			"TFW_ERR_BUSY: 30 in the header, pinned as 8"},
		{"a removed status", true, `(?m)^\s*TFW_ERR_NACK\s*=.*\n`, "",
			"TFW_ERR_NACK: pinned but not a number in the header"},
		{"an added status without a value", true, `(?m)^(\s*TFW_ERR_NO_STORE\s*=\s*20)(.*)$`, "${1},${2}\n    TFW_ERR_NEW_THING",
			"TFW_ERR_NEW_THING: in the header but not pinned"},
		{"an added status on another's line", true, `(?m)^(\s*TFW_ERR_NO_STORE\s*=\s*20)`, "${1}, TFW_ERR_NEW_THING",
			"TFW_ERR_NEW_THING: in the header but not pinned"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			p, st := protocolH, statusH
			src := &p
			if tc.inStatus {
				src = &st
			}
			edited := regexp.MustCompile(tc.pattern).ReplaceAll(*src, []byte(tc.repl))
			require.NotEqual(t, string(*src), string(edited), "the fixture no longer finds its line")
			*src = edited
			require.Equal(t, []string{tc.want}, wireLiteralDrift(p, st))
		})
	}
}
