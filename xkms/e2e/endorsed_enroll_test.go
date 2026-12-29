//go:build codec_json

// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package e2e

import (
	"bytes"
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/binary"
	"encoding/hex"
	"encoding/pem"
	"errors"
	"fmt"
	"math/big"
	"os"
	"os/exec"
	"path/filepath"
	"testing"
	"time"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/tfwsim"
	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"

	deviceattest01 "github.com/jeremyhahn/go-xkms/pkg/acme/challenges/device-attest-01"
	"github.com/jeremyhahn/go-xkms/pkg/attestation/dice"
	"github.com/jeremyhahn/go-xkms/pkg/attestation/truststore"
)

// The enrolment of a device with two keys (row #608 slice 9g): the DeviceID
// key signs the alias certificate, the certificate is for the per-boot alias
// key, and the device sends that one certificate. go-xkms's raw-key record
// wants a certificate that carries the DeviceID key, so such a device is
// registered by a DeviceID certificate, which its provisioning CA issued
// (deviceattest01.ProvisionedDevice.DeviceIDCertificate). The run plays that
// CA for the DeviceID key the operator names, unless the operator hands it the
// certificate the board's record holds (envDeviceIDCert).

// errNotSignedByDeviceID refuses a device whose alias certificate the named
// DeviceID key did not sign.
var errNotSignedByDeviceID = errors.New("the alias certificate is not signed by the provisioned DeviceID key")

// endorsement is the provisioning CA's side of one device.
type endorsement struct {
	root     *x509.Certificate
	deviceID []byte // the DeviceID certificate, DER
	// operators is set when both came from the operator's file, not from
	// this run.
	operators bool
}

// record is the registry's record of the device under this endorsement.
func (e *endorsement) record(ueid string, reference []byte) deviceRegistry {
	return deviceRegistry{ueid: {DeviceIDCertificate: e.deviceID, ApplicationReference: bytes.Clone(reference)}}
}

// how is the endorsement in the run record's words.
func (e *endorsement) how() string {
	if e.operators {
		return "the operator's DeviceID certificate for the provisioned DeviceID"
	}
	return "DeviceID certificate for the provisioned DeviceID"
}

// loadEndorsement reads the operator's file (envDeviceIDCert): the board's
// DeviceID certificate, then the root it chains to. The certificate must be
// for deviceID. No error repeats anything the file holds.
func loadEndorsement(path string, deviceID *ecdsa.PublicKey) (*endorsement, error) {
	content, err := os.ReadFile(path) // #nosec G304 -- the operator's own file, named on the command line
	if err != nil {
		return nil, fmt.Errorf("%s cannot be read: %w", envDeviceIDCert, err)
	}
	// Looked for in the text, so a damaged key block is found too.
	if bytes.Contains(content, []byte("PRIVATE KEY-----")) {
		return nil, fmt.Errorf("%s holds a private key: name a file of certificates alone, and keep the key out of it", envDeviceIDCert)
	}
	var certificates []*x509.Certificate
	for block, rest := pem.Decode(content); block != nil; block, rest = pem.Decode(rest) {
		if block.Type != "CERTIFICATE" {
			continue
		}
		c, err := x509.ParseCertificate(block.Bytes)
		if err != nil {
			return nil, fmt.Errorf("%s: certificate %d does not parse", envDeviceIDCert, len(certificates)+1)
		}
		certificates = append(certificates, c)
	}
	const want = "the board's DeviceID certificate, then the root it chains to"
	switch len(certificates) {
	case 0:
		return nil, fmt.Errorf("%s holds no certificate: it is a PEM file of %s", envDeviceIDCert, want)
	case 1:
		return nil, fmt.Errorf("%s holds no root, only one certificate: it is a PEM file of %s", envDeviceIDCert, want)
	case 2:
	default:
		return nil, fmt.Errorf("%s holds %d certificates: it is a PEM file of two, %s", envDeviceIDCert, len(certificates), want)
	}
	leaf, root := certificates[0], certificates[1]
	if !deviceID.Equal(leaf.PublicKey) {
		return nil, fmt.Errorf("the first certificate of %s is not for the DeviceID key %s names", envDeviceIDCert, envDeviceID)
	}
	if err := leaf.CheckSignatureFrom(root); err != nil {
		return nil, fmt.Errorf("the DeviceID certificate of %s is not signed by the root after it: %w", envDeviceIDCert, err)
	}
	return &endorsement{root: root, deviceID: leaf.Raw, operators: true}, nil
}

