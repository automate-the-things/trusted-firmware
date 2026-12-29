//go:build codec_json

// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package e2e

import (
	"bytes"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/x509"
	"encoding/hex"
	"encoding/pem"
	"errors"
	"fmt"
	"net"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/serialport"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/tfwsim"
	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"

	deviceattest01 "github.com/jeremyhahn/go-xkms/pkg/acme/challenges/device-attest-01"
	"github.com/jeremyhahn/go-xkms/pkg/acme/client"
	"github.com/jeremyhahn/go-xkms/pkg/attestation/dice"
)

// The hardware enrollment run: one device-attest-01 enrollment, through the
// harness in device_attest_dice_e2e_test.go, of a device and against an ACME
// server that are both parameters. soft_enroll_test.go proves the same flow on
// the software root. `make hw-enroll` sets these; run by hand with none of them
// set, it is the simulator's. CI does not run it: `make xkms-test` leaves out
// this package, and `make xkms-e2e-soft` names the tests it runs.
// Procedure: docs/development/hardware-enrollment.md.
const (
	// envDevice is the board: a serial port path, or the "host:port" this
	// host listens on for a board over Ethernet. Unset, the simulator.
	envDevice = "TFW_HW_DEVICE"
	// envBootWait is how long to wait for the board's BOOT event after the
	// port opens (Go duration). Unset, tfw.DefaultBootWait.
	envBootWait = "TFW_HW_BOOT_WAIT"
	// envConnectWait is how long to wait for a board over Ethernet to
	// connect (Go duration). Unset, defaultConnectWait.
	envConnectWait = "TFW_HW_CONNECT_WAIT"
	// envDeviceID is the board's DeviceID public key (hex X||Y): the one
	// tfwprov --commit printed, or a TF-M board's from its provisioning
	// record. The in-process server's registry holds it; a control plane
	// holds its own and does not read this.
	envDeviceID = "TFW_HW_DEVICEID"
	// envACMEDirectory is an external ACME directory URL: the
	// go-trusted-platform test control plane. Unset, the in-process server.
	envACMEDirectory = "TFW_HW_ACME_DIRECTORY"
	// envACMERoots is a PEM file of the roots the directory's TLS chains to.
	// Unset, the system pool.
	envACMERoots = "TFW_HW_ACME_ROOTS"
	// envRecordDir is where the run record is written. Unset, a temporary
	// directory the test reads it back from.
	envRecordDir = "TFW_HW_RECORD_DIR"
	// envSoftRoot, set to 1, admits a soft root: the relying party permits
	// notSecure, and with no DeviceID given the registry takes the device's
	// own (deviceIDFromAttestation). Unset, a soft root is refused.
	envSoftRoot = "TFW_HW_SOFT_ROOT"
	// envAppReference is the board's application reference as its
	// provisioning record holds it: the hex of the 32-byte measurements claim
	// (273) of the approved image, recorded at provisioning
	// (docs/development/hardware-enrollment.md). The in-process registry
	// holds it, and the board's evidence must match it; it is never read from
	// the board being enrolled. A control plane holds its own.
	envAppReference = "TFW_HW_APP_REFERENCE"
	// envTFM, set to 1, enrols a board that runs the firmware under TF-M: its
	// certificate is for a per-boot alias key, so it is anchored on a
	// DeviceID certificate for envDeviceID's key (enrollTarget.endorsed).
	// envDeviceID is then required, whatever envSoftRoot says.
	envTFM = "TFW_HW_TFM"
	// envDeviceIDCert is a PEM file of a TF-M board's DeviceID certificate
	// and the root it chains to, as the control plane's record holds them.
	// Unset, the run issues its own, which only the in-process server can
	// hold.
	envDeviceIDCert = "TFW_HW_DEVICEID_CERT"
)

// defaultConnectWait covers a board's boot, its link coming up and its first
// dial, which follows a backoff when the host was not yet listening.
const defaultConnectWait = time.Minute

