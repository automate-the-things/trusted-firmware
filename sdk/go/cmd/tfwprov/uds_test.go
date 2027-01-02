// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"bytes"
	"context"
	"errors"
	"io"
	"os"
	"strings"
	"testing"
	"time"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
)

// udsReply is one answer of the fake part. A silent one is never sent.
type udsReply struct {
	status  tfw.Status
	payload []byte
	silent  bool
}

// udsBurn is what a PROV_GENKEY that does not simply work does: whether the
// UDS is burned, and the answer.
type udsBurn struct {
	took  bool
	reply udsReply
}

// udsPart is a fake provisioning image of the eFuse-UDS tier. Its answers are
// those of src/caps/provision_uds.c, held by test/unit/test_provision_uds.c:
//
//   - PROV_PUBKEY: NOT_PROVISIONED, or the point, which burns nothing
//     (test_pubkey_reads_the_point_back_and_burns_nothing)
//   - PROV_GENKEY: the point (test_genkey_returns_the_pinned_point_of_the_uds_it_burned),
//     then PROTECTED_REGION
//   - a burn that fails is a status and the part stays empty
//     (test_a_failed_burn_is_a_status_and_the_part_stays_empty,
//     test_no_free_key_block_is_its_own_status)
//   - a burn that takes can still answer a status
//     (test_a_refused_hmac_after_the_burn_is_a_status_and_pubkey_recovers)
//   - a slot other than 0 is RANGE
//     (test_a_slot_other_than_the_deviceid_is_a_range_error_and_burns_nothing)
//   - every other provisioning command is UNSUPPORTED
//
// It is also the link to itself: a request written is answered at once, and a
// read with nothing to return moves the part's clock past the deadline, so a
// lost reply is a timeout that waits for nothing.
type udsPart struct {
	t      *testing.T
	point  []byte
	burned bool
	// burn replaces what the next PROV_GENKEY does.
	burn *udsBurn
	// reads replaces the answer of the nth PROV_PUBKEY, counted from 1.
	reads map[int]udsReply

	seen     []tfw.Frame
	out      bytes.Buffer
	now      time.Time
	deadline time.Time
}

func newUDSPart(t *testing.T) *udsPart {
	return &udsPart{t: t, point: mustHex(t, p256GeneratorHex), now: time.Unix(0, 0)}
}

func (p *udsPart) device() *tfw.Device {
	return tfw.New(p, tfw.WithTimeout(time.Second), tfw.WithBootWait(0),
		tfw.WithClock(func() time.Time { return p.now }))
}

func (p *udsPart) answer(f tfw.Frame) udsReply {
	switch f.Cmd() {
	case tfw.CmdProvPubKey, tfw.CmdProvGenKey:
		if len(f.Payload) != 1 || f.Payload[0] != 0 {
			return udsReply{status: tfw.StatusErrRange}
		}
	case tfw.CmdProvInfo, tfw.CmdProvWriteConfig, tfw.CmdProvLock, tfw.CmdProvSeedUDS, tfw.CmdProvWritePubKey:
		return udsReply{status: tfw.StatusErrUnsupported}
	default:
		return udsReply{status: tfw.StatusErrUnknownCmd}
	}
	if f.Cmd() == tfw.CmdProvPubKey {
		if r, ok := p.reads[p.count(tfw.CmdProvPubKey)]; ok {
			return r
		}
		if !p.burned {
			return udsReply{status: tfw.StatusErrNotProvisioned}
		}
		return udsReply{payload: p.point}
	}
	if p.burned {
		return udsReply{status: tfw.StatusErrProtectedRegion}
	}
	if b := p.burn; b != nil {
		p.burn = nil
		p.burned = b.took
		return b.reply
	}
	p.burned = true
	return udsReply{payload: p.point}
}

