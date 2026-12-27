//go:build tfwsim

package tfw

import (
	"context"
	"encoding/hex"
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

// replaySim is the simulator a recording replays against: tfwsim, or for the
// release whose tfwsim left SPI off until its first use, the image that still
// does. Its recording drives pins 8 and 13, which a stager's store holds.
func replaySim(recording string) simproc.Binary {
	if recording == "v0.4.2-alpha-tfwsim" {
		return simproc.OTABoot
	}
	return simproc.Software
}

// TestFrameGoldensReplayAgainstTfwsim is the simulator half of the recorded
// frames guard (row #1547): every request frame an earlier release's SDK sent,
// as testdata/frames/ keeps it, goes byte for byte to the current tfwsim, which
// must answer with the response that release's image gave; and the current SDK
// must decode that answer to the value and status the recording holds. A
// changed command id, frame layout, status code or payload layout in the
// firmware fails here even when the SDK changed with it.
func TestFrameGoldensReplayAgainstTfwsim(t *testing.T) {
	for _, g := range frameGoldens {
		name := g.name
		rec := readFrameRecording(t, name)
		require.Len(t, rec.Calls, len(g.calls), "%s: one recorded call per call of its list", name)
		conn := simproc.Start(t, replaySim(name))
		link := &frameReplayLink{}
		d := New(link, WithTimeout(time.Second))
		for i, fc := range g.calls {
			r := rec.Calls[i]
			require.Equal(t, fc.name, r.Call, "%s: call %d", name, i)
			live := make([]frameExchange, 0, len(r.Frames))
			for _, ex := range r.Frames {
				req, err := hex.DecodeString(ex.Req)
				require.NoError(t, err, "%s %s: request hex", name, r.Call)
				_, err = conn.Write(req)
				require.NoError(t, err, "%s %s: writing the request", name, r.Call)
				resp := hex.EncodeToString(readSimResponse(t, conn))
				assert.Equal(t, ex.Resp, resp, "%s %s: tfwsim's answer to request %s", name, r.Call, ex.Req)
				live = append(live, frameExchange{Req: ex.Req, Resp: resp})
			}

			link.frames = live
			value, status, err := frameOutcome(fc.run(context.Background(), d))
			require.NoError(t, err, "%s %s: the current SDK on tfwsim's answer", name, r.Call)
			assert.Empty(t, link.frames, "%s %s: recorded requests the SDK did not send", name, r.Call)
			assert.Equal(t, r.Status, status, "%s %s: status", name, r.Call)
			assert.JSONEq(t, string(r.Value), string(value), "%s %s: value", name, r.Call)
		}
	}
}