// enrollTarget is a device to enroll and what a registry knows about it.
type enrollTarget struct {
	name      string
	transport string
	open      func(t *testing.T) *tfw.Device
	// deviceID is the DeviceID key the in-process registry holds: the
	// provisioned one, or for a soft root with none the device's own.
	deviceID func(t *testing.T, element *diceElement) *ecdsa.PublicKey
	// pinned is the provisioned DeviceID key the adapter anchors the alias
	// chain on from its first attestation; nil for a soft root whose key is
	// read on first use.
	pinned func(t *testing.T) *ecdsa.PublicKey
	// endorsed is set when the alias certificate is for another key than
	// the DeviceID key that signs it: a TF-M board's per-boot alias key. The
	// raw-key path demands one key for both, so the registry and the adapter
	// anchor on a DeviceID certificate for the pinned key instead
	// (endorsedElement).
	endorsed bool
	// deviceIDCert is the operator's file of that certificate and its root
	// (envDeviceIDCert); empty, the run issues them.
	deviceIDCert string
	// appReference is the approved image's application reference the
	// registry records, from a separate factory boot or the operator's
	// record: never from the enrolment connection.
	appReference func(t *testing.T) []byte
	// permitted is the relying party's policy: none by default, notSecure
	// when the run is asked to admit a soft root.
	permitted dice.OperationalFlags
	// expectSoftRoot is set when the registry takes the device's own DeviceID
	// (deviceIDFromAttestation): nothing provisioned anchors the key, so the
	// run passes only on a software root (softRootVerdict). A soft-root run
	// with a provisioned DeviceID admits either root: a CRYPTO=auto board
	// whose element answers enrols on its hardware root.
	expectSoftRoot bool
}

// rootVerdict is softRootVerdict for a target that expects a software root,
// and nil for any other: a pinned DeviceID anchors either root.
func (tg enrollTarget) rootVerdict(verified *deviceattest01.VerifiedAttestation) error {
	if !tg.expectSoftRoot {
		return nil
	}
	return softRootVerdict(verified)
}

// enrollTargets is the operator's board when one is named, else the
// simulator over each transport.
//
// The transport is read from the form of the name: a "host:port" is TCP, and
// is the address this host listens on for the board to dial; anything else is
// a serial port path.
func enrollTargets(t *testing.T) []enrollTarget {
	t.Helper()
	soft, tfm := asked(t, envSoftRoot), asked(t, envTFM)
	var permitted dice.OperationalFlags
	operatorID := operatorDeviceID
	operatorPin := func(t *testing.T) *ecdsa.PublicKey { return operatorDeviceID(t, nil) }
	operatorSoft := false
	if soft {
		permitted = notSecurePermitted
		if os.Getenv(envDeviceID) == "" {
			operatorID = deviceIDFromAttestation
			operatorPin = nil
			operatorSoft = true
		}
	}
	if os.Getenv(envACMEDirectory) != "" && os.Getenv(envDeviceID) == "" {
		// The external server anchors the evidence on its own record, so
		// the local pin is optional: version-1 evidence enrols without it.
		// Version-2 evidence still needs one here, as the adapter anchors
		// the raw-key alias leaf on it (docs/development/hardware-enrollment.md).
		operatorPin = nil
	}
	spec := os.Getenv(envDevice)
	if spec == "" && tfm {
		t.Fatalf("%s=1 enrols a board: name it with %s", envTFM, envDevice)
	}
	if spec == "" && soft {
		softReference := func(t *testing.T) []byte {
			return factoryApplicationReference(t, startSoftSerial, notSecurePermitted, nil)
		}
		return []enrollTarget{{
			name:           "tfwsim-auto-serial",
			transport:      "serial",
			open:           startSoftSerial,
			deviceID:       deviceIDFromAttestation,
			appReference:   softReference,
			permitted:      permitted,
			expectSoftRoot: true,
		}, {
			name:           "tfwsim-auto-tcp",
			transport:      "tcp",
			open:           startSoftEthernet,
			deviceID:       deviceIDFromAttestation,
			appReference:   softReference,
			permitted:      permitted,
			expectSoftRoot: true,
		}}
	}
	if spec == "" {
		simID := func(*testing.T, *diceElement) *ecdsa.PublicKey { return tfwsim.TestDeviceIDPublicKey() }
		simPin := func(*testing.T) *ecdsa.PublicKey { return tfwsim.TestDeviceIDPublicKey() }
		openSerial := func(t *testing.T) *tfw.Device { return tfwsim.StartElement(t) }
		simReference := func(t *testing.T) []byte {
			return factoryApplicationReference(t, openSerial, dice.OperationalFlags{}, tfwsim.TestDeviceIDPublicKey())
		}
		return []enrollTarget{{
			name:         "tfwsim-serial",
			transport:    "serial",
			open:         openSerial,
			deviceID:     simID,
			pinned:       simPin,
			appReference: simReference,
		}, {
			name:      "tfwsim-tcp",
			transport: "tcp",
			open: func(t *testing.T) *tfw.Device {
				_, eth := tfwsim.StartElementEthernet(t)
				return eth.Device
			},
			deviceID:     simID,
			pinned:       simPin,
			appReference: simReference,
		}}
	}
	transport, open := "serial", openSerialBoard
	if _, _, err := net.SplitHostPort(spec); err == nil {
		transport, open = "tcp", acceptTCPBoard
	}
	openBoard := func(t *testing.T) *tfw.Device { return open(t, spec) }
	if tfm {
		target := tfmWireTarget("operator", transport, nil)
		target.open = openBoard
		target.deviceIDCert = os.Getenv(envDeviceIDCert)
		return []enrollTarget{target}
	}
	return []enrollTarget{{
		name:           "operator-" + transport,
		transport:      transport,
		open:           openBoard,
		deviceID:       operatorID,
		pinned:         operatorPin,
		appReference:   operatorApplicationReference,
		permitted:      permitted,
		expectSoftRoot: operatorSoft,
	}}
}