func (p *udsPart) Write(b []byte) (int, error) {
	f, used, err := tfw.Decode(b)
	if err != nil || used != len(b) {
		p.t.Errorf("fake part: a write that is not one request: used %d of %d, %v", used, len(b), err)
		return 0, io.ErrClosedPipe
	}
	p.seen = append(p.seen, f)
	r := p.answer(f)
	if r.silent {
		return len(b), nil
	}
	reply, err := tfw.EncodeResponse(f.Seq, f.Cmd(), r.status, r.payload)
	if err != nil {
		p.t.Errorf("fake part: encoding the reply: %v", err)
		return 0, io.ErrClosedPipe
	}
	p.out.Write(reply)
	return len(b), nil
}

func (p *udsPart) Read(b []byte) (int, error) {
	if p.out.Len() == 0 {
		p.now = p.deadline.Add(time.Nanosecond)
		return 0, os.ErrDeadlineExceeded
	}
	return p.out.Read(b)
}

func (p *udsPart) SetReadDeadline(t time.Time) error {
	p.deadline = t
	return nil
}

func (p *udsPart) commands() []tfw.Cmd {
	out := make([]tfw.Cmd, 0, len(p.seen))
	for _, f := range p.seen {
		out = append(out, f.Cmd())
	}
	return out
}

func (p *udsPart) count(cmd tfw.Cmd) int {
	n := 0
	for _, c := range p.commands() {
		if c == cmd {
			n++
		}
	}
	return n
}

// wantSent fails unless the part was sent exactly these commands.
func (p *udsPart) wantSent(want ...tfw.Cmd) {
	p.t.Helper()
	if got := p.commands(); !equalCmds(got, want) {
		p.t.Fatalf("commands = %v, want %v", got, want)
	}
}

// udsOutput returns what fn prints to stdout.
func udsOutput(t *testing.T, fn func()) string {
	t.Helper()
	r, w, err := os.Pipe()
	if err != nil {
		t.Fatal(err)
	}
	stdout := os.Stdout
	os.Stdout = w
	defer func() { os.Stdout = stdout }()
	fn()
	_ = w.Close()
	out, err := io.ReadAll(r)
	if err != nil {
		t.Fatal(err)
	}
	return string(out)
}

// bakedRecord is a record as --bake-eeprom leaves it: a serial and no point.
func bakedRecord(t *testing.T) string {
	t.Helper()
	path := recordPath(t)
	if err := recordSerial(path, testSerial(t, testSerialHex)); err != nil {
		t.Fatal(err)
	}
	return path
}

func offCurve(t *testing.T) []byte {
	t.Helper()
	xy := mustHex(t, p256GeneratorHex)
	xy[63] ^= 1
	return xy
}

func TestUDSCommitProbesThenBurnsOnce(t *testing.T) {
	p := newUDSPart(t)
	got, err := runUDSCommit(context.Background(), p.device())
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(got, p.point) {
		t.Fatalf("point = %x, want the part's %x", got, p.point)
	}
	p.wantSent(tfw.CmdProvPubKey, tfw.CmdProvGenKey)
	for _, f := range p.seen {
		if !bytes.Equal(f.Payload, []byte{tfw.SlotDeviceID}) {
			t.Errorf("command %v carried %x, want the DeviceID slot", f.Cmd(), f.Payload)
		}
	}
}

func TestUDSCommitRefusesAProvisionedPartBeforeTheBurn(t *testing.T) {
	p := newUDSPart(t)
	p.burned = true
	_, err := runUDSCommit(context.Background(), p.device())
	var ce *commitError
	if !errors.As(err, &ce) {
		t.Fatalf("err = %v, want a *commitError", err)
	}
	for _, w := range []string{p256GeneratorHex, "--verify --record"} {
		if !strings.Contains(err.Error(), w) {
			t.Errorf("err = %q, missing %q", err, w)
		}
	}
	p.wantSent(tfw.CmdProvPubKey)
}

