// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

//go:build tfwsim

package tfw

import (
	"context"
	"encoding/hex"
	"encoding/json"
	"errors"
	"testing"
	"time"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"

	"github.com/jeremyhahn/trusted-firmware/sdk/go/internal/simproc"
)

// readSimResponse reads from the simulator until one whole response frame has
// arrived and returns its bytes. Event frames the simulator sends in between
// are skipped: a recording holds only the exchange's response.
func readSimResponse(t *testing.T, conn *simproc.Conn) []byte {
	t.Helper()
	var buf []byte
	chunk := make([]byte, 256)
	require.NoError(t, conn.SetReadDeadline(time.Now().Add(5*time.Second)))
	for {
		f, n, err := Decode(buf)
		switch {
		case err == nil && f.IsEvent():
			buf = buf[n:]
			continue
		case err == nil:
			return buf[:n]
		case !errors.Is(err, ErrShortFrame):
			require.NoError(t, err, "simulator answered %x", buf)
		}
		m, rerr := conn.Read(chunk)
		require.NoError(t, rerr, "reading the simulator's response after %x", buf)
		buf = append(buf, chunk[:m]...)
	}
}

// storePinRecording is the recording of the release whose tfwsim left SPI off
// until its first use. It drives pins 8 and 13, which the store of today's
// tfwsim holds from boot.
const storePinRecording = "v0.4.2-alpha-tfwsim"

// frameAnswer is what a simulator gives for a recorded call: the response to
// its one request, and the status and value the current SDK reads from it.
type frameAnswer struct {
	resp   string
	status Status
	value  string
}

// frameReplay is a recording replayed on a simulator. differs holds, by call
// name, the answers that are not the recorded ones; each must occur.
type frameReplay struct {
	recording string
	sim       simproc.Binary
	differs   map[string]frameAnswer
}

// frameReplays gives the replays of a recording: on tfwsim, and for the one
// that drives the store's pins also on the image that has no store, which
// gives every recorded answer.
func frameReplays(recording string) []frameReplay {
	if recording != storePinRecording {
		return []frameReplay{{recording: recording, sim: simproc.Software}}
	}
	return []frameReplay{
		{recording: recording, sim: simproc.OTABoot},
		{recording: recording, sim: simproc.Software, differs: storePinAnswers},
	}
}

// storePinAnswers are the calls on pins 8 and 13 that tfwsim answers otherwise
// than its v0.4.2-alpha release did: the store holds them as its chip select
// and the SPI clock, so a write is refused, no timer is set for the later
// timer calls to find, and pin 13 reads the clock's idle level.
var storePinAnswers = map[string]frameAnswer{
	"SetPinMode/13/output": {resp: "a50307900dca53", status: StatusErrReservedPin, value: "null"},
	"DigitalWrite/13/high": {resp: "a50308920d9919", status: StatusErrReservedPin, value: "null"},
	"DigitalRead/13":       {resp: "a504099100007424", status: StatusOK, value: "false"},
	"TimerSet/13/low/5s":   {resp: "a5030a940d5fdd", status: StatusErrReservedPin, value: "null"},
	"TimerQuery/13": {resp: "a5090b96000000000000007280", status: StatusOK,
		value: `{"Active":false,"HeldLevel":false,"Remaining":0}`},
	"TimerCancel/13": {resp: "a5030c950cef4c", status: StatusErrNoSlot, value: "null"},
	"Tone/8/440":     {resp: "a50313a30daf9c", status: StatusErrReservedPin, value: "null"},
}

// TestFrameGoldensReplayAgainstTfwsim is the simulator half of the recorded
// frames guard (row #1547): every request frame an earlier release's SDK sent,
// as testdata/frames/ keeps it, goes byte for byte to the current tfwsim, which
// must answer with the response that release's image gave; and the current SDK
// must decode that answer to the value and status the recording holds. A
// changed command id, frame layout, status code or payload layout in the
// firmware fails here even when the SDK changed with it. The answers a replay
// lists as different must be exactly those listed.
func TestFrameGoldensReplayAgainstTfwsim(t *testing.T) {
	for _, g := range frameGoldens {
		for _, p := range frameReplays(g.name) {
			t.Run(g.name+"/"+p.sim.Name, func(t *testing.T) {
				replayFrames(t, g, p)
			})
		}
	}
}

// replayFrames sends a recording's requests to the simulator p names and holds
// each answer to the recorded one, or to the one p lists in its place.
func replayFrames(t *testing.T, g frameGolden, p frameReplay) {
	t.Helper()
	rec := readFrameRecording(t, g.name)
	require.Len(t, rec.Calls, len(g.calls), "one recorded call per call of its list")
	conn := simproc.Start(t, p.sim)
	link := &frameReplayLink{}
	d := New(link, WithTimeout(time.Second))
	differed := 0
	for i, fc := range g.calls {
		r := rec.Calls[i]
		require.Equal(t, fc.name, r.Call, "call %d", i)
		if a, ok := p.differs[r.Call]; ok {
			require.Len(t, r.Frames, 1, "%s: a listed difference is one exchange", r.Call)
			require.NotEqual(t, r.Frames[0].Resp, a.resp, "%s: listed as different with the recorded answer", r.Call)
			r.Frames = []frameExchange{{Req: r.Frames[0].Req, Resp: a.resp}}
			r.Status, r.Value = uint8(a.status), json.RawMessage(a.value)
			differed++
		}
		live := make([]frameExchange, 0, len(r.Frames))
		for _, ex := range r.Frames {
			req, err := hex.DecodeString(ex.Req)
			require.NoError(t, err, "%s: request hex", r.Call)
			_, err = conn.Write(req)
			require.NoError(t, err, "%s: writing the request", r.Call)
			resp := hex.EncodeToString(readSimResponse(t, conn))
			assert.Equal(t, ex.Resp, resp, "%s: the simulator's answer to request %s", r.Call, ex.Req)
			live = append(live, frameExchange{Req: ex.Req, Resp: resp})
		}

		link.frames = live
		value, status, err := frameOutcome(fc.run(context.Background(), d))
		require.NoError(t, err, "%s: the current SDK on the simulator's answer", r.Call)
		assert.Empty(t, link.frames, "%s: recorded requests the SDK did not send", r.Call)
		assert.Equal(t, r.Status, status, "%s: status", r.Call)
		assert.JSONEq(t, string(r.Value), string(value), "%s: value", r.Call)
	}
	assert.Len(t, p.differs, differed, "every listed difference names a recorded call")
}