// aliasSignedBy parses an alias certificate of the device, and refuses one
// deviceID did not sign.
func aliasSignedBy(aliasDER []byte, deviceID *ecdsa.PublicKey) (*x509.Certificate, error) {
	alias, err := x509.ParseCertificate(aliasDER)
	if err != nil {
		return nil, fmt.Errorf("the alias certificate: %w", err)
	}
	signer := &x509.Certificate{PublicKey: deviceID, PublicKeyAlgorithm: x509.ECDSA}
	if err := signer.CheckSignature(alias.SignatureAlgorithm, alias.RawTBSCertificate, alias.Signature); err != nil {
		return nil, fmt.Errorf("%w (%s): %w", errNotSignedByDeviceID, envDeviceID, err)
	}
	return alias, nil
}

// endorseDevice issues the DeviceID certificate for deviceID. aliasDER is an
// alias certificate of the device, believed only because deviceID signed it.
func endorseDevice(aliasDER []byte, deviceID *ecdsa.PublicKey) (*endorsement, error) {
	alias, err := aliasSignedBy(aliasDER, deviceID)
	if err != nil {
		return nil, err
	}
	return issueEndorsement(alias, deviceID)
}

// issueEndorsement issues a DeviceID certificate for deviceID under a root of
// this run's own. alias gives the name and key identifier the device signs
// under and its ueid.
func issueEndorsement(alias *x509.Certificate, deviceID *ecdsa.PublicKey) (*endorsement, error) {
	identity, err := deviceattest01.DeviceIdentityFromCertificate(deviceattest01.FormatDICE, alias)
	if err != nil {
		return nil, err
	}
	ueid, err := hex.DecodeString(identity)
	if err != nil {
		return nil, err
	}
	ueidExt, err := dice.CreateUeidExtension(ueid)
	if err != nil {
		return nil, err
	}

	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		return nil, err
	}
	template := func(serial int64) *x509.Certificate {
		return &x509.Certificate{
			SerialNumber:          big.NewInt(serial),
			NotBefore:             time.Now().Add(-time.Hour),
			NotAfter:              time.Now().Add(24 * time.Hour),
			KeyUsage:              x509.KeyUsageCertSign,
			BasicConstraintsValid: true,
			IsCA:                  true,
		}
	}
	rootTemplate := template(1)
	rootTemplate.Subject = pkix.Name{CommonName: "Provisioning CA"}
	rootDER, err := x509.CreateCertificate(rand.Reader, rootTemplate, rootTemplate, &key.PublicKey, key)
	if err != nil {
		return nil, err
	}
	root, err := x509.ParseCertificate(rootDER)
	if err != nil {
		return nil, err
	}
	idTemplate := template(2)
	idTemplate.RawSubject = alias.RawIssuer
	idTemplate.SubjectKeyId = alias.AuthorityKeyId
	idTemplate.ExtraExtensions = []pkix.Extension{ueidExt}
	der, err := x509.CreateCertificate(rand.Reader, idTemplate, root, deviceID, key)
	if err != nil {
		return nil, err
	}
	return &endorsement{root: root, deviceID: der}, nil
}

// endorsedElement is the element on a device that signs its alias certificate
// with one key and is attested by another. The target's pin is the key the
// operator names; a device it did not sign for is refused here, before the
// adapter or the registry is told anything about it. The operator's
// certificate file is judged before the device is opened.
func (tg enrollTarget) endorsedElement(t *testing.T) (*diceElement, error) {
	t.Helper()
	deviceID := tg.pin(t)
	require.NotNil(t, deviceID, "an endorsed device is provisioned by its DeviceID key")
	var endorsed *endorsement
	if tg.deviceIDCert != "" {
		var err error
		if endorsed, err = loadEndorsement(tg.deviceIDCert, deviceID); err != nil {
			return nil, err
		}
	} else if os.Getenv(envACMEDirectory) != "" {
		return nil, fmt.Errorf("%s names no file: a control plane (%s) anchors the board on the DeviceID "+
			"certificate and root of its own record, so the run needs the same two "+
			"(docs/development/hardware-enrollment.md)", envDeviceIDCert, envACMEDirectory)
	}

	device := tg.open(t)
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	alias, err := device.AttestCert(ctx, deviceattest01.DICENonce("provisioning"))
	if err != nil {
		return nil, fmt.Errorf("ATTEST_CERT: %w", err)
	}
	if endorsed != nil {
		_, err = aliasSignedBy(alias, deviceID)
	} else {
		endorsed, err = endorseDevice(alias, deviceID)
	}
	if err != nil {
		return nil, err
	}

	rootPath := filepath.Join(t.TempDir(), "provisioning-root.pem")
	require.NoError(t, os.WriteFile(rootPath,
		pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: endorsed.root.Raw}), 0o600))
	attestation := enrolmentAttestation(tg.transport == "tcp", tg.permitted)
	attestation.TrustStore = &truststore.Config{ExternalRootPaths: []string{rootPath}}
	attestation.Intermediates = [][]byte{endorsed.deviceID}
	element := newDiceElementWith(t, device, attestation)
	element.endorsed = endorsed
	return element, nil
}