func TestUDSCommitSendsNoBurnWhenTheProbeIsUnclear(t *testing.T) {
	for _, tc := range []struct {
		name  string
		reply udsReply
		is    error
	}{
		{"another status", udsReply{status: tfw.StatusErrCrypto}, tfw.StatusErrCrypto},
		{"no reply", udsReply{silent: true}, tfw.ErrTimeout},
		{"a short reply", udsReply{payload: make([]byte, 63)}, nil},
		{"an off-curve point", udsReply{payload: offCurve(t)}, nil},
		{"an all-zero point", udsReply{payload: make([]byte, 64)}, nil},
	} {
		t.Run(tc.name, func(t *testing.T) {
			p := newUDSPart(t)
			p.reads = map[int]udsReply{1: tc.reply}
			_, err := runUDSCommit(context.Background(), p.device())
			if err == nil {
				t.Fatal("the commit passed")
			}
			if tc.is != nil && !errors.Is(err, tc.is) {
				t.Errorf("err = %v, want it to wrap %v", err, tc.is)
			}
			if !strings.Contains(err.Error(), "nothing was burned") {
				t.Errorf("err = %q, want it to say nothing was burned", err)
			}
			p.wantSent(tfw.CmdProvPubKey)
		})
	}
}

func TestUDSCommitAFailedBurnIsNotRetried(t *testing.T) {
	for _, st := range []tfw.Status{tfw.StatusErrCrypto, tfw.StatusErrNoSlot, tfw.StatusErrBusy} {
		t.Run(st.String(), func(t *testing.T) {
			p := newUDSPart(t)
			p.burn = &udsBurn{reply: udsReply{status: st}}
			_, err := runUDSCommit(context.Background(), p.device())
			if !errors.Is(err, st) {
				t.Fatalf("err = %v, want it to wrap %v", err, st)
			}
			if !strings.Contains(err.Error(), "the part reports no UDS") {
				t.Errorf("err = %q, want it to say the part reports no UDS", err)
			}
			p.wantSent(tfw.CmdProvPubKey, tfw.CmdProvGenKey, tfw.CmdProvPubKey)
		})
	}
}

// wantRecovered commits on a part whose burn takes and whose answer is reply:
// the point is the one the part reads back, and the output says so.
func wantRecovered(t *testing.T, reply udsReply) {
	t.Helper()
	p := newUDSPart(t)
	p.burn = &udsBurn{took: true, reply: reply}
	var got []byte
	var err error
	out := udsOutput(t, func() { got, err = runUDSCommit(context.Background(), p.device()) })
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(got, p.point) {
		t.Fatalf("point = %x, want the part's %x", got, p.point)
	}
	if !strings.Contains(out, "read back") {
		t.Errorf("output %q does not say the point was read back", out)
	}
	p.wantSent(tfw.CmdProvPubKey, tfw.CmdProvGenKey, tfw.CmdProvPubKey)
}

func TestUDSCommitRecoversThePointWhenTheBurnTookButTheReplyWasAStatus(t *testing.T) {
	wantRecovered(t, udsReply{status: tfw.StatusErrCrypto})
}

func TestUDSCommitRecoversThePointWhenTheReplyIsLost(t *testing.T) {
	t.Run("no reply", func(t *testing.T) { wantRecovered(t, udsReply{silent: true}) })
	t.Run("a reply that is not a point", func(t *testing.T) { wantRecovered(t, udsReply{payload: offCurve(t)}) })
}

func TestUDSCommitStopsWhenTheStateIsUnknownAfterTheBurn(t *testing.T) {
	for _, tc := range []struct {
		name string
		read udsReply
		is   error
	}{
		{"another status", udsReply{status: tfw.StatusErrBusy}, tfw.StatusErrBusy},
		{"no reply", udsReply{silent: true}, tfw.ErrTimeout},
		{"an off-curve point", udsReply{payload: offCurve(t)}, nil},
	} {
		t.Run(tc.name, func(t *testing.T) {
			p := newUDSPart(t)
			p.burn = &udsBurn{took: true, reply: udsReply{status: tfw.StatusErrCrypto}}
			p.reads = map[int]udsReply{2: tc.read}
			_, err := runUDSCommit(context.Background(), p.device())
			if !errors.Is(err, tfw.StatusErrCrypto) {
				t.Fatalf("err = %v, want the burn's own status wrapped", err)
			}
			if tc.is != nil && !errors.Is(err, tc.is) {
				t.Errorf("err = %v, want the read's %v wrapped", err, tc.is)
			}
			if !strings.Contains(err.Error(), "--dry-run") {
				t.Errorf("err = %q, want it to name --dry-run", err)
			}
			p.wantSent(tfw.CmdProvPubKey, tfw.CmdProvGenKey, tfw.CmdProvPubKey)
		})
	}
}