// pin is the target's provisioned DeviceID key, nil when it has none.
func (tg enrollTarget) pin(t *testing.T) *ecdsa.PublicKey {
	t.Helper()
	if tg.pinned == nil {
		return nil
	}
	return tg.pinned(t)
}

// element is the target's device, opened, with the adapter anchored on what
// provisioning knows of it.
func (tg enrollTarget) element(t *testing.T) *diceElement {
	t.Helper()
	if tg.endorsed {
		element, err := tg.endorsedElement(t)
		require.NoError(t, err)
		return element
	}
	return newDiceElementOver(t, tg.open(t), tg.transport == "tcp", tg.permitted, tg.pin(t))
}

// registration is the registry's record of the element's device, the roots it
// anchors in, and the words the run record says it with.
func (tg enrollTarget) registration(t *testing.T, element *diceElement, reference []byte) (deviceRegistry, []*x509.Certificate, string) {
	t.Helper()
	if e := element.endorsed; e != nil {
		return e.record(element.identity, reference), []*x509.Certificate{e.root}, e.how()
	}
	how := "provisioned DeviceID"
	if tg.permitted.NotSecure {
		how = "soft root: notSecure permitted, DeviceID read from the device"
		if os.Getenv(envDeviceID) != "" {
			how = "soft root: notSecure permitted, provisioned DeviceID"
		}
	}
	return provisioningRecord(t, element.identity, tg.deviceID(t, element), reference), nil, how
}

// reference is the approved image's application reference the registry
// records, supplied apart from the enrolment connection. A target that names
// none is a configuration error, reported as one rather than a nil call.
func (tg enrollTarget) reference(t *testing.T) ([]byte, error) {
	t.Helper()
	if tg.appReference == nil {
		return nil, fmt.Errorf("configuration: enrolment target %q has no application reference for the approved image: "+
			"set %s to the hex of its 32-byte measurement, or name a control plane with %s",
			tg.name, envAppReference, envACMEDirectory)
	}
	return tg.appReference(t), nil
}

// operatorApplicationReference is the board's application reference from its
// provisioning record (envAppReference).
func operatorApplicationReference(t *testing.T) []byte {
	t.Helper()
	s := os.Getenv(envAppReference)
	if s == "" {
		t.Fatalf("the in-process ACME server needs the board's application reference: set %s to the "+
			"hex of the approved image's 32-byte measurement its provisioning record holds "+
			"(docs/development/hardware-enrollment.md), or name a control plane with %s",
			envAppReference, envACMEDirectory)
	}
	ref, err := hex.DecodeString(strings.TrimSpace(s))
	require.NoError(t, err, "%s", envAppReference)
	require.Len(t, ref, tfw.ApplicationEvidenceLen, "%s is the 32-byte application reference", envAppReference)
	return ref
}

// The registry's application reference is the approved image's, recorded at
// provisioning; a candidate whose measurement is any other value is refused
// and issued nothing, however steady its measurement stays through the run.
func TestEnrollmentRefusesAMeasurementOtherThanTheApprovedReference(t *testing.T) {
	deviceID := tfwsim.TestDeviceIDPublicKey()
	open := func(t *testing.T) *tfw.Device { return tfwsim.StartElement(t) }
	approved := factoryApplicationReference(t, open, dice.OperationalFlags{}, deviceID)
	other := append([]byte(nil), approved...)
	other[0] ^= 0xff

	element := newDiceElementOn(t, open(t), dice.OperationalFlags{}, deviceID)
	local := newDiceEnrollment(t, provisioningRecord(t, element.identity, deviceID, other), dice.OperationalFlags{})
	_, err := deviceAttest(local.client, element)
	require.Error(t, err, "a device whose image is not the approved one enrolled")
	require.ErrorIs(t, local.verifier.Refusal(), dice.ErrApplicationEvidenceMismatch)
	select {
	case <-local.server.issued:
		t.Fatal("the server issued a certificate to a device running another image")
	default:
	}
}