// tfmEvidence is what the TF-M partition answers for one nonce.
type tfmEvidence struct {
	cert     []byte // the alias certificate, DER
	deviceID []byte // the DeviceID public key, X||Y
	csr      []byte // ATTEST_CSR's r||s
}

// emitTFMEvidence runs the partition's own code on the host for nonce:
// test_dice_client_psa --emit-alias-cert, which make dice-psa-evidence builds.
// Each run is one boot of the same board and image.
func emitTFMEvidence(dir string, nonce []byte) (*tfmEvidence, error) {
	host := os.Getenv(tfwsim.DirEnv)
	if host == "" {
		return nil, fmt.Errorf("%s names no host build: run make xkms-e2e-soft", tfwsim.DirEnv)
	}
	paths := []string{filepath.Join(dir, "alias.der"), filepath.Join(dir, "deviceid.pub"), filepath.Join(dir, "csr.sig")}
	args := append([]string{"--emit-alias-cert", hex.EncodeToString(nonce)}, paths...)
	cmd := exec.Command(filepath.Join(host, "test_dice_client_psa"), args...) // #nosec G204 -- the emitter this repo's make target built, with the test's own arguments; no shell
	if out, err := cmd.CombinedOutput(); err != nil {
		return nil, fmt.Errorf("the evidence emitter: %w: %s", err, out)
	}
	var ev tfmEvidence
	for i, into := range []*[]byte{&ev.cert, &ev.deviceID, &ev.csr} {
		b, err := os.ReadFile(paths[i])
		if err != nil {
			return nil, err
		}
		*into = b
	}
	return &ev, nil
}

// tfmBoard is the wire of a TF-M board: CAPS, ATTEST_CERT and ATTEST_CSR, with
// the partition's own evidence behind them and the SDK's codec in front.
type tfmBoard struct {
	dir   string
	nonce []byte       // of the certificate it holds
	held  *tfmEvidence // nil until the first ATTEST_CERT
	rx    bytes.Buffer
}

func (b *tfmBoard) Read(p []byte) (int, error) { return b.rx.Read(p) }

func (b *tfmBoard) Write(p []byte) (int, error) {
	request, _, err := tfw.Decode(p)
	if err != nil {
		return 0, err
	}
	status, payload, err := b.answer(request.Cmd(), request.Payload)
	if err != nil {
		return 0, err
	}
	response, err := tfw.EncodeResponse(request.Seq, request.Cmd(), status, payload)
	if err != nil {
		return 0, err
	}
	b.rx.Write(response)
	return len(p), nil
}

func (b *tfmBoard) answer(cmd tfw.Cmd, payload []byte) (tfw.Status, []byte, error) {
	switch cmd {
	case tfw.CmdCaps:
		caps := make([]byte, 16) // include/tfw/protocol.h
		caps[0], caps[3] = 2, 5  // protocol 2.0, firmware 0.5.0
		caps[5] = byte(tfw.BoardMPS2AN505)
		caps[8] = tfw.MaxPayload
		caps[9] = byte(tfw.CryptoTrustZone)
		binary.LittleEndian.PutUint32(caps[10:14], tfw.FeatureAttest|tfw.FeatureAliasCert|tfw.FeatureAttestCSR)
		binary.LittleEndian.PutUint16(caps[14:16], uint16(tfw.AlgECDSAP256SHA256))
		return tfw.StatusOK, caps, nil
	case tfw.CmdAttestCert:
		return b.attestCert(payload)
	case tfw.CmdAttestCSR:
		// The partition signs a request only for the nonce of the
		// certificate it last minted.
		if b.held == nil || !bytes.Equal(payload, b.nonce) {
			return tfw.StatusErrBadState, nil, nil
		}
		return tfw.StatusOK, b.held.csr, nil
	default:
		return tfw.StatusErrUnknownCmd, nil, nil
	}
}

