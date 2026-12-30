// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package peer

import (
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"

	"github.com/jeremyhahn/trusted-firmware/sdk/go/internal/simproc"
)

// processBound bounds an open that starts a real process or talks to a real
// socket. None of these opens waits for it to pass, so it is long enough for
// a loaded machine.
const processBound = time.Minute

// fakeClock puts the TCP reset deadline on a clock that only sleep and the
// returned advance move, for the test's span. A reset command's own bound
// stays on the wall clock.
func fakeClock(t *testing.T) (advance func(time.Duration)) {
	t.Helper()
	savedNow, savedSleep := now, sleep
	t.Cleanup(func() { now, sleep = savedNow, savedSleep })
	var mu sync.Mutex
	clock := time.Unix(0, 0)
	advance = func(d time.Duration) {
		mu.Lock()
		defer mu.Unlock()
		clock = clock.Add(d)
	}
	now = func() time.Time {
		mu.Lock()
		defer mu.Unlock()
		return clock
	}
	sleep = advance
	return advance
}

// stubOpenPort makes openPort hand back port (or err) for the test's span.
func stubOpenPort(t *testing.T, port io.ReadWriteCloser, err error) {
	t.Helper()
	restore := openPort
	t.Cleanup(func() { openPort = restore })
	openPort = func(string, int) (io.ReadWriteCloser, error) { return port, err }
}

// resettingQMP is a QMP server that takes the reset and sends its event.
func resettingQMP(t *testing.T) string {
	t.Helper()
	return fakeQMP(t, func(c net.Conn, dec *json.Decoder) {
		// As long as the open it serves is given.
		_ = c.SetDeadline(time.Now().Add(processBound))
		_, _ = c.Write([]byte(qmpGreeting))
		expect(dec)
		_, _ = c.Write([]byte(`{"return": {}}` + "\n"))
		expect(dec)
		_, _ = c.Write([]byte(`{"return": {}}` + "\n"))
		_, _ = c.Write([]byte(`{"timestamp": {"seconds": 1, "microseconds": 3}, "event": "RESET"}` + "\n"))
	})
}

func TestOpenCmdAndOpenQMP(t *testing.T) {
	const port = "ttyBOARD"
	absent := func(t *testing.T) string { return filepath.Join(t.TempDir(), "absent") }
	tests := []struct {
		name    string
		openErr error
		purge   error
		open    func(t *testing.T) (io.ReadWriteCloser, error)
		wantErr string // "" for success
	}{
		{
			name:    "cmd: the port does not open",
			openErr: errors.New("no such port"),
			open:    func(*testing.T) (io.ReadWriteCloser, error) { return OpenCmd(port, []string{"true"}, processBound) },
			wantErr: "no such port",
		},
		{
			name:    "cmd: the reset command fails",
			open:    func(*testing.T) (io.ReadWriteCloser, error) { return OpenCmd(port, []string{"false"}, processBound) },
			wantErr: "resetting the board",
		},
		{
			name: "cmd: the board boots",
			open: func(*testing.T) (io.ReadWriteCloser, error) { return OpenCmd(port, []string{"true"}, processBound) },
		},
		{
			name:    "qmp: the port does not open",
			openErr: errors.New("no such port"),
			open: func(t *testing.T) (io.ReadWriteCloser, error) {
				return OpenQMP(port, absent(t), processBound)
			},
			wantErr: "no such port",
		},
		{
			name: "qmp: nothing listens on the socket",
			open: func(t *testing.T) (io.ReadWriteCloser, error) {
				return OpenQMP(port, absent(t), processBound)
			},
			wantErr: ResetEnv,
		},
		{
			name:  "qmp: the purge fails",
			purge: errors.New("purge refused"),
			open: func(t *testing.T) (io.ReadWriteCloser, error) {
				return OpenQMP(port, absent(t), processBound)
			},
			wantErr: "purging the receive buffer",
		},
		{
			name: "qmp: the board boots",
			open: func(t *testing.T) (io.ReadWriteCloser, error) {
				return OpenQMP(port, resettingQMP(t), processBound)
			},
		},
	}
	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			r := &resettablePort{purgeErr: tt.purge}
			var p io.ReadWriteCloser = &bootAfterPurge{r, []byte{0xA5, 0x01}}
			if tt.openErr != nil {
				p = nil
			}
			stubOpenPort(t, p, tt.openErr)
			c, err := tt.open(t)
			if tt.wantErr != "" {
				if err == nil || !strings.Contains(err.Error(), tt.wantErr) {
					t.Fatalf("err = %v, want it to mention %q", err, tt.wantErr)
				}
				if tt.openErr == nil {
					if !strings.Contains(err.Error(), port) {
						t.Fatalf("err = %v, want it to name the port %s", err, port)
					}
					if !r.closed {
						t.Fatal("the port was left open after a failed start")
					}
				}
				return
			}
			if err != nil {
				t.Fatal(err)
			}
			got := make([]byte, 8)
			n, err := c.Read(got)
			if err != nil || string(got[:n]) != "\xa5\x01" {
				t.Fatalf("first read = %x, %v; want the BOOT event a501", got[:n], err)
			}
		})
	}
}