// The onboarding procedure (docs/development/hardware-enrollment.md): the
// approved image's measurement, as tfwctl attest-cert -json prints it at the
// factory, is the record's reference (TFW_HW_APP_REFERENCE), and a device
// registered from that record alone, DeviceID key and reference, enrolls.
func TestEnrollmentFromARecordCarryingTheApprovedReference(t *testing.T) {
	deviceID := tfwsim.TestDeviceIDPublicKey()
	open := func(t *testing.T) *tfw.Device { return tfwsim.StartElement(t) }
	t.Setenv(envAppReference, hex.EncodeToString(factoryApplicationReference(t, open, dice.OperationalFlags{}, deviceID)))

	element := newDiceElementOn(t, open(t), dice.OperationalFlags{}, deviceID)
	local := newDiceEnrollment(t, provisioningRecord(t, element.identity, deviceID, operatorApplicationReference(t)), dice.OperationalFlags{})
	cert, err := deviceAttest(local.client, element)
	require.NoError(t, err)
	require.NoError(t, local.verifier.Refusal())
	select {
	case issued := <-local.server.issued:
		assert.Equal(t, issued.Raw, cert.Raw)
	default:
		t.Fatal("the server issued no certificate")
	}
}

// asked reads a switch (envSoftRoot, envTFM): 1 is on, unset is off, and
// anything else is a mistyped run, not a default.
func asked(t *testing.T, name string) bool {
	t.Helper()
	switch v := os.Getenv(name); v {
	case "":
		return false
	case "1":
		return true
	default:
		t.Fatalf("%s is 1 or unset, not %q", name, v)
		return false
	}
}

func openSerialBoard(t *testing.T, path string) *tfw.Device {
	t.Helper()
	bootWait := tfw.DefaultBootWait
	if s := os.Getenv(envBootWait); s != "" {
		d, err := time.ParseDuration(s)
		require.NoError(t, err, "%s", envBootWait)
		bootWait = d
	}
	port, err := serialport.Open(path, serialport.DefaultBaud)
	require.NoError(t, err, "opening %s", path)
	t.Cleanup(func() { _ = port.Close() })
	return tfw.New(port, tfw.WithBootWait(bootWait))
}

// acceptTCPBoard listens on addr and takes the first device that connects.
// The device dials the host (sdk/go/tcp.go), so addr is this host's address
// and the board's network block names it as the endpoint.
func acceptTCPBoard(t *testing.T, addr string) *tfw.Device {
	t.Helper()
	connectWait := defaultConnectWait
	if s := os.Getenv(envConnectWait); s != "" {
		d, err := time.ParseDuration(s)
		require.NoError(t, err, "%s", envConnectWait)
		connectWait = d
	}
	raw, err := net.Listen("tcp", addr)
	require.NoError(t, err, "listening on %s", addr)
	t.Log(listeningLine(raw.Addr()))
	ln := tfw.NewListener(raw)
	t.Cleanup(func() { _ = ln.Close() })
	require.NoError(t, raw.(*net.TCPListener).SetDeadline(time.Now().Add(connectWait)))
	eth, err := ln.Accept()
	require.NoError(t, err, "no device connected to %s within %s: check the board's network block names "+
		"this address as its endpoint, and raise %s if it boots slowly", raw.Addr(), connectWait, envConnectWait)
	t.Cleanup(func() { _ = eth.Close() })
	return eth.Device
}

// listeningPrefix starts the line a TCP run logs once it listens, the bound
// port after it. A run that names port 0 learns the port from its own output
// (make integration-test-boot-enrol reads it from the child's log): the run
// writes no file.
const listeningPrefix = "hw-enroll listening on port "

// listeningLine is that line for the listener's address.
func listeningLine(addr net.Addr) string {
	if tcp, ok := addr.(*net.TCPAddr); ok {
		return fmt.Sprintf("%s%d", listeningPrefix, tcp.Port)
	}
	return fmt.Sprintf("hw-enroll listening on %s", addr)
}

// operatorDeviceID is the board's DeviceID key from its provisioning record
// (envDeviceID).
func operatorDeviceID(t *testing.T, _ *diceElement) *ecdsa.PublicKey {
	t.Helper()
	s := os.Getenv(envDeviceID)
	if s == "" {
		t.Fatalf("the run needs the board's provisioned DeviceID key: set %s to its hex X||Y, as "+
			"tfwprov --commit printed it or as a TF-M board's provisioning record holds it. make "+
			"hw-enroll also takes %s=1 for a soft root with none, or a control plane named with %s",
			envDeviceID, envSoftRoot, envACMEDirectory)
	}
	return parseDeviceID(t, s)
}

