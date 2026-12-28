// Copyright (c) 2026 Jeremy Hahn
// Copyright (c) 2026 Automate The Things, LLC
//
// This file is part of go-xkms.
//
// go-xkms is dual-licensed:
//
// 1. GNU Affero General Public License v3.0 (AGPL-3.0)
//    See LICENSE file or visit https://www.gnu.org/licenses/agpl-3.0.html
//
// 2. Commercial License
//    Contact licensing@automatethethings.com for commercial licensing options.

package avr

import (
	"bytes"
	"context"
	"io"
	"sync"
	"testing"
	"time"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"

	"github.com/jeremyhahn/go-xkms/pkg/types"
	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

// types.KeyProvider requires a thread-safe implementation and one AVR device is
// a single conversation over one link. These tests are the seam between the
// two.

// TestConcurrentCallsDoNotConsumeEachOthersReplies drives SYS_INFO, PROV_INFO,
// PROV_PUBKEY and the paged ATTEST_CERT from several goroutines at once.
//
// tfw.Device is a strict request/response client: Do takes the next
// sequence number, writes, and reads until a frame with that sequence arrives,
// dropping replies to other sequences on the way. Two goroutines inside Do at
// once therefore eat each other's answers, and AttestCert -- several Do calls
// that must stay contiguous, against a device that regenerates its pages for
// every nonce and keeps no copy -- can splice two certificates into one buffer.
//
// Run under -race, which the suite is, this also reports the unsynchronised
// reads and writes of the device's sequence counter, receive buffer and event
// list directly.
func TestConcurrentCallsDoNotConsumeEachOthersReplies(t *testing.T) {
	device := newAliasDevice(t)
	nonce := bytes.Repeat([]byte{0x5A}, tfw.AliasNonceLen)
	certificate := device.mint(t, nonce)

	point, _ := testPoint(t)
	link := secureElementLink().
		answer(tfw.CmdSysInfo, sysInfoPayload(90*time.Second, 512, tfw.ResetPowerOn)).
		answer(tfw.CmdProvInfo, provInfoPayload(bytes.Repeat([]byte{0x11}, 9), true, true)).
		answer(tfw.CmdProvPubKey, point).
		answerAttestCertRepeating(certificate)

	// What this pins is which reply a caller gets, not how fast: a crossed
	// reply fails at once (the fake link answers EOF once its buffer is
	// drained, and -race reports the unsynchronised access), so it needs no
	// deadline to surface. testConfig's deadline is linkTimeout, one a
	// descheduled holder of the wire on a loaded -race runner cannot reach.
	// Deadlines are pinned by the RequestTimeout tests below.
	config := testConfig()
	b, err := NewBackend(context.Background(), config, newTestDevice(link))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b.Close()) })
	attrs := &types.KeyAttributes{CN: DefaultKeyCN}

	// Each call is a different command, so a crossed reply is not merely a
	// wrong value: the SDK decodes the payload of whatever frame it kept, and
	// every one of these returns an error or the wrong answer when that
	// happens.
	calls := []struct {
		name string
		run  func() error
	}{
		{"health", func() error {
			health, err := b.Health(context.Background())
			if err == nil && health.FreeRAM != 512 {
				return &testMismatch{what: "free ram"}
			}
			return err
		}},
		{"identity", func() error {
			identity, err := b.Identity(context.Background())
			if err == nil && !identity.DataLocked {
				return &testMismatch{what: "data zone lock state"}
			}
			return err
		}},
		{"key", func() error {
			_, err := b.GetKey(context.Background(), attrs)
			return err
		}},
		{"attest", func() error {
			result, err := b.AttestKey(context.Background(), attrs, nonce)
			if err == nil && !bytes.Equal(result.(*Attestation).CertificateDER, certificate) {
				return &testMismatch{what: "alias certificate"}
			}
			return err
		}},
	}

	const rounds = 12
	errs := make(chan error, len(calls)*rounds)
	var wg sync.WaitGroup
	for _, call := range calls {
		for round := 0; round < rounds; round++ {
			wg.Add(1)
			go func(run func() error) {
				defer wg.Done()
				errs <- run()
			}(call.run)
		}
	}
	wg.Wait()
	close(errs)

	for err := range errs {
		require.NoError(t, err, "a concurrent caller was answered with someone else's reply")
	}
}