func TestUDSCommitRecordedJoinsThePoint(t *testing.T) {
	for _, tc := range []struct {
		name string
		burn *udsBurn
	}{
		{"the burn answers with the point", nil},
		{"the reply is lost", &udsBurn{took: true, reply: udsReply{silent: true}}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			path := bakedRecord(t)
			p := newUDSPart(t)
			p.burn = tc.burn
			if err := udsCommitRecorded(context.Background(), p.device(), path); err != nil {
				t.Fatal(err)
			}
			if got := readFile(t, path); got != goldenRecord {
				t.Fatalf("record after --commit =\n%s", got)
			}
		})
	}
}

func TestUDSCommitRecordedRefusesASecondCommit(t *testing.T) {
	t.Run("the record holds a point", func(t *testing.T) {
		path := recordPath(t)
		writeFile(t, path, goldenRecord)
		p := newUDSPart(t)
		wantRecordError(t, udsCommitRecorded(context.Background(), p.device(), path), "a record with a point")
		p.wantSent()
	})
	t.Run("the part holds a UDS and there is no record", func(t *testing.T) {
		p := newUDSPart(t)
		if err := udsCommitRecorded(context.Background(), p.device(), ""); err != nil {
			t.Fatalf("the first commit: %v", err)
		}
		p.seen = nil
		err := udsCommitRecorded(context.Background(), p.device(), "")
		var ce *commitError
		if !errors.As(err, &ce) {
			t.Fatalf("the second commit: err = %v, want a *commitError", err)
		}
		p.wantSent(tfw.CmdProvPubKey)
	})
}

func TestUDSCommitRecordedLeavesTheRecordWhenTheBurnFails(t *testing.T) {
	for _, tc := range []struct {
		name  string
		burn  udsBurn
		reads map[int]udsReply
	}{
		{"the part stays empty", udsBurn{reply: udsReply{status: tfw.StatusErrCrypto}}, nil},
		{"the state is unknown", udsBurn{took: true, reply: udsReply{silent: true}}, map[int]udsReply{2: {silent: true}}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			path := bakedRecord(t)
			before := readFile(t, path)
			p := newUDSPart(t)
			p.burn, p.reads = &tc.burn, tc.reads
			if err := udsCommitRecorded(context.Background(), p.device(), path); err == nil {
				t.Fatal("the commit passed")
			}
			if got := readFile(t, path); got != before {
				t.Fatalf("a failed commit changed the record to\n%s", got)
			}
		})
	}
}

func TestUDSVerifyPassesAProvisionedPartAndFailsAnEmptyOne(t *testing.T) {
	for _, tc := range []struct {
		name   string
		burned bool
		reads  map[int]udsReply
		want   string
	}{
		{"a provisioned part", true, nil, ""},
		{"an empty part", false, nil, "holds no UDS"},
		{"an off-curve point", true, map[int]udsReply{1: {payload: offCurve(t)}}, "not a point on P-256"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			p := newUDSPart(t)
			p.burned, p.reads = tc.burned, tc.reads
			err := udsVerifyRecorded(context.Background(), p.device(), "")
			if tc.want == "" && err != nil {
				t.Fatalf("--verify: %v", err)
			}
			if tc.want != "" && (err == nil || !strings.Contains(err.Error(), tc.want)) {
				t.Fatalf("err = %v, want %q", err, tc.want)
			}
			p.wantSent(tfw.CmdProvPubKey)
		})
	}
}