// deviceIDFromAttestation is the DeviceID of a soft root no tfwprov run
// provisioned: the key the device's own alias certificate verifies under, read
// on the run's connection before it enrolls. It is trust on first use, the
// factory reading softFactoryDeviceID takes, so only a run that admits a soft
// root uses it.
func deviceIDFromAttestation(t *testing.T, element *diceElement) *ecdsa.PublicKey {
	t.Helper()
	att, err := element.attest(deviceattest01.DICENonce("factory"))
	require.NoError(t, err)
	pub, err := deviceIDOf(att.Certificate, att.Chain)
	require.NoError(t, err)
	return pub
}

// deviceIDOf is the DeviceID key the alias certificate leaf verifies under.
// The soft root's is self-signed by its DeviceID key; on the TrustZone tier
// the subject is the per-boot alias key and the DeviceID key is the issuer's,
// the chain's next certificate (plan 608 Q2). chain[0] is leaf's DER.
func deviceIDOf(leaf *x509.Certificate, chain [][]byte) (*ecdsa.PublicKey, error) {
	issuers := []*x509.Certificate{leaf}
	for i := 1; i < len(chain); i++ {
		c, err := x509.ParseCertificate(chain[i])
		if err != nil {
			return nil, fmt.Errorf("chain certificate %d: %w", i, err)
		}
		issuers = append(issuers, c)
	}
	for _, issuer := range issuers {
		pub, ok := issuer.PublicKey.(*ecdsa.PublicKey)
		if ok && issuer.CheckSignature(x509.ECDSAWithSHA256, leaf.RawTBSCertificate, leaf.Signature) == nil {
			return pub, nil
		}
	}
	return nil, errors.New("the alias certificate verifies under no DeviceID key of its chain")
}

// parseDeviceID reads the 64-byte X||Y point tfwprov prints.
func parseDeviceID(t *testing.T, s string) *ecdsa.PublicKey {
	t.Helper()
	point, err := hex.DecodeString(strings.TrimSpace(s))
	require.NoError(t, err, "%s", envDeviceID)
	require.Len(t, point, 64, "%s is the 64-byte X||Y point", envDeviceID)
	key, err := ecdsa.ParseUncompressedPublicKey(elliptic.P256(), append([]byte{0x04}, point...))
	require.NoError(t, err, "%s is not a P-256 point", envDeviceID)
	return key
}

// enrollment is the ACME side of a run: the client, and what is known about
// the server that answered it.
type enrollment struct {
	client *client.Client
	// verdict is what the evidence was judged, by whom.
	verdict func(t *testing.T) string
	// issuer is the issuing CA when this host knows it; nil when a control
	// plane issued.
	issuer *x509.Certificate
	// confirm checks the server's side of an issuance, where it can be seen.
	confirm func(t *testing.T, cert *x509.Certificate)
}

// softRootVerdict is nil when go-xkms judged this run's verified alias
// certificate software-rooted and the certificate's signed DiceTcbInfo flags
// include notSecure (a soft root is told apart from a
// hardware one). Permitting notSecure and learning the DeviceID from the
// device let issuance succeed for a software-signed certificate that claims
// a hardware root; this refuses that run.
func softRootVerdict(verified *deviceattest01.VerifiedAttestation) error {
	if verified == nil || verified.Leaf == nil {
		return fmt.Errorf("go-xkms accepted no attestation")
	}
	// go-xkms reports RootType only on the endorsed DeviceID path; on the
	// raw-key record this run makes it is unreported (RequireRootType), so
	// the verified leaf goes through go-xkms's own classifier as well.
	if verified.RootType != dice.RootTypeUnreported && verified.RootType != dice.RootTypeSoftware {
		return fmt.Errorf("go-xkms reported the alias certificate's root as %v, not %v",
			verified.RootType, dice.RootTypeSoftware)
	}
	root, err := dice.RootTypeFromPaths([][]*x509.Certificate{{verified.Leaf}})
	if err != nil {
		return fmt.Errorf("classifying the alias certificate's root: %w", err)
	}
	if root != dice.RootTypeSoftware {
		return fmt.Errorf("go-xkms classifies the alias certificate's root as %v, not %v", root, dice.RootTypeSoftware)
	}
	for _, ext := range verified.Leaf.Extensions {
		if !ext.Id.Equal(dice.OIDTcbInfo) {
			continue
		}
		info, err := dice.ParseTcbInfo(ext.Value)
		if err != nil {
			return fmt.Errorf("the alias certificate's DiceTcbInfo: %w", err)
		}
		if info.Flags == nil || !info.Flags.NotSecure {
			return fmt.Errorf("the alias certificate's signed flags do not include notSecure")
		}
		return nil
	}
	return fmt.Errorf("the alias certificate carries no DiceTcbInfo")
}

