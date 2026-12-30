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

// The status codes are wire values (row #1547, public-surface-stability): a
// device answers with the numbers in include/tfw/status.h and the SDK reads
// them with the Status constants in status.go. This test reads the header and
// fails, naming the code, when a value differs, when the header drops or adds
// a code the SDK does not map, or when a mapped code has no name.

const mirrorStatusH = "../../include/tfw/status.h"

// statusMirror is every tfw_status_t enumerator and the Status constant that
// mirrors it.
var statusMirror = []struct {
	macro, goName string
	goValue       Status
}{
	{"TFW_OK", "StatusOK", StatusOK},
	{"TFW_ERR_CRC", "StatusErrCRC", StatusErrCRC},
	{"TFW_ERR_FRAMING", "StatusErrFraming", StatusErrFraming},
	{"TFW_ERR_TOO_LONG", "StatusErrTooLong", StatusErrTooLong},
	{"TFW_ERR_UNKNOWN_CMD", "StatusErrUnknownCmd", StatusErrUnknownCmd},
	{"TFW_ERR_BAD_ARGC", "StatusErrBadArgc", StatusErrBadArgc},
	{"TFW_ERR_BAD_PIN", "StatusErrBadPin", StatusErrBadPin},
	{"TFW_ERR_UNSUPPORTED", "StatusErrUnsupported", StatusErrUnsupported},
	{"TFW_ERR_BUSY", "StatusErrBusy", StatusErrBusy},
	{"TFW_ERR_TIMEOUT", "StatusErrTimeout", StatusErrTimeout},
	{"TFW_ERR_NACK", "StatusErrNACK", StatusErrNACK},
	{"TFW_ERR_RANGE", "StatusErrRange", StatusErrRange},
	{"TFW_ERR_NO_SLOT", "StatusErrNoSlot", StatusErrNoSlot},
	{"TFW_ERR_RESERVED_PIN", "StatusErrReservedPin", StatusErrReservedPin},
	{"TFW_ERR_CRYPTO", "StatusErrCrypto", StatusErrCrypto},
	{"TFW_ERR_NOT_PROVISIONED", "StatusErrNotProvisioned", StatusErrNotProvisioned},
	{"TFW_ERR_PROTECTED_REGION", "StatusErrProtectedRegion", StatusErrProtectedRegion},
	{"TFW_ERR_AUTH_REQUIRED", "StatusErrAuthRequired", StatusErrAuthRequired},
	{"TFW_ERR_INTERNAL", "StatusErrInternal", StatusErrInternal},
	{"TFW_ERR_BAD_STATE", "StatusErrBadState", StatusErrBadState},
	{"TFW_ERR_NO_STORE", "StatusErrNoStore", StatusErrNoStore},
}

// statusEnumMembers returns the names of the members of the tfw_status_t
// enum in src, in header order, with or without a value.
func statusEnumMembers(src []byte) []string {
	body := regexp.MustCompile(`(?s)typedef enum \{(.*?)\}\s*tfw_status_t;`).FindSubmatch(src)
	if body == nil {
		return nil
	}
	code := regexp.MustCompile(`(?s)/\*.*?\*/|//[^\n]*`).ReplaceAll(body[1], nil)
	var names []string
	for _, m := range regexp.MustCompile(`(?:^|,)\s*(\w+)`).FindAllSubmatch(code, -1) {
		names = append(names, string(m[1]))
	}
	return names
}

// statusMirrorDrift lists every way the SDK's status table differs from the
// header src, sorted; empty when they agree.
func statusMirrorDrift(src []byte) []string {
	var out []string
	mapped := map[string]bool{}
	for _, c := range statusMirror {
		mapped[c.macro] = true
		want, ok := headerEnumValue(src, c.macro)
		if !ok {
			out = append(out, c.macro+": mapped by "+c.goName+" but not a member of tfw_status_t (renamed or removed?)")
			continue
		}
		if want != uint64(c.goValue) {
			out = append(out, fmt.Sprintf("%s: %d in status.h, %s = %d in the SDK", c.macro, want, c.goName, c.goValue))
		}
	}
	for _, name := range statusEnumMembers(src) {
		if !mapped[name] {
			out = append(out, name+": in status.h but no SDK Status constant")
		}
	}
	sort.Strings(out)
	return out
}

func TestStatusCodesMatchStatusH(t *testing.T) {
	src := mirrorReadHeader(t, mirrorStatusH)
	require.NotEmptyf(t, statusEnumMembers(src), "%s: no typedef enum { ... } tfw_status_t", mirrorStatusH)
	require.Emptyf(t, statusMirrorDrift(src), "%s and sdk/go/status.go disagree", mirrorStatusH)

	// Every mapped code has its own name, so String never reports a code
	// the header defines as unrecognised.
	for _, c := range statusMirror {
		_, ok := statusNames[c.goValue]
		require.Truef(t, ok, "%s has no entry in statusNames", c.goName)
	}
	require.Lenf(t, statusNames, len(statusMirror), "statusNames has %d entries, the header %d codes", len(statusNames), len(statusMirror))
}

func TestStatusMirrorSeesADrift(t *testing.T) {
	src := mirrorReadHeader(t, mirrorStatusH)

	moved := regexp.MustCompile(`(?m)^(\s*TFW_ERR_BUSY\s*=\s*)8,`).ReplaceAll(src, []byte("${1}30,"))
	require.NotEqual(t, src, moved, "the fixture no longer finds TFW_ERR_BUSY = 8")
	require.Equal(t, []string{"TFW_ERR_BUSY: 30 in status.h, StatusErrBusy = 8 in the SDK"}, statusMirrorDrift(moved))

	dropped := regexp.MustCompile(`(?m)^\s*TFW_ERR_NACK\s*=.*\n`).ReplaceAll(src, nil)
	require.Equal(t, []string{"TFW_ERR_NACK: mapped by StatusErrNACK but not a member of tfw_status_t (renamed or removed?)"}, statusMirrorDrift(dropped))

	added := regexp.MustCompile(`(TFW_ERR_NO_STORE\s*=\s*20)`).ReplaceAll(src, []byte("${1},\n    TFW_ERR_NEW_THING = 21"))
	require.Equal(t, []string{"TFW_ERR_NEW_THING: in status.h but no SDK Status constant"}, statusMirrorDrift(added))
}