// attestCert mints for a nonce and answers page 0, or answers the page asked
// for of the certificate it holds.
func (b *tfmBoard) attestCert(payload []byte) (tfw.Status, []byte, error) {
	const window = 60 // TFW_ALIAS_PAGE
	page := 0
	switch {
	case len(payload) == tfw.AliasNonceLen:
		ev, err := emitTFMEvidence(b.dir, payload)
		if err != nil {
			return 0, nil, err
		}
		b.held, b.nonce = ev, bytes.Clone(payload)
	case len(payload) == 1 && b.held != nil:
		page = int(payload[0])
	default:
		return tfw.StatusErrBadArgc, nil, nil
	}
	cert := b.held.cert
	if page*window >= len(cert) {
		return tfw.StatusErrRange, nil, nil
	}
	reply := binary.LittleEndian.AppendUint16([]byte{byte(page)}, uint16(len(cert)))
	return tfw.StatusOK, append(reply, cert[page*window:min(len(cert), (page+1)*window)]...), nil
}

// tfmProvisioning is the operator's record of the board: its DeviceID key and
// its approved image's reference, from a boot apart from any enrolment.
func tfmProvisioning(t *testing.T) (deviceID string, reference []byte, ev *tfmEvidence) {
	t.Helper()
	ev, err := emitTFMEvidence(t.TempDir(), deviceattest01.DICENonce("factory"))
	require.NoError(t, err)
	alias, err := x509.ParseCertificate(ev.cert)
	require.NoError(t, err)
	claims, err := dice.UccsFromCertificate(alias)
	require.NoError(t, err)
	reference, err = dice.ApplicationEvidence(claims.Other[dice.ClaimMeasurements])
	require.NoError(t, err)
	return hex.EncodeToString(ev.deviceID), reference, ev
}

// tfmBoardTarget is TestTFMWire's own target, on the host's board.
func tfmBoardTarget(t *testing.T, transport string) enrollTarget {
	t.Helper()
	return tfmWireTarget("mps2-an505", transport, tfw.New(&tfmBoard{dir: t.TempDir()}, tfw.WithTimeout(30*time.Second)))
}

// TestTFMWire's enrolment without QEMU: a board that sends its leaf alone,
// signed by a DeviceID key it never sends, enrols under the key and the
// reference the operator names.
func TestTFMBoardEnrollsUnderTheOperatorsDeviceID(t *testing.T) {
	t.Setenv(envACMEDirectory, "")
	deviceID, reference, _ := tfmProvisioning(t)
	t.Setenv(envDeviceID, deviceID)
	t.Setenv(envAppReference, hex.EncodeToString(reference))
	for _, transport := range []string{"serial", "tcp"} {
		t.Run(transport, func(t *testing.T) {
			record := enrollOnce(t, tfmBoardTarget(t, transport))
			assert.Contains(t, record.Verdict, "DeviceID certificate for the provisioned DeviceID")
			assert.False(t, parseDeviceID(t, deviceID).Equal(record.Chain[0].PublicKey),
				"the certificate is for the alias key, not the DeviceID key that vouches for it")
		})
	}
}

// The endorsed record carries the approved image's reference, and holds the
// board to it.
func TestTFMBoardRefusedForAnotherApplicationReference(t *testing.T) {
	deviceID, reference, _ := tfmProvisioning(t)
	t.Setenv(envDeviceID, deviceID)
	other := bytes.Clone(reference)
	other[0] ^= 0xff

	target := tfmBoardTarget(t, "serial")
	element := target.element(t)
	record, roots, _ := target.registration(t, element, other)
	local := newDiceEnrollment(t, record, target.permitted, roots...)
	_, err := deviceAttest(local.client, element)

	require.Error(t, err, "a board whose image is not the approved one enrolled")
	require.ErrorIs(t, local.verifier.Refusal(), dice.ErrApplicationEvidenceMismatch)
	select {
	case <-local.server.issued:
		t.Fatal("the server issued a certificate to a board running another image")
	default:
	}
}