func newRunEnrollment(t *testing.T, target enrollTarget, element *diceElement) *enrollment {
	t.Helper()
	if directory := os.Getenv(envACMEDirectory); directory != "" {
		var roots []string
		if path := os.Getenv(envACMERoots); path != "" {
			pemBytes, err := os.ReadFile(path)
			require.NoError(t, err, "%s", envACMERoots)
			roots = []string{string(pemBytes)}
		}
		return &enrollment{
			client: newDeviceAttestClient(t, directory, roots),
			verdict: func(*testing.T) string {
				return "accepted by the external ACME server (it issued); its verifier's, not this host's"
			},
			confirm: func(*testing.T, *x509.Certificate) {},
		}
	}

	reference, err := target.reference(t)
	require.NoError(t, err)
	record, roots, how := target.registration(t, element, reference)
	local := newDiceEnrollment(t, record, target.permitted, roots...)
	return &enrollment{
		client: local.client,
		verdict: func(t *testing.T) string {
			require.NoError(t, local.verifier.Refusal())
			require.NoError(t, target.rootVerdict(local.verifier.Verified()))
			return "accepted by go-xkms deviceattest01.TrustAnchorVerifier (DICE, device-signed leaf, " + how + ")"
		},
		issuer: local.issuer,
		confirm: func(t *testing.T, cert *x509.Certificate) {
			select {
			case issued := <-local.server.issued:
				assert.Equal(t, issued.Raw, cert.Raw)
			default:
				t.Fatal("the server issued no certificate")
			}
		},
	}
}

// runRecord is what a run leaves behind (docs/development/hardware-enrollment.md).
// It names no address, port or URL: a record is committed, and the bench's
// are private-fleet values (docs/development/releasability.md).
type runRecord struct {
	Board       string
	Transport   string
	Firmware    string
	CryptoTier  string
	AttestLevel string
	Identity    string
	ACME        string
	Verdict     string
	Time        time.Time
	Chain       []*x509.Certificate
	// ClaimsV2 is whether the device's alias evidence carried the version-2
	// claims set (dice.IsClaimsSetV2); not rendered in the record.
	ClaimsV2 bool
}

// enrollOnce enrolls the target through the same flow as
// TestSoftRootEnrollsThroughDeviceAttest01 and checks what it was issued.
func enrollOnce(t *testing.T, target enrollTarget) *runRecord {
	t.Helper()
	element := target.element(t)
	acme := newRunEnrollment(t, target, element)

	cert, err := deviceAttest(acme.client, element)
	require.NoError(t, err)
	verdict := acme.verdict(t)
	acme.confirm(t, cert)

	att, err := element.attest(deviceattest01.DICENonce("run-record"))
	require.NoError(t, err)
	attested, ok := att.Certificate.PublicKey.(*ecdsa.PublicKey)
	require.True(t, ok, "the device attested a %T", att.Certificate.PublicKey)
	assert.True(t, cert.PublicKey.(*ecdsa.PublicKey).Equal(attested),
		"the certificate must be for the key the device attested")
	assert.Equal(t, element.identity, permanentIdentifier(t, cert),
		"the certificate must be bound to the device's ueid")

	caps := element.backend.Caps()
	where := "in-process go-xkms test server"
	if os.Getenv(envACMEDirectory) != "" {
		where = "external (operator-supplied directory)"
	}
	chain := []*x509.Certificate{cert}
	if acme.issuer != nil {
		chain = append(chain, acme.issuer)
	}
	return &runRecord{
		Board:       caps.BoardID.String(),
		Transport:   target.transport,
		Firmware:    fmt.Sprintf("%d.%d.%d", caps.FirmwareMajor, caps.FirmwareMinor, caps.FirmwarePatch),
		CryptoTier:  att.CryptoTier.String(),
		AttestLevel: att.AttestLevel.String(),
		Identity:    element.identity,
		ACME:        where,
		Verdict:     verdict,
		Time:        time.Now().UTC(),
		Chain:       chain,
		ClaimsV2:    att.Claims != nil && dice.IsClaimsSetV2(att.Claims),
	}
}

// Markdown renders the record as the file the operator commits.
func (r *runRecord) Markdown() []byte {
	var b strings.Builder
	fmt.Fprintf(&b, "# Enrollment run: %s over %s\n\n", r.Board, r.Transport)
	b.WriteString("Written by `make hw-enroll` (docs/development/hardware-enrollment.md).\n\n")
	b.WriteString("| Field | Value |\n|---|---|\n")
	for _, row := range [][2]string{
		{"Board", r.Board},
		{"Transport", r.Transport},
		{"Firmware", r.Firmware},
		{"Crypto tier", r.CryptoTier},
		{"Attest level", r.AttestLevel},
		{"Device identity (ueid)", r.Identity},
		{"ACME server", r.ACME},
		{"Evidence verdict", r.Verdict},
		{"Time (UTC)", r.Time.Format(time.RFC3339)},
	} {
		fmt.Fprintf(&b, "| %s | %s |\n", row[0], row[1])
	}
	b.WriteString("\n## Issued certificate chain\n\nLeaf first.\n\n```pem\n")
	for _, cert := range r.Chain {
		b.Write(pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: cert.Raw}))
	}
	b.WriteString("```\n")
	return []byte(b.String())
}