// A commit whose reply is lost and whose second read goes unanswered leaves
// the UDS burned and the record without a point. --verify --record finishes
// it, passes again on the same part, and refuses another part's point.
func TestUDSVerifyRecordedJoinsThePointAfterALostReply(t *testing.T) {
	path := bakedRecord(t)
	p := newUDSPart(t)
	p.burn = &udsBurn{took: true, reply: udsReply{silent: true}}
	p.reads = map[int]udsReply{2: {silent: true}}
	if err := udsCommitRecorded(context.Background(), p.device(), path); !errors.Is(err, tfw.ErrTimeout) {
		t.Fatalf("the commit: err = %v, want a timeout", err)
	}
	for _, run := range []string{"the first --verify", "the second --verify"} {
		if err := udsVerifyRecorded(context.Background(), p.device(), path); err != nil {
			t.Fatalf("%s: %v", run, err)
		}
		if got := readFile(t, path); got != goldenRecord {
			t.Fatalf("record after %s =\n%s", run, got)
		}
	}
	other := newUDSPart(t)
	other.burned, other.point = true, mustHex(t, p256DoubleHex)
	wantRecordError(t, udsVerifyRecorded(context.Background(), other.device(), path), "another part")
}

func TestUDSPlanSaysWhatCommitBurns(t *testing.T) {
	for _, tc := range []struct {
		name      string
		burned    bool
		want, not []string
	}{
		{"an empty part", false,
			[]string{"DRY RUN, nothing will be written", "holds no UDS", "burn the UDS eFuse key", "IRREVERSIBLE"},
			[]string{"will refuse"}},
		{"a provisioned part", true,
			[]string{"DRY RUN, nothing will be written", "holds a DeviceID key", p256GeneratorHex, "--commit will refuse this part"},
			[]string{"IRREVERSIBLE"}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			p := newUDSPart(t)
			p.burned = tc.burned
			var err error
			out := udsOutput(t, func() { err = udsPlan(context.Background(), p.device()) })
			if err != nil {
				t.Fatal(err)
			}
			for _, w := range tc.want {
				if !strings.Contains(out, w) {
					t.Errorf("plan printed %q, missing %q", out, w)
				}
			}
			for _, n := range tc.not {
				if strings.Contains(out, n) {
					t.Errorf("plan printed %q, which says %q", out, n)
				}
			}
			p.wantSent(tfw.CmdProvPubKey)
		})
	}
	t.Run("a part that does not answer", func(t *testing.T) {
		p := newUDSPart(t)
		p.reads = map[int]udsReply{1: {silent: true}}
		if err := udsPlan(context.Background(), p.device()); !errors.Is(err, tfw.ErrTimeout) {
			t.Fatalf("err = %v, want a timeout", err)
		}
		p.wantSent(tfw.CmdProvPubKey)
	})
}

// Every step, on an empty part, a provisioned one and one whose burn fails,
// sends the two commands the backend has and no other.
func TestUDSStepsSendOnlyPubKeyAndGenKey(t *testing.T) {
	steps := map[string]func(context.Context, *tfw.Device, string) error{
		"plan":   func(ctx context.Context, d *tfw.Device, _ string) error { return udsPlan(ctx, d) },
		"verify": udsVerifyRecorded,
		"commit": udsCommitRecorded,
	}
	parts := map[string]func(*udsPart){
		"empty":       func(*udsPart) {},
		"provisioned": func(p *udsPart) { p.burned = true },
		"failed burn": func(p *udsPart) { p.burn = &udsBurn{reply: udsReply{status: tfw.StatusErrCrypto}} },
	}
	for step, run := range steps {
		for part, set := range parts {
			t.Run(step+" on "+part, func(t *testing.T) {
				p := newUDSPart(t)
				set(p)
				// Which of these pass is the other tests' subject.
				_ = run(context.Background(), p.device(), bakedRecord(t))
				if len(p.seen) == 0 {
					t.Fatal("the step sent nothing")
				}
				for _, c := range p.commands() {
					if c != tfw.CmdProvPubKey && (c != tfw.CmdProvGenKey || step != "commit") {
						t.Errorf("%s sent command %v", step, c)
					}
				}
			})
		}
	}
}