// The run never endorses a board on the board's own word: the certificate must
// be signed by the key the operator named.
func TestEndorsementRefusesABoardOfAnotherDeviceIDKey(t *testing.T) {
	deviceID, _, ev := tfmProvisioning(t)
	_, err := endorseDevice(ev.cert, parseDeviceID(t, deviceID))
	require.NoError(t, err)

	_, err = endorseDevice(ev.cert, tfwsim.TestDeviceIDPublicKey())
	require.ErrorIs(t, err, errNotSignedByDeviceID)

	// The alias key is in the certificate, and did not sign it either.
	alias, err := x509.ParseCertificate(ev.cert)
	require.NoError(t, err)
	_, err = endorseDevice(ev.cert, alias.PublicKey.(*ecdsa.PublicKey))
	require.ErrorIs(t, err, errNotSignedByDeviceID)

	_, err = endorseDevice(ev.cert[:len(ev.cert)-1], parseDeviceID(t, deviceID))
	require.ErrorContains(t, err, "the alias certificate")
}

// certificateFile writes certificates (DER) as one PEM file, in order.
func certificateFile(t *testing.T, certificates ...[]byte) string {
	t.Helper()
	var out []byte
	for _, der := range certificates {
		out = append(out, pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: der})...)
	}
	path := filepath.Join(t.TempDir(), "certificates.pem")
	require.NoError(t, os.WriteFile(path, out, 0o600))
	return path
}

// operatorTFMTarget is the target the environment of make hw-enroll HW_TFM=1
// describes, on the host's board. opened is set when the run opens the board.
func operatorTFMTarget(t *testing.T) (target enrollTarget, opened *bool) {
	t.Helper()
	targets := enrollTargets(t)
	require.Len(t, targets, 1)
	target, opened = targets[0], new(bool)
	target.open = func(t *testing.T) *tfw.Device {
		*opened = true
		return tfw.New(&tfmBoard{dir: t.TempDir()}, tfw.WithTimeout(30*time.Second))
	}
	return target, opened
}

// make hw-enroll HW_TFM=1 DEVICEID_CERT=<pem>: the adapter anchors on the
// certificate and the root the operator holds, so the board enrols with a
// control plane whose record holds the same two.
func TestAnOperatorsDeviceIDCertificateAnchorsATFMBoard(t *testing.T) {
	deviceID, reference, ev := tfmProvisioning(t)
	held, err := endorseDevice(ev.cert, parseDeviceID(t, deviceID))
	require.NoError(t, err)
	t.Setenv(envTFM, "1")
	t.Setenv(envSoftRoot, "")
	t.Setenv(envACMEDirectory, "")
	t.Setenv(envDeviceID, deviceID)
	t.Setenv(envDeviceIDCert, certificateFile(t, held.deviceID, held.root.Raw))
	t.Setenv(envAppReference, hex.EncodeToString(reference))

	for _, device := range []string{"192.0.2.1:7000", "board-serial"} {
		t.Run("in-process server/"+device, func(t *testing.T) {
			t.Setenv(envDevice, device)
			target, _ := operatorTFMTarget(t)
			record := enrollOnce(t, target)
			assert.Contains(t, record.Verdict, "the operator's DeviceID certificate")
		})
	}
	t.Setenv(envDevice, "192.0.2.1:7000")

	t.Run("in-process server, no certificate named", func(t *testing.T) {
		t.Setenv(envDeviceIDCert, "")
		target, _ := operatorTFMTarget(t)
		record := enrollOnce(t, target)
		assert.Contains(t, record.Verdict, "DeviceID certificate for the provisioned DeviceID")
	})

	alias, err := x509.ParseCertificate(ev.cert)
	require.NoError(t, err)
	identity, err := deviceattest01.DeviceIdentityFromCertificate(deviceattest01.FormatDICE, alias)
	require.NoError(t, err)
	plane := newDiceEnrollment(t, held.record(identity, reference), notSecurePermitted, held.root)
	t.Setenv(envACMEDirectory, plane.server.URL+"/acme/directory")
	t.Setenv(envACMERoots, certificateFile(t, plane.server.Certificate().Raw))

	t.Run("control plane", func(t *testing.T) {
		target, _ := operatorTFMTarget(t)
		record := enrollOnce(t, target)
		require.NoError(t, plane.verifier.Refusal())
		select {
		case issued := <-plane.server.issued:
			assert.Equal(t, issued.Raw, record.Chain[0].Raw)
		default:
			t.Fatal("the control plane issued no certificate")
		}
	})

	t.Run("control plane, no certificate named", func(t *testing.T) {
		t.Setenv(envDeviceIDCert, "")
		target, opened := operatorTFMTarget(t)
		_, err := target.endorsedElement(t)
		require.ErrorContains(t, err, envDeviceIDCert+" names no file")
		assert.False(t, *opened, "the board was opened")
	})
}