// FileName is unique per board, transport and second.
func (r *runRecord) FileName() string {
	return fmt.Sprintf("%s-%s-%s.md", r.Board, r.Transport, r.Time.Format("20060102T150405Z"))
}

// TestHardwareEnrollment is the run `make hw-enroll` makes. With no board
// named it enrolls the simulator, and reads back the record it wrote.
func TestHardwareEnrollment(t *testing.T) {
	runHardwareEnrollment(t)
}

// TestHardwareEnrollmentAdmitsASoftRootWhenAsked is `make hw-enroll
// SOFT_ROOT=1` with no board: the no-element CRYPTO=auto simulator, which has
// a soft root and no tfwprov provisioning, enrolls on its own DeviceID.
func TestHardwareEnrollmentAdmitsASoftRootWhenAsked(t *testing.T) {
	t.Setenv(envDevice, "")
	t.Setenv(envDeviceID, "")
	t.Setenv(envACMEDirectory, "")
	t.Setenv(envRecordDir, "")
	t.Setenv(envSoftRoot, "1")
	t.Setenv(envTFM, "")
	records := runHardwareEnrollment(t)
	require.Len(t, records, 2)
	for _, record := range records {
		assert.Contains(t, record.Verdict, "soft root: notSecure permitted, DeviceID read from the device")
	}
}

// TestSimulatorEnrollment enrolls the two tfwsim targets, serial and TCP,
// through the same harness as TestHardwareEnrollment, with every operator
// variable cleared so no board is reached. It is the CI form of the
// harness: TestHardwareEnrollment stays the bench's (make hw-enroll). make
// xkms-e2e-soft runs this one on the default, version-2 simulators and make
// xkms-test-v1 on the version-1 ones (TFWSIM_ALIAS_TMPL=v1); each target's
// alias evidence carries the claims set of the template the simulator was
// built with, TCP as well as serial.
func TestSimulatorEnrollment(t *testing.T) {
	t.Setenv(envDevice, "")
	t.Setenv(envDeviceID, "")
	t.Setenv(envACMEDirectory, "")
	t.Setenv(envRecordDir, "")
	t.Setenv(envSoftRoot, "")
	t.Setenv(envTFM, "")
	t.Setenv(envAppReference, "")
	wantV2 := os.Getenv("TFWSIM_ALIAS_TMPL") != "v1"
	records := runHardwareEnrollment(t)
	require.Len(t, records, 2, "the tfwsim serial and TCP targets")
	for _, record := range records {
		assert.Equal(t, wantV2, record.ClaimsV2, "%s: version-2 claims set", record.Transport)
	}
}

// runHardwareEnrollment enrolls each target once, writes its record and reads
// it back, and returns the records.
func runHardwareEnrollment(t *testing.T) []*runRecord {
	t.Helper()
	var records []*runRecord
	for _, target := range enrollTargets(t) {
		t.Run(target.name, func(t *testing.T) {
			record := enrollOnce(t, target)
			records = append(records, record)

			dir := os.Getenv(envRecordDir)
			if dir == "" {
				dir = t.TempDir()
			}
			path := filepath.Join(dir, record.FileName())
			require.NoError(t, os.WriteFile(path, record.Markdown(), 0o644))
			t.Logf("run record: %s", path)

			written, err := os.ReadFile(path)
			require.NoError(t, err)
			var chain [][]byte
			for rest := written; ; {
				var block *pem.Block
				block, rest = pem.Decode(rest)
				if block == nil {
					break
				}
				chain = append(chain, block.Bytes)
			}
			require.Len(t, chain, len(record.Chain), "the record carries the whole chain")
			for i, cert := range record.Chain {
				assert.Equal(t, cert.Raw, chain[i])
			}
			assert.Contains(t, string(written), "| Board | "+record.Board+" |")
			assert.Contains(t, string(written), "| Evidence verdict | accepted ")
		})
	}
	return records
}