func TestWritePubKeyOnAUDSPartNamesTheTier(t *testing.T) {
	key := mustHex(t, p256GeneratorHex)
	p := newUDSPart(t)
	err := writePubKey(context.Background(), p.device(), tfw.SlotSecureBootKey, key)
	if !errors.Is(err, tfw.StatusErrUnsupported) {
		t.Fatalf("err = %v, want the part's status wrapped", err)
	}
	if !strings.Contains(err.Error(), "UDS is an eFuse key") {
		t.Fatalf("err = %q, want it to name the tier", err)
	}
	p.wantSent(tfw.CmdProvWritePubKey, tfw.CmdProvInfo)

	// No other answer names the tier.
	e := &element{refuseCmd: tfw.CmdProvWritePubKey, refuseNth: 1, refuseStatus: tfw.StatusErrBadState}
	err = writePubKey(context.Background(), startElement(t, e), tfw.SlotSecureBootKey, key)
	if want := "write public key into slot 15: " + halfNotWritten + ": " + tfw.StatusErrBadState.String(); err == nil || err.Error() != want {
		t.Fatalf("err = %v, want %q", err, want)
	}
}

// udsTierLine is how a wire mode names a part that answers PROV_INFO with
// UNSUPPORTED.
const udsTierLine = "tier      eFuse UDS, or a secure element whose older firmware answers UNSUPPORTED\n"

// provisionPart runs one wire mode with no --config and returns what it
// printed.
func provisionPart(t *testing.T, p *udsPart, mode, record string) (string, error) {
	t.Helper()
	var err error
	out := udsOutput(t, func() { err = provision(context.Background(), p.device(), nil, mode, record) })
	return out, err
}

func TestProvisionCommitRecordedCompletesOnAUDSPart(t *testing.T) {
	path := bakedRecord(t)
	p := newUDSPart(t)
	out, err := provisionPart(t, p, "--commit", path)
	if err != nil {
		t.Fatal(err)
	}
	p.wantSent(tfw.CmdProvInfo, tfw.CmdProvPubKey, tfw.CmdProvGenKey)
	if got := readFile(t, path); got != goldenRecord {
		t.Fatalf("record after --commit =\n%s", got)
	}
	if !strings.HasPrefix(out, udsTierLine) {
		t.Errorf("--commit printed %q, want the tier on the first line", out)
	}
	for _, w := range []string{p256GeneratorHex, "commit: done"} {
		if !strings.Contains(out, w) {
			t.Errorf("--commit printed %q, missing %q", out, w)
		}
	}
}

func TestProvisionASecondCommitOnAUDSPartIsRefused(t *testing.T) {
	path := bakedRecord(t)
	p := newUDSPart(t)
	if _, err := provisionPart(t, p, "--commit", path); err != nil {
		t.Fatalf("the first commit: %v", err)
	}

	p.seen = nil
	out, err := provisionPart(t, p, "--commit", path)
	wantRecordError(t, err, "a second commit with the same record")
	p.wantSent(tfw.CmdProvInfo)
	if strings.Contains(out, "commit: done") {
		t.Errorf("a refused commit printed %q", out)
	}

	p.seen = nil
	_, err = provisionPart(t, p, "--commit", "")
	var ce *commitError
	if !errors.As(err, &ce) {
		t.Fatalf("a second commit with no record: err = %v, want a *commitError", err)
	}
	p.wantSent(tfw.CmdProvInfo, tfw.CmdProvPubKey)
	if got := readFile(t, path); got != goldenRecord {
		t.Fatalf("record after the refusals =\n%s", got)
	}
}