// A certificate file that does not vouch for the board DEVICEID names is
// refused: on the file alone before the board is opened, and on the board's
// own alias certificate when the file and DEVICEID agree on another key.
func TestACertificateForAnotherDeviceIDIsRefused(t *testing.T) {
	deviceID, _, ev := tfmProvisioning(t)
	alias, err := x509.ParseCertificate(ev.cert)
	require.NoError(t, err)
	issue := func(key *ecdsa.PublicKey) *endorsement {
		e, err := issueEndorsement(alias, key)
		require.NoError(t, err)
		return e
	}
	held, reissued := issue(parseDeviceID(t, deviceID)), issue(parseDeviceID(t, deviceID))
	otherKey := tfwsim.TestDeviceIDPublicKey()
	other := issue(otherKey)
	otherPoint, err := otherKey.Bytes()
	require.NoError(t, err)

	file := func(content []byte) string {
		path := filepath.Join(t.TempDir(), "file.pem")
		require.NoError(t, os.WriteFile(path, content, 0o600))
		return path
	}
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	require.NoError(t, err)
	keyDER, err := x509.MarshalPKCS8PrivateKey(key)
	require.NoError(t, err)
	keyPEM := pem.EncodeToMemory(&pem.Block{Type: "PRIVATE KEY", Bytes: keyDER})
	pair, err := os.ReadFile(certificateFile(t, held.deviceID, held.root.Raw))
	require.NoError(t, err)
	const text = "provisioning notes"

	t.Setenv(envDevice, "192.0.2.1:7000")
	t.Setenv(envTFM, "1")
	t.Setenv(envSoftRoot, "")
	t.Setenv(envACMEDirectory, "")
	for _, tc := range []struct {
		name, deviceID, cert string
		want                 string
		opened               bool
	}{
		{name: "missing file", cert: filepath.Join(t.TempDir(), "absent.pem"), want: "cannot be read"},
		{name: "no certificate", cert: file([]byte(text)), want: "holds no certificate"},
		{name: "a certificate that does not parse", cert: certificateFile(t, []byte(text)), want: "certificate 1 does not parse"},
		{name: "no root", cert: certificateFile(t, held.deviceID), want: "holds no root"},
		{name: "a third certificate", cert: certificateFile(t, held.deviceID, held.root.Raw, other.root.Raw), want: "holds 3 certificates"},
		{name: "private key", cert: file(append(bytes.Clone(pair), keyPEM...)), want: "holds a private key"},
		{name: "private key cut short", cert: file(append(bytes.Clone(pair), keyPEM[:len(keyPEM)/2]...)), want: "holds a private key"},
		{name: "another DeviceID", cert: certificateFile(t, other.deviceID, other.root.Raw), want: "is not for the DeviceID key"},
		{name: "root first", cert: certificateFile(t, held.root.Raw, held.deviceID), want: "is not for the DeviceID key"},
		{name: "another root", cert: certificateFile(t, held.deviceID, reissued.root.Raw), want: "is not signed by the root"},
		{
			name: "another board", deviceID: hex.EncodeToString(otherPoint[1:]),
			cert: certificateFile(t, other.deviceID, other.root.Raw), want: errNotSignedByDeviceID.Error(), opened: true,
		},
	} {
		t.Run(tc.name, func(t *testing.T) {
			if tc.deviceID == "" {
				tc.deviceID = deviceID
			}
			t.Setenv(envDeviceID, tc.deviceID)
			t.Setenv(envDeviceIDCert, tc.cert)
			target, opened := operatorTFMTarget(t)
			_, err := target.endorsedElement(t)
			require.ErrorContains(t, err, tc.want)
			assert.Equal(t, tc.opened, *opened, "whether the board was opened")
			assert.NotContains(t, err.Error(), text)
			assert.NotContains(t, err.Error(), string(bytes.Split(keyPEM, []byte("\n"))[1]))
		})
	}
}