// TestRequestTimeoutExcludesQueueing pins what Backend's per-call deadline
// bounds: the call's OWN exchange with the device, not the time it spent
// waiting for another caller to finish with the wire first.
//
// The link here holds the wire on one caller's exchange until the test lets it
// go, and the test lets it go only once the callers queued behind it have
// waited longer than RequestTimeout -- while each exchange itself, the only
// thing RequestTimeout is supposed to bound, takes no time at all. A backend
// that started the deadline before Lock would fail every queued caller; this
// asserts every one still succeeds.
// TestBothRegistrationNamesShareOneWire is the migration case: one device in
// both the "tfw" and the "avr" configuration entry, so AutoInitialize calls
// both factories on the same *tfw.Device. The two providers it gets back are
// one conversation, and must hold one lock: two private locks would let a call
// through one name consume a reply to a call through the other, or interleave
// the pages of two alias certificates.
func TestBothRegistrationNamesShareOneWire(t *testing.T) {
	device := newAliasDevice(t)
	nonce := bytes.Repeat([]byte{0x5A}, tfw.AliasNonceLen)
	certificate := device.mint(t, nonce)

	point, _ := testPoint(t)
	link := secureElementLink().
		answer(tfw.CmdSysInfo, sysInfoPayload(90*time.Second, 512, tfw.ResetPowerOn)).
		answer(tfw.CmdProvPubKey, point).
		answerAttestCertRepeating(certificate)

	// As in TestConcurrentCallsDoNotConsumeEachOthersReplies, a crossed reply
	// fails at once, and testConfig's linkTimeout keeps a descheduled holder of
	// the wire on a loaded -race runner from reading as one.
	config := testConfig()
	shared := newTestDevice(link)
	entry := map[string]interface{}{ConfigKeyDevice: shared, ConfigKeyConfig: config}

	current, err := NewKeyProvider(entry)
	require.NoError(t, err)
	legacy, err := NewLegacyKeyProvider(entry)
	require.NoError(t, err)
	t.Cleanup(func() {
		require.NoError(t, current.Close())
		require.NoError(t, legacy.Close())
		wiresMu.Lock()
		defer wiresMu.Unlock()
		assert.NotContains(t, wires, shared, "the last Close must let go of the device's lock")
	})
	require.Same(t, current.(*Backend).wire, legacy.(*Backend).wire,
		"two names for one device must hold one lock")

	attrs := &types.KeyAttributes{CN: DefaultKeyCN}
	var calls []func() error
	for _, provider := range []*Backend{current.(*Backend), legacy.(*Backend)} {
		b := provider
		calls = append(calls,
			func() error {
				health, err := b.Health(context.Background())
				if err == nil && health.FreeRAM != 512 {
					return &testMismatch{what: "free ram"}
				}
				return err
			},
			func() error {
				_, err := b.GetKey(context.Background(), attrs)
				return err
			},
			func() error {
				result, err := b.AttestKey(context.Background(), attrs, nonce)
				if err == nil && !bytes.Equal(result.(*Attestation).CertificateDER, certificate) {
					return &testMismatch{what: "alias certificate"}
				}
				return err
			},
		)
	}

	const rounds = 12
	errs := make(chan error, len(calls)*rounds)
	var wg sync.WaitGroup
	for _, call := range calls {
		for round := 0; round < rounds; round++ {
			wg.Add(1)
			go func(run func() error) {
				defer wg.Done()
				errs <- run()
			}(call)
		}
	}
	wg.Wait()
	close(errs)
	for err := range errs {
		require.NoError(t, err, "a call through one name was answered with a reply meant for the other")
	}
}