func TestProvisionDryRunAndVerifyOnAUDSPart(t *testing.T) {
	for _, tc := range []struct {
		name, mode string
		burned     bool
		want       string
		fails      bool
	}{
		{"dry-run, empty", "--dry-run", false, "burn the UDS eFuse key", false},
		{"dry-run, provisioned", "--dry-run", true, "--commit will refuse this part", false},
		{"verify, empty", "--verify", false, "", true},
		{"verify, provisioned", "--verify", true, "verify: the part holds a DeviceID key", false},
	} {
		t.Run(tc.name, func(t *testing.T) {
			p := newUDSPart(t)
			p.burned = tc.burned
			out, err := provisionPart(t, p, tc.mode, "")
			if (err != nil) != tc.fails {
				t.Fatalf("err = %v, want a failure: %v", err, tc.fails)
			}
			if tc.fails && strings.Contains(out, "verify:") {
				t.Errorf("a failed --verify printed %q", out)
			}
			if !strings.HasPrefix(out, udsTierLine) {
				t.Errorf("%s printed %q, want the tier on the first line", tc.mode, out)
			}
			if !strings.Contains(out, tc.want) {
				t.Errorf("%s printed %q, missing %q", tc.mode, out, tc.want)
			}
			p.wantSent(tfw.CmdProvInfo, tfw.CmdProvPubKey)
		})
	}
	t.Run("verify joins the point to the record", func(t *testing.T) {
		path := bakedRecord(t)
		p := newUDSPart(t)
		p.burned = true
		if _, err := provisionPart(t, p, "--verify", path); err != nil {
			t.Fatal(err)
		}
		if got := readFile(t, path); got != goldenRecord {
			t.Fatalf("record after --verify =\n%s", got)
		}
	})
	t.Run("a mode provision does not have", func(t *testing.T) {
		p := newUDSPart(t)
		if _, err := provisionPart(t, p, "--erase", ""); err == nil {
			t.Fatal("an unknown mode passed")
		}
		p.wantSent(tfw.CmdProvInfo)
	})
}

func TestProvisionKeepsTheProvisionImageHintForOtherErrors(t *testing.T) {
	for _, st := range []tfw.Status{tfw.StatusErrUnknownCmd, tfw.StatusErrNACK} {
		t.Run(st.String(), func(t *testing.T) {
			e := &element{refuseCmd: tfw.CmdProvInfo, refuseNth: 1, refuseStatus: st}
			err := provision(context.Background(), startElement(t, e), nil, "--commit", "")
			if !errors.Is(err, st) || !strings.Contains(err.Error(), "is this device running a PROVISION=1 image?") {
				t.Fatalf("err = %v, want %v with the PROVISION=1 hint", err, st)
			}
			if got := e.commands(); !equalCmds(got, []tfw.Cmd{tfw.CmdProvInfo}) {
				t.Fatalf("commands = %v, want ProvInfo only", got)
			}
		})
	}
}

// The firmware side is test/unit/test_provision_uds.c's
// test_a_slot_other_than_the_deviceid_is_a_range_error_and_burns_nothing.
func TestProvisionSendsAUDSPartTheDeviceIDSlot(t *testing.T) {
	for _, mode := range []string{"--dry-run", "--verify", "--commit"} {
		p := newUDSPart(t)
		p.burned = mode == "--verify"
		// The lost reply makes --commit send every frame it has.
		p.burn = &udsBurn{took: true, reply: udsReply{silent: true}}
		if _, err := provisionPart(t, p, mode, ""); err != nil {
			t.Fatalf("%s: %v", mode, err)
		}
		slots := 0
		for _, f := range p.seen {
			if f.Cmd() == tfw.CmdProvInfo {
				continue
			}
			slots++
			if !bytes.Equal(f.Payload, []byte{tfw.SlotDeviceID}) {
				t.Errorf("%s: command %v carries %x, want the DeviceID slot", mode, f.Cmd(), f.Payload)
			}
		}
		if slots == 0 {
			t.Errorf("%s sent no frame with a slot", mode)
		}
	}
}

func TestProvisionConfigFollowsTheTier(t *testing.T) {
	for _, mode := range []string{"--dry-run", "--verify", "--commit"} {
		t.Run(mode+" with no --config on an element part", func(t *testing.T) {
			e := &element{pub: mustHex(t, p256GeneratorHex), lock: [2]byte{0x55, 0x55}}
			dev := startElement(t, e)
			var err error
			out := udsOutput(t, func() { err = provision(context.Background(), dev, nil, mode, "") })
			if err == nil || !strings.Contains(err.Error(), "--config is required on a secure-element part") {
				t.Fatalf("err = %v, want --config required, with the tier named", err)
			}
			if !strings.HasPrefix(out, "tier      secure element\n") {
				t.Errorf("printed %q, want the tier on the first line", out)
			}
			if got := e.commands(); !equalCmds(got, []tfw.Cmd{tfw.CmdProvInfo}) {
				t.Fatalf("commands = %v, want ProvInfo only", got)
			}
		})
		t.Run(mode+" with --config on a UDS part", func(t *testing.T) {
			p := newUDSPart(t)
			err := provision(context.Background(), p.device(), testTemplate(), mode, "")
			if err == nil || !strings.Contains(err.Error(), "--config has no meaning on an eFuse-UDS part") {
				t.Fatalf("err = %v, want --config refused, with the tier named", err)
			}
			p.wantSent(tfw.CmdProvInfo)
		})
	}
}

