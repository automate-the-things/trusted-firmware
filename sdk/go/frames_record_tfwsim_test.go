// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

//go:build tfwsim

package tfw

import (
	"bytes"
	"context"
	"encoding/hex"
	"encoding/json"
	"flag"
	"os"
	"path/filepath"
	"testing"
	"time"

	"github.com/stretchr/testify/require"

	"github.com/jeremyhahn/trusted-firmware/sdk/go/internal/simproc"
)

var (
	updateFrames  = flag.Bool("update-frames", false, "record testdata/frames/<release>-tfwsim.json from the tfwsim in TFWSIM_DIR")
	framesRelease = flag.String("frames-release", "", "the release the recorded tfwsim was built at, the recording's name")
)

// frameRecorder passes the SDK's traffic to the simulator and keeps it: each
// Write starts an exchange, and every byte read until the next Write is that
// exchange's response.
type frameRecorder struct {
	conn   *simproc.Conn
	frames []frameExchange
	resp   bytes.Buffer
}

func (r *frameRecorder) flush() {
	if len(r.frames) > 0 {
		r.frames[len(r.frames)-1].Resp = hex.EncodeToString(r.resp.Bytes())
	}
	r.resp.Reset()
}

func (r *frameRecorder) Write(p []byte) (int, error) {
	r.flush()
	r.frames = append(r.frames, frameExchange{Req: hex.EncodeToString(p)})
	return r.conn.Write(p)
}

func (r *frameRecorder) Read(p []byte) (int, error) {
	n, err := r.conn.Read(p)
	r.resp.Write(p[:n])
	return n, err
}

func (r *frameRecorder) SetReadDeadline(t time.Time) error { return r.conn.SetReadDeadline(t) }

// TestRecordFrames writes the recording TestFrameGoldensReplayToTheirRecordedValues
// replays (frames_golden_test.go says how to run it). Without -update-frames
// it records nothing.
func TestRecordFrames(t *testing.T) {
	if !*updateFrames {
		t.Skip("the recorder: run with -update-frames -frames-release <tag>")
	}
	require.NotEmpty(t, *framesRelease, "-frames-release names the release tfwsim was built at")

	name := *framesRelease + "-tfwsim"
	var calls []frameCall
	for _, g := range frameGoldens {
		if g.name == name {
			calls = g.calls
		}
	}
	require.NotEmpty(t, calls, "%s: no frameGoldens entry names its calls", name)

	rec := &frameRecorder{conn: simproc.Start(t, simproc.Software)}
	d := New(rec, WithTimeout(5*time.Second))
	out := frameRecording{Release: *framesRelease, Image: "tfwsim"}
	for _, fc := range calls {
		rec.frames = nil
		value, status, err := frameOutcome(fc.run(context.Background(), d))
		require.NoError(t, err, fc.name)
		rec.flush()
		out.Calls = append(out.Calls, frameRecord{Call: fc.name, Frames: rec.frames, Value: value, Status: status})
	}

	raw, err := json.MarshalIndent(out, "", "  ")
	require.NoError(t, err)
	path := filepath.Join("testdata", "frames", name+".json")
	require.NoError(t, os.MkdirAll(filepath.Dir(path), 0o750))
	require.NoError(t, os.WriteFile(path, append(raw, '\n'), 0o600))
}