// Closing one of two backends on a device leaves the other's lock in place,
// and closing a backend twice gives its share back once.
func TestClosingOneBackendKeepsTheSharedWire(t *testing.T) {
	shared := newTestDevice(secureElementLink())
	a, err := NewBackend(context.Background(), testConfig(), shared)
	require.NoError(t, err)
	b, err := NewBackend(context.Background(), testConfig(), shared)
	require.NoError(t, err)
	require.Same(t, a.wire, b.wire)

	require.NoError(t, a.Close())
	require.NoError(t, a.Close())
	c, err := NewBackend(context.Background(), testConfig(), shared)
	require.NoError(t, err)
	assert.Same(t, b.wire, c.wire, "a second Close must not drop the lock b still holds")

	require.NoError(t, b.Close())
	require.NoError(t, c.Close())
	wiresMu.Lock()
	defer wiresMu.Unlock()
	assert.NotContains(t, wires, shared)
}

// wireRefs is the number of references held on device's shared lock.
func wireRefs(device *tfw.Device) int {
	wiresMu.Lock()
	defer wiresMu.Unlock()
	if w, ok := wires[device]; ok {
		return w.refs
	}
	return 0
}

// attestDeadlineLink records how far off the read deadline of every
// ATTEST_CERT page was when the SDK set it.
type attestDeadlineLink struct {
	*gatedLink
	remaining []time.Duration
}

func (l *attestDeadlineLink) SetReadDeadline(deadline time.Time) error {
	if n := len(l.requests); n > 0 && l.requests[n-1].Cmd() == tfw.CmdAttestCert {
		l.remaining = append(l.remaining, time.Until(deadline))
	}
	return nil
}

// A backend built on a device in use leaves the running call's deadline alone:
// the device's timeout changes only once the new backend holds the wire. The
// call here is a paged ATTEST_CERT held at its first page, and every page must
// be read under the timeout the call began with.
func TestBuildingABackendKeepsTheRunningCallsTimeout(t *testing.T) {
	const (
		running = time.Hour
		rebuilt = time.Minute
	)
	device := newAliasDevice(t)
	nonce := bytes.Repeat([]byte{0x5A}, tfw.AliasNonceLen)
	link := &attestDeadlineLink{gatedLink: newGatedLink(
		secureElementLink().answerAttestCert(device.mint(t, nonce)))}
	shared := newTestDevice(link)

	config := testConfig()
	config.RequestTimeout = running
	a, err := NewBackend(context.Background(), config, shared)
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, a.Close()) })

	attested := make(chan error, 1)
	link.armed.Store(true)
	go func() {
		_, err := a.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
		attested <- err
	}()
	select {
	case <-link.held:
	case err := <-attested:
		t.Fatalf("the attestation never reached the wire: %v", err)
	}

	before := wireRefs(shared)
	built := make(chan error, 1)
	go func() {
		config := testConfig()
		config.RequestTimeout = rebuilt
		b, err := NewBackend(context.Background(), config, shared)
		if err == nil {
			err = b.Close()
		}
		built <- err
	}()
	// The new backend has taken its reference, so it is at the wire lock.
	waiting := assert.Eventually(t, func() bool { return wireRefs(shared) > before },
		linkTimeout, time.Millisecond, "the second backend never reached the wire")
	close(link.release)
	require.NoError(t, <-attested)
	require.NoError(t, <-built)
	require.True(t, waiting)

	require.Greater(t, len(link.remaining), 1, "the certificate must take more than one page")
	for page, remaining := range link.remaining {
		assert.Greater(t, remaining, rebuilt,
			"page %d was read under the timeout of a backend that did not hold the wire", page)
	}
}