// A tcp: port with a reset command (make hw-test BOARD=stm32h573i-dk
// PORT=tcp:<board>:21574 HW_RESET=cmd:...) runs the command, then dials the
// board over TCP: the serial opener is never asked for the tcp: address.
func TestStartOnATCPPortResetsThenDials(t *testing.T) {
	stubOpenPort(t, nil, errors.New("the serial opener was asked for a tcp: port"))
	l, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = l.Close() }()
	mark := filepath.Join(t.TempDir(), "reset")
	resetFirst := make(chan bool, 1)
	go func() {
		c, err := l.Accept()
		if err != nil {
			resetFirst <- false
			return
		}
		_, statErr := os.Stat(mark)
		resetFirst <- statErr == nil
		_, _ = c.Write([]byte{0xA5})
		_, _ = io.Copy(io.Discard, c)
	}()
	t.Setenv(PortEnv, TCPPrefix+l.Addr().String())
	t.Setenv(BoardEnv, "stm32h573i-dk")
	t.Setenv(ResetEnv, "cmd:touch "+mark)
	c := Start(t, simproc.Binary{})
	if !<-resetFirst {
		t.Fatal("the board was dialled before its reset command ran")
	}
	got := make([]byte, 1)
	if n, err := c.Read(got); err != nil || n != 1 || got[0] != 0xA5 {
		t.Fatalf("first read = %x, %v; want the board's a5", got[:n], err)
	}
}

// A board still booting after its reset refuses the first dials: they are
// made again until it answers, within the bound.
func TestOpenCmdRedialsATCPBoardStillBooting(t *testing.T) {
	saved, pause := dialTCP, tcpRedialPause
	t.Cleanup(func() { dialTCP, tcpRedialPause = saved, pause })
	tcpRedialPause = time.Millisecond
	dials := 0
	a, b := net.Pipe()
	t.Cleanup(func() { _ = a.Close(); _ = b.Close() })
	dialTCP = func(string, string, time.Duration) (io.ReadWriteCloser, error) {
		dials++
		if dials < 3 {
			return nil, errors.New("connection refused")
		}
		return nopDeadline{a}, nil
	}
	c, err := OpenCmd(TCPPrefix+"board:21574", []string{"true"}, processBound)
	if err != nil {
		t.Fatalf("OpenCmd: %v", err)
	}
	_ = c.Close()
	if dials != 3 {
		t.Fatalf("dials = %d, want 3", dials)
	}
}

// lateWire is a wire that is not a net.Conn and records its Close.
type lateWire struct{ closed *bool }

func (lateWire) Read([]byte) (int, error)    { return 0, io.EOF }
func (lateWire) Write(p []byte) (int, error) { return len(p), nil }
func (w lateWire) Close() error              { *w.closed = true; return nil }

