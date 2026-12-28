//go:build codec_json

// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

// The TF-M wire run (row #608 slices 9 and 9g): with BL2, TF-M with the DICE
// partition, and the firmware in the non-secure world, ATTEST, ATTEST_CERT and
// ATTEST_CSR are answered over the wire and go-xkms accepts the enrolment.
// make hw-test BOARD=stm32h573i-dk PORT=... HW_TFM=1 DEVICEID=...
// APP_REFERENCE=... runs it on a board make tfm-flash wrote, and make
// integration-test-tfm-wire runs its enrol row on QEMU; without TFW_HW_PORT it
// skips, so go test on a host passes over it. endorsed_enroll_test.go enrols
// the same target on the host, with the partition's code and no QEMU. The
// evidence is development evidence (plan Q6): BL2 runs TF-M's test keys (Q8),
// so the relying party admits it as not secure.
package e2e

import (
	"context"
	"crypto/ecdsa"
	"fmt"
	"os"
	"runtime"
	"strings"
	"testing"
	"time"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/stretchr/testify/require"

	"github.com/jeremyhahn/go-xkms/pkg/attestation/dice"
)

const (
	// envHWPort and envHWBoard are make hw-test's (mk/go.mk).
	envHWPort  = "TFW_HW_PORT"
	envHWBoard = "TFW_HW_BOARD"
)

// tfmWireBoards are the boards with TF-M under the firmware (mk/go.mk HW_TFM_BOARDS).
var tfmWireBoards = map[string]bool{"stm32h573i-dk": true, "mps2-an505": true}

// tfmWirePermitted admits development evidence: test-key BL2, no DICE layer 0 in ROM.
var tfmWirePermitted = dice.OperationalFlags{NotSecure: true}

// tfmWirePort reads hw-test's PORT: a serial path, or tcp-listen:<addr> the board dials (listen).
// It fails on tcp:<addr>, which make hw-test HW_TFM=1 refuses first: a skip would pass a run that enrolled nothing.
func tfmWirePort(t testing.TB, port string) (at string, listen bool) {
	t.Helper()
	if addr, ok := strings.CutPrefix(port, "tcp-listen:"); ok {
		return addr, true
	}
	if strings.HasPrefix(port, "tcp:") {
		t.Fatalf("%s=%s: the enrolment run listens for the board (tcp-listen:<addr>) or opens its serial port", envHWPort, port)
	}
	return port, false
}

// tfmWireOpen opens the port tfmWirePort reads and names its transport.
func tfmWireOpen(t *testing.T, port string) (*tfw.Device, string) {
	t.Helper()
	at, listen := tfmWirePort(t, port)
	if listen {
		return acceptTCPBoard(t, at), "tcp"
	}
	return openSerialBoard(t, at), "serial"
}

// fatalRecorder is a testing.TB that records Fatalf and ends its goroutine, as a test's own does. Any other way to end a
// test, a skip among them, is the nil TB's and panics.
type fatalRecorder struct {
	testing.TB
	fatal string
}

func (*fatalRecorder) Helper() {}

func (r *fatalRecorder) Fatalf(format string, args ...any) {
	r.fatal = fmt.Sprintf(format, args...)
	runtime.Goexit()
}

// PORT=tcp:<addr>, the board's own listener, fails the run; the two forms the run opens are read as what they are.
func TestTFMWirePortFailsOnABoardThatListens(t *testing.T) {
	for _, tc := range []struct {
		port, at string
		listen   bool
		fatal    string // in the failure; none when empty
	}{
		{port: "tcp:192.0.2.1:7020", fatal: envHWPort + "=tcp:192.0.2.1:7020: the enrolment run listens for the board"},
		{port: "tcp-listen:192.0.2.1:7020", at: "192.0.2.1:7020", listen: true},
		{port: "board-serial", at: "board-serial"},
	} {
		t.Run(tc.port, func(t *testing.T) {
			var (
				run    fatalRecorder
				at     string
				listen bool
				done   = make(chan struct{})
			)
			go func() {
				defer close(done)
				at, listen = tfmWirePort(&run, tc.port)
			}()
			select {
			case <-done:
			case <-time.After(10 * time.Second):
				t.Fatal("tfmWirePort did not return")
			}

			if tc.fatal == "" {
				require.Empty(t, run.fatal, "the run failed")
			} else {
				require.Contains(t, run.fatal, tc.fatal)
			}
			require.Equal(t, tc.at, at)
			require.Equal(t, tc.listen, listen)
		})
	}
}

// tfmWireTarget is the TF-M board's enrolment target. The board sends its
// alias certificate alone, for a per-boot alias key, signed by the DeviceID
// key; that key is in no answer, so it comes from the operator (envDeviceID)
// and the device is registered by a DeviceID certificate for it (endorsed).
// The application reference is the approved image's, from the operator too
// (envAppReference). Neither is ever read off the connection being enrolled.
func tfmWireTarget(board, transport string, device *tfw.Device) enrollTarget {
	return enrollTarget{
		name:         board + "-tfm",
		transport:    transport,
		open:         func(*testing.T) *tfw.Device { return device },
		deviceID:     operatorDeviceID,
		pinned:       func(t *testing.T) *ecdsa.PublicKey { return operatorDeviceID(t, nil) },
		endorsed:     true,
		appReference: operatorApplicationReference,
		permitted:    tfmWirePermitted,
	}
}

func TestTFMWire(t *testing.T) {
	port, board := os.Getenv(envHWPort), os.Getenv(envHWBoard)
	if port == "" {
		t.Skipf("%s is not set: this runs on a TF-M board under make hw-test HW_TFM=1", envHWPort)
	}
	if !tfmWireBoards[board] {
		t.Skipf("%s=%q has no TF-M under it", envHWBoard, board)
	}
	device, transport := tfmWireOpen(t, port)

	t.Run("wire", func(t *testing.T) {
		ctx, cancel := context.WithTimeout(context.Background(), time.Minute)
		defer cancel()

		// The evidence challenge is ATTEST's 16 bytes; the enrolment binding
		// b is one 32-byte value, the same for ATTEST_CERT and ATTEST_CSR:
		// the client signs a request only for the b of the certificate it
		// last minted.
		challenge := make([]byte, tfw.AttestNonceLen)
		copy(challenge, "tfm-wire-attest")
		evidence, err := device.Attest(ctx, challenge)
		require.NoError(t, err, "ATTEST")
		require.NotEmpty(t, evidence, "ATTEST answered nothing")

		var binding [tfw.AliasNonceLen]byte
		copy(binding[:], "tfm-wire-enrolment-binding")
		cert, err := device.AttestCert(ctx, binding[:])
		require.NoError(t, err, "ATTEST_CERT")
		require.NotEmpty(t, cert, "ATTEST_CERT answered nothing")

		sig, err := device.AttestCSR(ctx, binding)
		require.NoError(t, err, "ATTEST_CSR")
		require.NotEqual(t, [tfw.CSRSigLen]byte{}, sig, "ATTEST_CSR signed nothing")
	})

	t.Run("enrol", func(t *testing.T) {
		record := enrollOnce(t, tfmWireTarget(board, transport, device))
		require.Contains(t, record.Verdict, "accepted", "go-xkms did not accept the enrolment")
		t.Logf("%s over %s: firmware %s, tier %s, level %s, verdict %s",
			record.Board, record.Transport, record.Firmware, record.CryptoTier, record.AttestLevel, record.Verdict)
	})
}