// Older firmware passes an element's execution error through PROV_INFO, so
// UNSUPPORTED there does not prove an eFuse UDS: the text names both parts.
// The point such an element answers proves a DeviceID key, not a UDS.
func TestProvisionSaysOfAnOlderElementOnlyWhatItProves(t *testing.T) {
	const held = "the part %s a DeviceID key (eFuse UDS, or a secure element whose older firmware answers UNSUPPORTED)"
	holds, alreadyHolds := strings.Replace(held, "%s", "holds", 1), strings.Replace(held, "%s", "already holds", 1)
	for _, tc := range []struct{ mode, out, err string }{
		{"--dry-run", udsTierLine +
			"\nplan -- DRY RUN, nothing will be written\n\n" +
			"  " + holds + "; deviceid " + p256GeneratorHex + "\n" +
			"  NOTE: --commit will refuse this part: an eFuse UDS is burned once and cannot be replaced.\n", ""},
		{"--verify", udsTierLine +
			"deviceid  " + p256GeneratorHex + "\n" +
			"verify: " + holds + ", and its point is on P-256\n", ""},
		{"--commit", udsTierLine,
			alreadyHolds + "; an eFuse UDS cannot be replaced; its DeviceID is " + p256GeneratorHex +
				"; --verify --record joins it to a record"},
	} {
		t.Run(tc.mode, func(t *testing.T) {
			e := &element{pub: mustHex(t, p256GeneratorHex), infoStatus: tfw.StatusErrUnsupported}
			dev := startElement(t, e)
			var err error
			out := udsOutput(t, func() { err = provision(context.Background(), dev, nil, tc.mode, "") })
			if out != tc.out {
				t.Errorf("printed\n%q\nwant\n%q", out, tc.out)
			}
			got := ""
			if err != nil {
				got = err.Error()
			}
			if got != tc.err {
				t.Errorf("err =\n%q\nwant\n%q", got, tc.err)
			}
			if got := e.commands(); !equalCmds(got, []tfw.Cmd{tfw.CmdProvInfo, tfw.CmdProvPubKey}) {
				t.Errorf("commands = %v, want ProvInfo, then ProvPubKey", got)
			}
		})
	}
}

// Whatever the part holds and whether --config is given, a text that depends
// on the UNSUPPORTED names both parts.
func TestProvisionNamesBothPartsThatAnswerUnsupported(t *testing.T) {
	for _, mode := range []string{"--dry-run", "--verify", "--commit"} {
		for name, tmpl := range map[string]*template{"no --config": nil, "--config": testTemplate()} {
			t.Run(mode+" with "+name, func(t *testing.T) {
				e := &element{pub: mustHex(t, p256GeneratorHex), infoStatus: tfw.StatusErrUnsupported}
				dev := startElement(t, e)
				var err error
				out := udsOutput(t, func() { err = provision(context.Background(), dev, tmpl, mode, "") })
				texts := []string{out}
				if tmpl != nil {
					if err == nil {
						t.Fatal("--config was taken")
					}
					texts = append(texts, err.Error())
				}
				for _, text := range texts {
					for _, w := range []string{"eFuse", "a secure element whose older firmware"} {
						if !strings.Contains(text, w) {
							t.Errorf("%q does not name %q", text, w)
						}
					}
				}
				for _, c := range e.commands() {
					if c != tfw.CmdProvInfo && c != tfw.CmdProvPubKey {
						t.Errorf("sent %v to a part that is not NOT_PROVISIONED", c)
					}
				}
			})
		}
	}
}