// TestOpenCmdTCPResetKeepsOneDeadline: the hook and every dial share one
// absolute deadline. Each dial is given only what is left of it, none starts
// with nothing left, a connection completed past it is closed and refused,
// and the whole sequence returns within the bound.
func TestOpenCmdTCPResetKeepsOneDeadline(t *testing.T) {
	const bound = 400 * time.Millisecond
	const slack = 150 * time.Millisecond
	saved, pause, hook := dialTCP, tcpRedialPause, runHook
	t.Cleanup(func() {
		dialTCP, tcpRedialPause, runHook = saved, pause, hook
	})
	tcpRedialPause = time.Millisecond

	// The hook, a dial or a pause advances the fake clock by its duration,
	// so the deadline arithmetic is exact and nothing waits on the wall
	// clock. The hook is a stub because a real one is bounded by the wall
	// clock, which a loaded machine outruns.
	const hookTakes = 40 * time.Millisecond
	advance := fakeClock(t)
	runHook = func(_ string, b time.Duration) error {
		if b != bound {
			t.Errorf("hook bound = %v, want %v", b, bound)
		}
		advance(hookTakes)
		return nil
	}

	t.Run("a late connection is refused", func(t *testing.T) {
		var bounds []time.Duration
		closed := false
		dialTCP = func(_, _ string, b time.Duration) (io.ReadWriteCloser, error) {
			bounds = append(bounds, b)
			if len(bounds) < 3 {
				advance(120 * time.Millisecond)
				return nil, errors.New("connection refused")
			}
			// A dial that takes all it was given, and a little more.
			advance(b + 20*time.Millisecond)
			return lateWire{&closed}, nil
		}
		start := now()
		c, err := OpenCmd(TCPPrefix+"board:21574", []string{"true"}, bound)
		elapsed := now().Sub(start)
		if err == nil {
			_ = c.Close()
			t.Fatal("OpenCmd accepted a connection completed past the deadline")
		}
		if !errors.Is(err, errResetDeadline) {
			t.Fatalf("err = %v, want errResetDeadline", err)
		}
		if !closed {
			t.Fatal("the late connection was not closed")
		}
		if elapsed > bound+slack {
			t.Fatalf("OpenCmd took %v, want within %v", elapsed, bound+slack)
		}
		for i, b := range bounds {
			if b <= 0 || b > bound-hookTakes {
				t.Fatalf("dial %d bound = %v, want in (0, %v]", i, b, bound-hookTakes)
			}
		}
		if last := bounds[len(bounds)-1]; last > bound-200*time.Millisecond {
			t.Fatalf("last dial bound = %v, want only what was left", last)
		}
	})

	t.Run("refusals stop at the deadline", func(t *testing.T) {
		dials := 0
		dialTCP = func(_, _ string, b time.Duration) (io.ReadWriteCloser, error) {
			dials++
			if b <= 0 {
				t.Errorf("dial %d started with bound %v", dials, b)
			}
			advance(min(b, 50*time.Millisecond))
			return nil, errors.New("connection refused")
		}
		start := now()
		c, err := OpenCmd(TCPPrefix+"board:21574", []string{"true"}, bound)
		elapsed := now().Sub(start)
		if err == nil {
			_ = c.Close()
			t.Fatal("OpenCmd succeeded with every dial refused")
		}
		if elapsed > bound+slack {
			t.Fatalf("OpenCmd took %v, want within %v", elapsed, bound+slack)
		}
		if dials < 2 {
			t.Fatalf("dials = %d, want redials within the bound", dials)
		}
	})
}

// A failed reset command, or a board that never answers, is reported with
// the port; a failed reset dials nothing.
func TestOpenCmdOnATCPPortReportsItsFailures(t *testing.T) {
	saved := dialTCP
	t.Cleanup(func() { dialTCP = saved })
	// Only the pauses between dials use up the bound, at no wall time.
	fakeClock(t)
	// A dial takes no time on that clock, so a pause that did not advance it
	// would redial for ever: the stub ends the test past the dials that fit.
	most := int(processBound / tcpRedialPause)
	dials := 0
	dialTCP = func(string, string, time.Duration) (io.ReadWriteCloser, error) {
		dials++
		if dials > most {
			t.Fatalf("dials = %d, want at most %d within %v", dials, most, processBound)
		}
		return nil, fmt.Errorf("dial %d: connection refused", dials)
	}
	const port = TCPPrefix + "board:21574"
	if _, err := OpenCmd(port, []string{"false"}, processBound); err == nil ||
		!strings.Contains(err.Error(), "resetting the board") || !strings.Contains(err.Error(), port) {
		t.Fatalf("err = %v, want the failed reset on %s", err, port)
	}
	if dials != 0 {
		t.Fatalf("a failed reset dialled %d times", dials)
	}
	_, err := OpenCmd(port, []string{"true"}, processBound)
	if last := fmt.Sprintf("dial %d: connection refused", dials); dials < 2 || err == nil ||
		!strings.Contains(err.Error(), last) || !strings.Contains(err.Error(), port) {
		t.Fatalf("err = %v after %d dials, want the last dial's refusal on %s", err, dials, port)
	}
}

// nopDeadline is a connection that is not a net.Conn, so openTCP takes it
// as it is.
type nopDeadline struct{ io.ReadWriteCloser }

func TestStartCmdAndStartQMPNeedAPurgeablePort(t *testing.T) {
	sock := filepath.Join(t.TempDir(), "absent")
	tests := []struct {
		name  string
		start func(io.ReadWriteCloser) error
	}{
		{"cmd", func(p io.ReadWriteCloser) error {
			_, err := startCmd(p, func() error { return nil }, time.Second)
			return err
		}},
		{"qmp", func(p io.ReadWriteCloser) error {
			_, err := startQMP(p, sock, time.Second)
			return err
		}},
	}
	for _, tt := range tests {
		t.Run(tt.name+": no purge", func(t *testing.T) {
			if err := tt.start(&fakePort{}); err == nil || !strings.Contains(err.Error(), "cannot purge") {
				t.Fatalf("err = %v, want a port that cannot purge refused", err)
			}
		})
		t.Run(tt.name+": purge fails", func(t *testing.T) {
			r := &resettablePort{purgeErr: errors.New("purge refused")}
			if err := tt.start(r); err == nil || !strings.Contains(err.Error(), "purge refused") {
				t.Fatalf("err = %v, want the purge failure", err)
			}
		})
	}
}