// A backend closed in the middle of a call and rebuilt on the same device
// before that call ends shares one lock with it, so the two never talk over
// each other, and Close does not wait for the call.
func TestRebuildingDuringACallKeepsTheSharedWire(t *testing.T) {
	link := newGatedLink(secureElementLink().
		answer(tfw.CmdSysInfo, sysInfoPayload(90*time.Second, 512, tfw.ResetPowerOn)))
	shared := newTestDevice(link)
	a, err := NewBackend(context.Background(), testConfig(), shared)
	require.NoError(t, err)

	called := make(chan error, 1)
	link.armed.Store(true)
	go func() {
		_, err := a.Health(context.Background())
		called <- err
	}()
	select {
	case <-link.held:
	case err := <-called:
		t.Fatalf("the call never reached the wire: %v", err)
	}

	closed := make(chan error, 1)
	go func() { closed <- a.Close() }()
	select {
	case err := <-closed:
		require.NoError(t, err)
	case <-time.After(linkTimeout):
		close(link.release)
		t.Fatal("Close waited for the call on the wire")
	}
	_, err = a.Health(context.Background())
	require.ErrorIs(t, err, ErrBackendClosed)

	type build struct {
		b   *Backend
		err error
	}
	built := make(chan build, 1)
	go func() {
		b, err := NewBackend(context.Background(), testConfig(), shared)
		built <- build{b, err}
	}()
	// The rebuilt backend is at the wire lock beside the running call. With a
	// lock of its own it would answer here, while the call holds the wire.
	waiting := assert.Eventually(t, func() bool { return wireRefs(shared) == 2 },
		linkTimeout, time.Millisecond, "the running call and the rebuilt backend must share one lock")
	close(link.release)
	require.NoError(t, <-called)
	rebuilt := <-built
	require.NoError(t, rebuilt.err)
	require.True(t, waiting)
	assert.Same(t, a.wire, rebuilt.b.wire)

	require.NoError(t, rebuilt.b.Close())
	assert.Zero(t, wireRefs(shared), "the last Close must let go of the device's lock")
}

func TestRequestTimeoutExcludesQueueing(t *testing.T) {
	const (
		callers        = 16
		requestTimeout = 250 * time.Millisecond
	)
	clock := useTestClock(t)

	link := newGatedLink(secureElementLink().
		answer(tfw.CmdSysInfo, sysInfoPayload(90*time.Second, 512, tfw.ResetPowerOn)))

	config := testConfig()
	config.RequestTimeout = requestTimeout

	b, err := NewBackend(context.Background(), config, tfw.New(link))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b.Close()) })

	health := func(errs chan<- error) {
		_, err := b.Health(context.Background())
		errs <- err
	}
	holder := make(chan error, 1)
	link.armed.Store(true)
	go health(holder)
	select {
	case <-link.held:
	case err := <-holder:
		t.Fatalf("the first caller never reached the wire: %v", err)
	}
	errs := make(chan error, callers-1)
	queued := make(chan struct{}, callers-1)
	for i := 1; i < callers; i++ {
		go func() {
			queued <- struct{}{}
			health(errs)
		}()
	}
	for i := 1; i < callers; i++ {
		<-queued
	}
	// The queue's age is the quantity under test: twice RequestTimeout on the
	// test clock, so a deadline started before Lock has expired for every
	// queued caller.
	clock.advance(2 * requestTimeout)
	close(link.release)

	// The holder's own exchange did overrun, and RequestTimeout bounds that.
	require.ErrorIs(t, <-holder, context.DeadlineExceeded)
	for i := 1; i < callers; i++ {
		require.NoError(t, <-errs, "queueing behind other callers must not count against RequestTimeout")
	}
}

// testClock stands in for the wall clock behind withTimeout: a deadline it
// hands out expires only when advance moves the clock past it.
type testClock struct {
	mu      sync.Mutex
	now     time.Time
	pending []*testDeadline
}

// useTestClock installs a testClock as withTimeout for the calling test.
func useTestClock(t *testing.T) *testClock {
	t.Helper()
	c := &testClock{now: time.Unix(1<<30, 0)}
	withTimeout = c.withTimeout
	t.Cleanup(func() { withTimeout = context.WithTimeout })
	return c
}

func (c *testClock) withTimeout(parent context.Context, d time.Duration) (context.Context, context.CancelFunc) {
	c.mu.Lock()
	defer c.mu.Unlock()
	td := &testDeadline{Context: parent, at: c.now.Add(d), done: make(chan struct{})}
	c.pending = append(c.pending, td)
	return td, func() { td.end(context.Canceled) }
}

// advance moves the clock on by d and expires every deadline it passed.
func (c *testClock) advance(d time.Duration) {
	c.mu.Lock()
	defer c.mu.Unlock()
	c.now = c.now.Add(d)
	live := c.pending[:0]
	for _, td := range c.pending {
		if td.at.After(c.now) {
			live = append(live, td)
			continue
		}
		td.end(context.DeadlineExceeded)
	}
	c.pending = live
}

