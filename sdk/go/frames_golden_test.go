// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package tfw

import (
	"bytes"
	"context"
	"crypto"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"testing"
	"time"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

// The wire protocol is a public surface (row #1547, docs/public-surface-stability/):
// a host built from this SDK talks to devices still running an earlier
// release. testdata/frames/ keeps the frames tfwsim exchanged with the SDK
// for each call in frameCalls, one file per recording, named with the
// release whose image answered:
//
//	<release>-tfwsim.json  {release, image, calls: [{call, frames:
//	                       [{req, resp}], value, status}]}
//
// req is the request frame the SDK wrote, resp every byte the simulator sent
// back before the next request (an unsolicited EVENT among them, such as the
// boot announcement before the first answer), both hex. value is the call's
// result as encoding/json writes it and status the device's status (0 when
// the call returned no device status).
//
// v0.4.2-alpha-tfwsim.json was recorded from tfwsim built at the
// v0.4.2-alpha tag (the latest release tag when it was recorded), by the
// current SDK, with the recorder in frames_record_tfwsim_test.go:
//
//	make tfwsim  # in a checkout of the tag
//	cd sdk/go && TFWSIM_DIR=<tag checkout>/build/host go test -tags tfwsim . \
//	  -run '^TestRecordFrames$' -update-frames -frames-release v0.4.2-alpha
//
// tree-tfwsim.json holds frameCallsTree, the calls of the command ids the
// release recording lacks, recorded from tfwsim built from this tree when
// they were added (release "tree"); re-record it only when frameCallsTree
// grows, and never the release file:
//
//	make tfwsim
//	cd sdk/go && TFWSIM_DIR=../../build/host go test -tags tfwsim . \
//	  -run '^TestRecordFrames$' -update-frames -frames-release tree
//
// TestFrameGoldensCoverEveryCommand holds every command id of the Go
// constants to a recorded request frame or a frameUnrecorded reason.
//
// The replay runs one Device over the whole recording, in the recorded
// order, so the sequence numbers run as they did. Every request the current
// SDK writes must be the recorded frame byte for byte, and every response
// must decode to the recorded value and status.

// frameCall is one SDK call the recording covers.
type frameCall struct {
	name string
	run  func(ctx context.Context, d *Device) (any, error)
}

// frameCalls are the calls recorded, in order: each command of commands.go
// that tfwsim answers without a peripheral attached, with arguments a
// software-tier image accepts, and two it refuses.
var frameCalls = []frameCall{
	{"Ping", func(ctx context.Context, d *Device) (any, error) { return d.Ping(ctx, []byte("golden")) }},
	{"Caps", func(ctx context.Context, d *Device) (any, error) { return d.Caps(ctx) }},
	{"PinInfo/13", func(ctx context.Context, d *Device) (any, error) { return d.PinInfo(ctx, 13) }},
	{"PinInfo/14", func(ctx context.Context, d *Device) (any, error) { return d.PinInfo(ctx, 14) }},
	{"SysInfo", func(ctx context.Context, d *Device) (any, error) { return d.SysInfo(ctx) }},
	{"AppInfo", func(ctx context.Context, d *Device) (any, error) { return d.AppInfo(ctx) }},
	{"SetPinMode/13/output", func(ctx context.Context, d *Device) (any, error) { return nil, d.SetPinMode(ctx, 13, PinOutput) }},
	{"DigitalWrite/13/high", func(ctx context.Context, d *Device) (any, error) { return nil, d.DigitalWrite(ctx, 13, true) }},
	{"DigitalRead/13", func(ctx context.Context, d *Device) (any, error) { return d.DigitalRead(ctx, 13) }},
	{"TimerSet/13/low/5s", func(ctx context.Context, d *Device) (any, error) { return d.TimerSet(ctx, 13, false, 5*time.Second) }},
	{"TimerQuery/13", func(ctx context.Context, d *Device) (any, error) { return d.TimerQuery(ctx, 13) }},
	{"TimerCancel/13", func(ctx context.Context, d *Device) (any, error) { return nil, d.TimerCancel(ctx, 13, false) }},
	{"SetADCReference/vcc", func(ctx context.Context, d *Device) (any, error) { return nil, d.SetADCReference(ctx, ADCRefVCC) }},
	{"AnalogRead/14", func(ctx context.Context, d *Device) (any, error) { return d.AnalogRead(ctx, 14) }},
	{"EEPROMWrite/0x200", func(ctx context.Context, d *Device) (any, error) {
		return nil, d.EEPROMWrite(ctx, 0x200, []byte{0xde, 0xad, 0xbe, 0xef})
	}},
	{"EEPROMRead/0x200", func(ctx context.Context, d *Device) (any, error) { return d.EEPROMRead(ctx, 0x200, 4) }},
	{"EEPROMWrite/0x000/protected", func(ctx context.Context, d *Device) (any, error) {
		return nil, d.EEPROMWrite(ctx, 0x000, []byte{0x00})
	}},
	{"PWMWrite/9", func(ctx context.Context, d *Device) (any, error) { return nil, d.PWMWrite(ctx, 9, 128) }},
	{"Tone/8/440", func(ctx context.Context, d *Device) (any, error) { return nil, d.Tone(ctx, 8, 440) }},
	{"NoTone/8", func(ctx context.Context, d *Device) (any, error) { return nil, d.NoTone(ctx, 8) }},
	{"SetI2CClock/100k", func(ctx context.Context, d *Device) (any, error) { return nil, d.SetI2CClock(ctx, 100_000) }},
	{"ConfigureSPI/mode0", func(ctx context.Context, d *Device) (any, error) {
		return nil, d.ConfigureSPI(ctx, SPIMode0, SPIClockDiv128, false)
	}},
	{"DigitalRead/255/bad-pin", func(ctx context.Context, d *Device) (any, error) { return d.DigitalRead(ctx, 255) }},
}

// frameCallsTree are the calls of every command id the release recording
// does not cover, recorded from tfwsim built from this tree (tree-tfwsim.json,
// release "tree"): the release recording keeps one entry per frameCalls entry
// and stays byte for byte as that release's image answered it, so new calls
// go here and never there. The software tier refuses most of them (no app,
// no element, no provisioning jig, no HSM channel): a refusal still pins the
// request frame the SDK writes and the status the image answers with. Reset
// comes last, since the image reboots after answering it.
var frameCallsTree = []frameCall{
	{"AppCommand/0", func(ctx context.Context, d *Device) (any, error) { return d.AppCommand(ctx, 0, nil) }},
	{"PulseIn/2/high/10ms", func(ctx context.Context, d *Device) (any, error) {
		return d.PulseIn(ctx, 2, true, 10*time.Millisecond)
	}},
	{"PulseCapture/2/high/4/10ms", func(ctx context.Context, d *Device) (any, error) {
		return d.PulseCapture(ctx, 2, true, 4, 10*time.Millisecond)
	}},
	{"I2CTransfer/0x50", func(ctx context.Context, d *Device) (any, error) { return d.I2CTransfer(ctx, 0x50, []byte{0x00}, 1) }},
	{"SPITransfer/10", func(ctx context.Context, d *Device) (any, error) { return d.SPITransfer(ctx, 10, []byte{0x9f, 0x00}) }},
	{"OneWireReset/7", func(ctx context.Context, d *Device) (any, error) { return d.OneWireReset(ctx, 7) }},
	{"OneWireWrite/7", func(ctx context.Context, d *Device) (any, error) { return nil, d.OneWireWrite(ctx, 7, []byte{0xcc}) }},
	{"OneWireRead/7", func(ctx context.Context, d *Device) (any, error) { return d.OneWireRead(ctx, 7, 1) }},
	{"Attest", func(ctx context.Context, d *Device) (any, error) { return d.Attest(ctx, []byte("golden-nonce-016")) }},
	{"AttestCert", func(ctx context.Context, d *Device) (any, error) {
		return d.AttestCert(ctx, []byte("golden-nonce-032-golden-nonce-32"))
	}},
	// AttestCSR sends nothing to an image whose CAPS lack FeatureAttestCSR,
	// as the software tier's do: the frame goes through Do, with the payload
	// AttestCSR writes, the nonce as is.
	{"Do/AttestCSR", func(ctx context.Context, d *Device) (any, error) {
		var b [AliasNonceLen]byte
		f, err := d.Do(ctx, CmdAttestCSR, b[:])
		return f.Payload, err
	}},
	{"AuthChallenge", func(ctx context.Context, d *Device) (any, error) { return d.AuthChallenge(ctx) }},
	{"AuthResponse", func(ctx context.Context, d *Device) (any, error) {
		return nil, d.AuthResponse(ctx, frameFixedSigner{}, make([]byte, AuthNonceLen), make([]byte, SerialLen))
	}},
	{"OTAInfo/0", func(ctx context.Context, d *Device) (any, error) { return d.OTAInfo(ctx, 0) }},
	{"OTAStatus", func(ctx context.Context, d *Device) (any, error) {
		state, n, err := d.OTAStatus(ctx)
		return []any{state, n}, err
	}},
	{"OTABegin/64", func(ctx context.Context, d *Device) (any, error) { return nil, d.OTABegin(ctx, 64) }},
	{"OTAData/0", func(ctx context.Context, d *Device) (any, error) { return nil, d.OTAData(ctx, 0, make([]byte, 32)) }},
	{"OTAEnd", func(ctx context.Context, d *Device) (any, error) { return nil, d.OTAEnd(ctx) }},
	{"OTAAuth/zero", func(ctx context.Context, d *Device) (any, error) {
		var sig [OTAAuthSigLen]byte
		return nil, d.OTAAuth(ctx, sig)
	}},
	{"OTAConfirm", func(ctx context.Context, d *Device) (any, error) { return nil, d.OTAConfirm(ctx) }},
	{"ProvInfo", func(ctx context.Context, d *Device) (any, error) { return d.ProvInfo(ctx) }},
	{"ProvWriteConfig/0", func(ctx context.Context, d *Device) (any, error) {
		return nil, d.ProvWriteConfig(ctx, 0, make([]byte, 32))
	}},
	{"ProvLock/0", func(ctx context.Context, d *Device) (any, error) { return nil, d.ProvLock(ctx, 0, 1) }},
	{"ProvGenKey/0", func(ctx context.Context, d *Device) (any, error) { return d.ProvGenKey(ctx, 0) }},
	{"ProvPubKey/0", func(ctx context.Context, d *Device) (any, error) { return d.ProvPubKey(ctx, 0) }},
	{"ProvSeedUDS/0", func(ctx context.Context, d *Device) (any, error) { return nil, d.ProvSeedUDS(ctx, 0) }},
	{"ProvWritePubKey/0", func(ctx context.Context, d *Device) (any, error) {
		return nil, d.ProvWritePubKey(ctx, 0, make([]byte, 64))
	}},
	{"HSMHeartbeat", func(ctx context.Context, d *Device) (any, error) { return d.HSMHeartbeat(ctx) }},
	{"HSMReport/4", func(ctx context.Context, d *Device) (any, error) { return d.HSMReport(ctx, 4) }},
	{"HSMVerdict/0", func(ctx context.Context, d *Device) (any, error) { return d.HSMVerdict(ctx, 0) }},
	{"HSMSelect/0", func(ctx context.Context, d *Device) (any, error) { return d.HSMSelect(ctx, 0) }},
	{"HSMLoad/8", func(ctx context.Context, d *Device) (any, error) { return d.HSMLoad(ctx, make([]byte, 8)) }},
	{"HSMRecordRead/0", func(ctx context.Context, d *Device) (any, error) { return d.HSMRecordRead(ctx, 0) }},
	{"OTAActivate/0", func(ctx context.Context, d *Device) (any, error) { return nil, d.OTAActivate(ctx, 0) }},
	{"Reset/soft", func(ctx context.Context, d *Device) (any, error) { return nil, d.Reset(ctx, ResetSoft) }},
}

// frameFixedSigner answers AuthResponse with one fixed DER signature, so the
// request frame is the same every run (an ECDSA key signs with a fresh k).
// No image holds the key behind it: the device refuses it.
type frameFixedSigner struct{}

func (frameFixedSigner) Public() crypto.PublicKey { return nil }

func (frameFixedSigner) Sign(io.Reader, []byte, crypto.SignerOpts) ([]byte, error) {
	return []byte{0x30, 0x06, 0x02, 0x01, 0x01, 0x02, 0x01, 0x01}, nil
}

// frameUnrecorded names the command ids no recording carries, each with its
// reason: only an id whose frames tfwsim cannot answer, or never answers the
// same twice. Every id has a recorded request or an entry here, and an entry
// for an id a recording carries, or that no Go constant has, is stale.
var frameUnrecorded = map[Cmd]string{}

type frameExchange struct {
	Req  string `json:"req"`
	Resp string `json:"resp"`
}

type frameRecord struct {
	Call   string          `json:"call"`
	Frames []frameExchange `json:"frames"`
	Value  json.RawMessage `json:"value"`
	Status uint8           `json:"status"`
}

type frameRecording struct {
	Release string        `json:"release"`
	Image   string        `json:"image"`
	Calls   []frameRecord `json:"calls"`
}

// frameGolden is one recording and the calls it was recorded from.
type frameGolden struct {
	name  string
	calls []frameCall
}

// frameGoldens are the recordings the replay reads.
var frameGoldens = []frameGolden{
	{"v0.4.2-alpha-tfwsim", frameCalls},
	{"tree-tfwsim", frameCallsTree},
}

// frameOutcome is what the test compares: the call's value as JSON and the
// device status it returned. An error that carries no device status fails
// the call outright.
func frameOutcome(v any, err error) (json.RawMessage, uint8, error) {
	var st Status
	switch {
	case err == nil:
	case errors.As(err, &st):
		v = nil
	default:
		return nil, 0, err
	}
	raw, merr := json.Marshal(v)
	if merr != nil {
		return nil, 0, merr
	}
	return raw, uint8(st), nil
}

// frameReplayLink checks each request against the recording and answers
// with the recorded response bytes.
type frameReplayLink struct {
	frames  []frameExchange
	written int
	rx      bytes.Buffer
}

func (l *frameReplayLink) Write(p []byte) (int, error) {
	if len(l.frames) == 0 {
		return 0, fmt.Errorf("request %d (%x) is past the recording", l.written, p)
	}
	want, err := hex.DecodeString(l.frames[0].Req)
	if err != nil {
		return 0, err
	}
	resp, err := hex.DecodeString(l.frames[0].Resp)
	if err != nil {
		return 0, err
	}
	if !bytes.Equal(want, p) {
		return 0, fmt.Errorf("request %d is %x, recorded %x", l.written, p, want)
	}
	l.frames = l.frames[1:]
	l.written++
	l.rx.Write(resp)
	return len(p), nil
}

func (l *frameReplayLink) Read(p []byte) (int, error) { return l.rx.Read(p) }

func readFrameRecording(t *testing.T, name string) frameRecording {
	t.Helper()
	raw, err := os.ReadFile(filepath.Join("testdata", "frames", name+".json"))
	require.NoError(t, err)
	var rec frameRecording
	require.NoError(t, json.Unmarshal(raw, &rec), name)
	return rec
}

func TestFrameGoldensReplayToTheirRecordedValues(t *testing.T) {
	for _, g := range frameGoldens {
		name := g.name
		rec := readFrameRecording(t, name)
		require.Len(t, rec.Calls, len(g.calls), "%s: one recorded call per call of its list", name)
		link := &frameReplayLink{}
		d := New(link, WithTimeout(time.Second))
		for i, fc := range g.calls {
			r := rec.Calls[i]
			require.Equal(t, fc.name, r.Call, "%s: call %d", name, i)
			require.NotEmpty(t, r.Frames, "%s %s: no frames", name, r.Call)
			link.frames = r.Frames
			value, status, err := frameOutcome(fc.run(context.Background(), d))
			require.NoError(t, err, "%s %s", name, r.Call)
			assert.Empty(t, link.frames, "%s %s: recorded requests the SDK did not send", name, r.Call)
			assert.Equal(t, r.Status, status, "%s %s: status", name, r.Call)
			assert.JSONEq(t, string(r.Value), string(value), "%s %s: value", name, r.Call)
		}
	}
}

// A changed response byte reaches the decoded value or the frame check: the
// replay is not passing on bytes it never reads. The byte changed is the
// last of the Ping echo, which the SDK returns as is.
func TestFrameGoldenAChangedResponseIsSeen(t *testing.T) {
	rec := readFrameRecording(t, frameGoldens[0].name)
	ping := rec.Calls[0]
	require.Equal(t, "Ping", ping.Call)
	ex := ping.Frames[len(ping.Frames)-1]
	resp, err := hex.DecodeString(ex.Resp)
	require.NoError(t, err)
	at := bytes.LastIndex(resp, []byte("golden"))
	require.Positive(t, at, "the echo in the Ping response")
	resp[at+5] ^= 0x01
	ex.Resp = hex.EncodeToString(resp)

	link := &frameReplayLink{frames: append(ping.Frames[:len(ping.Frames)-1:len(ping.Frames)-1], ex)}
	_, err = New(link, WithTimeout(time.Second)).Ping(context.Background(), []byte("golden"))
	require.Error(t, err, "a flipped payload byte breaks the frame's CRC")
}

// frameCommandIDs is every command id of the Go constants: the command table
// protocol_constants_test.go checks against the firmware header, and the HSM
// channel commands hsm_constants_test.go checks.
func frameCommandIDs() map[Cmd]string {
	ids := map[Cmd]string{}
	for _, c := range protoCommands {
		ids[c.cmd] = c.goName
	}
	for _, c := range hsmConstants {
		if strings.HasPrefix(c.macro, "TFW_CMD_") {
			ids[Cmd(c.goVal)] = c.goName // #nosec G115 -- a command macro is one byte; hsm_constants_test.go pins it
		}
	}
	return ids
}

// frameRecordedIDs reads the command id of every request frame in the
// recordings: [SOF][LEN][SEQ][OP], OP being the command of a request.
func frameRecordedIDs(t *testing.T) map[Cmd]bool {
	t.Helper()
	seen := map[Cmd]bool{}
	for _, g := range frameGoldens {
		rec := readFrameRecording(t, g.name)
		for _, r := range rec.Calls {
			for _, ex := range r.Frames {
				req, err := hex.DecodeString(ex.Req)
				require.NoError(t, err, "%s %s: request hex", g.name, r.Call)
				require.GreaterOrEqual(t, len(req), 4, "%s %s: request %s is too short to carry a command", g.name, r.Call, ex.Req)
				require.Equal(t, byte(SOF), req[0], "%s %s: request %s does not start a frame", g.name, r.Call, ex.Req)
				seen[Cmd(req[3])] = true
			}
		}
	}
	return seen
}

// frameCoverageGaps returns the ids with neither a recorded request nor an
// exemption, and the exemptions that are stale: for an id a recording
// carries, or for an id no Go constant has.
func frameCoverageGaps(ids map[Cmd]string, recorded map[Cmd]bool, exempt map[Cmd]string) (missing, stale []string) {
	for id, name := range ids {
		if !recorded[id] && exempt[id] == "" {
			missing = append(missing, fmt.Sprintf("%s (0x%02X)", name, uint8(id)))
		}
	}
	for id, why := range exempt {
		switch {
		case ids[id] == "":
			stale = append(stale, fmt.Sprintf("0x%02X (%s): no Go command constant", uint8(id), why))
		case recorded[id]:
			stale = append(stale, fmt.Sprintf("%s (0x%02X): recorded, the exemption (%s) is stale", ids[id], uint8(id), why))
		}
	}
	sort.Strings(missing)
	sort.Strings(stale)
	return missing, stale
}

// Every command id has its request frame in a recording or a named reason in
// frameUnrecorded: a new command, or a recording dropped, fails here.
func TestFrameGoldensCoverEveryCommand(t *testing.T) {
	ids := frameCommandIDs()
	require.Len(t, ids, len(protoCommands)+6, "the command table and the six HSM channel commands, no id shared")
	missing, stale := frameCoverageGaps(ids, frameRecordedIDs(t), frameUnrecorded)
	assert.Empty(t, missing, "command ids with no recorded frame and no frameUnrecorded reason")
	assert.Empty(t, stale, "frameUnrecorded entries that no longer hold")
}

// The coverage check sees a dropped recording, an unknown exempt id and an
// exemption for a recorded id.
func TestFrameCoverageGapsSeesAGap(t *testing.T) {
	ids := map[Cmd]string{CmdPing: "CmdPing", CmdReset: "CmdReset"}
	recorded := map[Cmd]bool{CmdPing: true}

	missing, stale := frameCoverageGaps(ids, recorded, nil)
	assert.Equal(t, []string{fmt.Sprintf("CmdReset (0x%02X)", uint8(CmdReset))}, missing)
	assert.Empty(t, stale)

	missing, stale = frameCoverageGaps(ids, recorded, map[Cmd]string{CmdReset: "reboots"})
	assert.Empty(t, missing)
	assert.Empty(t, stale)

	_, stale = frameCoverageGaps(ids, recorded, map[Cmd]string{CmdReset: "reboots", CmdPing: "echo", 0xEE: "gone"})
	assert.Len(t, stale, 2)
	assert.Contains(t, stale[0]+stale[1], fmt.Sprintf("CmdPing (0x%02X): recorded", uint8(CmdPing)))
	assert.Contains(t, stale[0]+stale[1], "0xEE (gone): no Go command constant")
}