// TestListeningLineNamesTheBoundPort: a run told to listen on port 0 logs the
// port the kernel bound, and a dial to that port reaches the listener (make
// integration-test-boot-enrol reads it from the run's own output).
func TestListeningLineNamesTheBoundPort(t *testing.T) {
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	require.NoError(t, err)
	t.Cleanup(func() { _ = ln.Close() })
	line := listeningLine(ln.Addr())
	require.True(t, strings.HasPrefix(line, listeningPrefix), "%q", line)
	port := strings.TrimPrefix(line, listeningPrefix)
	require.Equal(t, fmt.Sprint(ln.Addr().(*net.TCPAddr).Port), port)
	conn, err := net.Dial("tcp", net.JoinHostPort("127.0.0.1", port))
	require.NoError(t, err, "nothing listens on the logged port")
	_ = conn.Close()
}

// TestEnrollTargetsTransportFromDevice pins the rule `make hw-enroll` documents:
// the form of DEVICE picks the transport, and an unset DEVICE runs the
// simulator over both.
func TestEnrollTargetsTransportFromDevice(t *testing.T) {
	for _, tc := range []struct {
		device string
		soft   string
		want   []string
	}{
		{"", "", []string{"tfwsim-serial/serial", "tfwsim-tcp/tcp"}},
		{"/dev/ttyACM0", "", []string{"operator-serial/serial"}},
		{"192.0.2.1:7000", "", []string{"operator-tcp/tcp"}},
		{"0.0.0.0:7000", "", []string{"operator-tcp/tcp"}},
		{"[2001:db8::1]:7000", "", []string{"operator-tcp/tcp"}},
		{"", "1", []string{"tfwsim-auto-serial/serial", "tfwsim-auto-tcp/tcp"}},
		{"/dev/ttyACM0", "1", []string{"operator-serial/serial"}},
		{"192.0.2.1:7000", "1", []string{"operator-tcp/tcp"}},
	} {
		t.Run(tc.device+"/soft="+tc.soft, func(t *testing.T) {
			t.Setenv(envDevice, tc.device)
			t.Setenv(envSoftRoot, tc.soft)
			var got []string
			for _, target := range enrollTargets(t) {
				got = append(got, target.name+"/"+target.transport)
				assert.Equal(t, tc.soft == "1", target.permitted.NotSecure,
					"only a run asked to admit a soft root permits notSecure")
			}
			assert.Equal(t, tc.want, got)
		})
	}
}

// An external control plane anchors the evidence on its own record: an
// operator run that names only its directory builds its targets without the
// local DeviceID pin, so version-1 evidence enrols without TFW_HW_DEVICEID.
func TestExternalEnrollmentNeedsNoLocalPin(t *testing.T) {
	for _, device := range []string{"/dev/ttyACM0", "192.0.2.1:7000"} {
		t.Run(device, func(t *testing.T) {
			t.Setenv(envDevice, device)
			t.Setenv(envSoftRoot, "")
			t.Setenv(envDeviceID, "")
			t.Setenv(envACMEDirectory, "https://acme.example/directory")
			targets := enrollTargets(t)
			require.Len(t, targets, 1)
			assert.Nil(t, targets[0].pin(t), "an external run without %s pins nothing locally", envDeviceID)
		})
	}
}

// With a DeviceID named, the external run still pins it locally, which is
// what a version-2 device's raw-key alias leaf needs.
func TestExternalEnrollmentPinsANamedDeviceID(t *testing.T) {
	key := tfwsim.TestDeviceIDPublicKey()
	raw, err := key.Bytes()
	require.NoError(t, err)
	xy := raw[1:] // the uncompressed point without its 0x04 prefix: X || Y
	t.Setenv(envDevice, "/dev/ttyACM0")
	t.Setenv(envSoftRoot, "")
	t.Setenv(envDeviceID, hex.EncodeToString(xy))
	t.Setenv(envACMEDirectory, "https://acme.example/directory")
	targets := enrollTargets(t)
	require.Len(t, targets, 1)
	pin := targets[0].pin(t)
	require.NotNil(t, pin)
	assert.True(t, pin.Equal(key))
}

// A target without an application reference is a configuration error, never
// a nil call: the TF-M bench target takes the operator's reference.
func TestEnrollTargetWithoutAnApplicationReferenceIsAConfigurationError(t *testing.T) {
	_, err := enrollTarget{name: "bare"}.reference(t)
	require.Error(t, err)
	assert.Contains(t, err.Error(), "configuration")
	assert.Contains(t, err.Error(), envAppReference)

	ref := bytes.Repeat([]byte{0x5A}, tfw.ApplicationEvidenceLen)
	t.Setenv(envAppReference, hex.EncodeToString(ref))
	got, err := tfmWireTarget("stm32h573i-dk", "serial", nil).reference(t)
	require.NoError(t, err)
	assert.Equal(t, ref, got)
}