// testDeadline is the context a testClock hands out: its parent's values,
// its own deadline, and an Err set only by the clock or its cancel.
type testDeadline struct {
	context.Context
	at   time.Time
	done chan struct{}
	mu   sync.Mutex
	err  error
}

func (td *testDeadline) Deadline() (time.Time, bool) { return td.at, true }
func (td *testDeadline) Done() <-chan struct{}       { return td.done }

func (td *testDeadline) Err() error {
	td.mu.Lock()
	defer td.mu.Unlock()
	return td.err
}

func (td *testDeadline) end(err error) {
	td.mu.Lock()
	defer td.mu.Unlock()
	if td.err == nil {
		td.err = err
		close(td.done)
	}
}

// testMismatch reports a call that returned the wrong device's answer.
type testMismatch struct{ what string }

func (e *testMismatch) Error() string {
	return "avr test: the reply carried another command's " + e.what
}

// TestRequestTimeoutBoundsTheDeviceRead is Config.RequestTimeout meaning what
// it says.
//
// Device.Do computes its read deadline from the device's own timeout and only
// notices a context BETWEEN reads, so a read that blocks runs to that deadline
// however short the context is. The link here blocks exactly like a serial
// port does: until the deadline the SDK set on it. With the configured timeout
// never reaching the device the read waits out the SDK's ten-second default,
// which is what this measures.
func TestRequestTimeoutBoundsTheDeviceRead(t *testing.T) {
	link := newStallingLink(capsPayload(
		tfw.CryptoSecureElement,
		tfw.FeatureGPIO|tfw.FeatureAttest,
		tfw.AlgECDSAP256SHA256,
	))

	// Built the way a caller who knows nothing of this backend's configuration
	// builds it: with the SDK's default deadline.
	config := testConfig()
	config.RequestTimeout = 100 * time.Millisecond

	b, err := NewBackend(context.Background(), config, tfw.New(link))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b.Close()) })

	link.stall()

	start := time.Now()
	_, err = b.Health(context.Background())
	elapsed := time.Since(start)

	require.Error(t, err, "a device that never answered was reported healthy")
	assert.Less(t, elapsed, 2*time.Second,
		"the read ran to the SDK's own deadline: Config.RequestTimeout never reached the device")
}

// stallingLink answers one command and then goes quiet, blocking each read
// until the deadline the SDK sets on it -- which is what a serial port does,
// and what makes the device's own timeout, rather than the caller's context,
// the thing that ends the wait.
type stallingLink struct {
	mu       sync.Mutex
	rx       bytes.Buffer
	caps     []byte
	quiet    bool
	deadline time.Time
}

func newStallingLink(caps []byte) *stallingLink {
	return &stallingLink{caps: caps}
}

// stall stops the link answering anything further.
func (l *stallingLink) stall() {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.quiet = true
}

func (l *stallingLink) Write(p []byte) (int, error) {
	l.mu.Lock()
	defer l.mu.Unlock()
	if l.quiet {
		return len(p), nil
	}
	frame, _, err := tfw.Decode(p)
	if err != nil {
		return 0, err
	}
	response, err := tfw.EncodeResponse(frame.Seq, frame.Cmd(), 0, l.caps)
	if err != nil {
		return 0, err
	}
	l.rx.Write(response)
	return len(p), nil
}

func (l *stallingLink) SetReadDeadline(deadline time.Time) error {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.deadline = deadline
	return nil
}

func (l *stallingLink) Read(p []byte) (int, error) {
	l.mu.Lock()
	buffered := l.rx.Len() > 0
	deadline := l.deadline
	l.mu.Unlock()

	if buffered {
		l.mu.Lock()
		defer l.mu.Unlock()
		return l.rx.Read(p)
	}
	if deadline.IsZero() {
		return 0, io.EOF
	}
	<-time.After(time.Until(deadline))
	return 0, errReadDeadline
}

// readDeadlineError is what a port reports when the read deadline passes. It
// is deliberately not io.EOF: the link is still there, it just said nothing,
// and the SDK treats the two differently.
type readDeadlineError struct{}

func (e *readDeadlineError) Error() string { return "avr test: read deadline exceeded" }

func (e *readDeadlineError) Timeout() bool { return true }

var errReadDeadline = &readDeadlineError{}
