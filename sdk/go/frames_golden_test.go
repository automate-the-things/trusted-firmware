package tfw

import (
	"bytes"
	"context"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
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

// frameGoldens are the recordings the replay reads.
var frameGoldens = []string{"v0.4.2-alpha-tfwsim"}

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
	for _, name := range frameGoldens {
		rec := readFrameRecording(t, name)
		require.Len(t, rec.Calls, len(frameCalls), "%s: one recorded call per frameCalls entry", name)
		link := &frameReplayLink{}
		d := New(link, WithTimeout(time.Second))
		for i, fc := range frameCalls {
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
	rec := readFrameRecording(t, frameGoldens[0])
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
