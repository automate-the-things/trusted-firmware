// Copyright (c) 2026 Jeremy Hahn
// Copyright (c) 2026 Automate The Things, LLC
//
// This file is part of trusted-firmware.
//
// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package avr

import (
	"context"
	"crypto/ecdsa"
	"sync"
	"testing"
	"time"

	deviceattest01 "github.com/jeremyhahn/go-xkms/pkg/acme/challenges/device-attest-01"
	"github.com/jeremyhahn/go-xkms/pkg/attestation/dice"
	"github.com/jeremyhahn/go-xkms/pkg/attestation/securityevent"
	"github.com/jeremyhahn/go-xkms/pkg/types"
	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

// v2Link answers CAPS and the given version-2 certificate pages, again for
// each take, and the given HSM_RECORD_READ answers in order, one per frame
// whatever the index asked: past the last it answers a range error, the
// device's answer for an index past the record.
func v2Link(t *testing.T, pages, record []string) *fakeLink {
	t.Helper()
	link := recordedLink(t, pages, recAttestCSRHex)
	link.repeatPages = true
	link.pagedReplies[tfw.CmdHSMRecordRead] = [][]byte{}
	for _, r := range record {
		link.pagedReplies[tfw.CmdHSMRecordRead] = append(link.pagedReplies[tfw.CmdHSMRecordRead], unhex(t, r))
	}
	return link
}

func attestRecorded(t *testing.T, b *Backend) (*Attestation, error) {
	t.Helper()
	result, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, deviceattest01.DICENonce(recKeyAuth))
	if err != nil {
		return nil, err
	}
	return result.(*Attestation), nil
}

// newProvisionedBackend is a backend holding the device's provisioned
// DeviceID key, the anchor go-xkms v0.67 requires before it accepts a
// version-2 claims set from a chain with no trust store.
func newProvisionedBackend(t *testing.T, link *fakeLink) *Backend {
	t.Helper()
	cfg := testConfig()
	cfg.Attestation = &AttestationConfig{DeviceIDKey: unhex(t, recDeviceIDSPKIHex)}
	b, err := NewBackend(context.Background(), cfg, newTestDevice(link))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b.Close()) })
	return b
}

// commands lists the ATTEST_CERT and HSM_RECORD_READ frames the backend sent,
// in order.
func commands(link *fakeLink) []tfw.Cmd {
	var out []tfw.Cmd
	for _, f := range link.requests {
		if c := f.Cmd(); c == tfw.CmdAttestCert || c == tfw.CmdHSMRecordRead {
			out = append(out, c)
		}
	}
	return out
}

func count(cmds []tfw.Cmd, c tfw.Cmd) int {
	n := 0
	for _, x := range cmds {
		if x == c {
			n++
		}
	}
	return n
}

// changed returns the grown record's answers with one byte of each answer
// set: at is the payload offset, v the value.
func changed(at int, v string) []string {
	out := make([]string, len(recV2GrownRecord))
	for i, r := range recV2GrownRecord {
		out[i] = r[:2*at] + v + r[2*at+2:]
	}
	return out
}

func TestAttestKeyReturnsTheRecordBesideTheChain(t *testing.T) {
	link := v2Link(t, recV2GrownAttestCertPages, recV2GrownRecord)
	att, err := attestRecorded(t, newProvisionedBackend(t, link))
	require.NoError(t, err)

	require.NotEmpty(t, att.Chain)
	rec := att.SecurityEvents
	require.NotNil(t, rec, "a version-2 claims set carries the record's digest")
	assert.Equal(t, uint8(5), rec.Count)
	assert.Zero(t, rec.Dropped)
	require.Len(t, rec.Entries, 5)
	assert.Equal(t, securityevent.Entry{At: 0x1e, Kind: tfw.HSMRecordSignal, What: 0x04, Result: 0}, rec.Entries[0])
	assert.Equal(t, securityevent.Entry{At: 0x1e, Kind: tfw.HSMRecordAction, What: 0x06, Result: 0}, rec.Entries[4])

	uccs, err := tfw.AliasUCCS(att.CertificateDER)
	require.NoError(t, err)
	claim, ok, err := tfw.SecurityEventDigest(uccs)
	require.NoError(t, err)
	require.True(t, ok)
	assert.Equal(t, claim, rec.Digest, "the digest is the claim the certificate carries")
	got, err := securityevent.VerifyDetached(rec.ClaimsSet, rec.Digest)
	require.NoError(t, err, "go-xkms reads the Claims-Set back under the digest")
	assert.Equal(t, rec.Entries, got.Entries)
	assert.Equal(t, 5, count(commands(link), tfw.CmdHSMRecordRead), "one read of the record, entry by entry")
}

func TestAttestKeyRefusesARecordWhoseEntryChanged(t *testing.T) {
	// The last byte of each answer is the entry's result; both takes answer
	// the changed record.
	bad := changed(9, "01")
	link := v2Link(t, recV2GrownAttestCertPages, append(append([]string{}, bad...), bad...))
	_, err := attestRecorded(t, newProvisionedBackend(t, link))
	require.ErrorIs(t, err, ErrSecurityEventMismatch)
	assert.Equal(t, 2*len(recV2GrownAttestCertPages), count(commands(link), tfw.CmdAttestCert), "the pair is retaken once")
}

func TestAttestKeyRefusesARecordWhoseDroppedCountChanged(t *testing.T) {
	// Bytes 1 and 2 are dropped (LE16).
	bad := changed(1, "01")
	link := v2Link(t, recV2GrownAttestCertPages, append(append([]string{}, bad...), bad...))
	_, err := attestRecorded(t, newProvisionedBackend(t, link))
	require.ErrorIs(t, err, ErrSecurityEventMismatch)

	// Replies that disagree on dropped within one read count the same.
	mixed := append([]string{}, recV2GrownRecord...)
	mixed[2] = bad[2]
	link = v2Link(t, recV2GrownAttestCertPages, append(append([]string{}, mixed...), mixed...))
	_, err = attestRecorded(t, newProvisionedBackend(t, link))
	require.ErrorIs(t, err, ErrSecurityEventMismatch)
}

func TestAttestKeyRetakesOnceWhenTheRecordMovedUnderTheRead(t *testing.T) {
	// The first read sees an entry that is not the one minted; the retake
	// reads the record the certificate carries.
	link := v2Link(t, recV2GrownAttestCertPages, append(changed(9, "07"), recV2GrownRecord...))
	att, err := attestRecorded(t, newProvisionedBackend(t, link))
	require.NoError(t, err)
	require.NotNil(t, att.SecurityEvents)
	assert.Equal(t, uint8(5), att.SecurityEvents.Count)
	cmds := commands(link)
	assert.Equal(t, 2*len(recV2GrownAttestCertPages), count(cmds, tfw.CmdAttestCert), "certificate, record, certificate, record")
	assert.Equal(t, 10, count(cmds, tfw.CmdHSMRecordRead))

	// A count that disagrees between the answers of one read (the record
	// grew under it) counts as a move: retaken, then the good read passes.
	grew := append([]string{}, recV2GrownRecord...)
	grew[3] = "06" + grew[3][2:]
	link = v2Link(t, recV2GrownAttestCertPages, append(grew, recV2GrownRecord...))
	_, err = attestRecorded(t, newProvisionedBackend(t, link))
	require.NoError(t, err)
}

func TestAttestKeyReadsNoRecordFromAVersion1Device(t *testing.T) {
	link := recordedLink(t, recAttestCertPages, recAttestCSRHex)
	att, err := attestRecorded(t, newProvisionedBackend(t, link))
	require.NoError(t, err)
	assert.Nil(t, att.SecurityEvents, "a claims set without submods is no record")
	assert.Zero(t, count(commands(link), tfw.CmdHSMRecordRead), "no HSM_RECORD_READ frame")
}

// Over the network link the device refuses HSM_RECORD_READ (the Ethernet
// allow-list, src/proto/link_eth.h, keeps it serial-only), so a backend told
// it is on that link sends no record read: the version-2 chain is still
// verified and returned, with no record beside it, and the enrolment goes on
// past AttestKey: the device signs the version-2 possession request (its
// eat_profile and submods, go-xkms#2569) and go-xkms accepts it.
// TestAttestKeyRefusesARecordItCannotReadOverTheNetworkLink pins the evidence
// contract: a version-2 claims set describes a security-event record that
// travels beside the envelope, so over the network link, which cannot carry
// HSM_RECORD_READ, a caller that did not ask for the certificate alone is
// refused rather than handed evidence without its record.
func TestAttestKeyRefusesARecordItCannotReadOverTheNetworkLink(t *testing.T) {
	link := v2Link(t, recV2GrownAttestCertPages, recV2GrownRecord)
	cfg := testConfig()
	cfg.Attestation = &AttestationConfig{DeviceIDKey: unhex(t, recDeviceIDSPKIHex), NetworkLink: true}
	b, err := NewBackend(context.Background(), cfg, newTestDevice(link))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b.Close()) })

	att, err := attestRecorded(t, b)
	require.ErrorIs(t, err, ErrSecurityEventsUnavailable)
	assert.Nil(t, att)
	assert.Zero(t, count(commands(link), tfw.CmdHSMRecordRead), "no HSM_RECORD_READ frame on the network link")
}

// TestAttestKeyRefusesAnUnanchoredVersion2Certificate drives AttestKey with
// the recorded version-2 certificate and neither a trust store nor a
// DeviceID key: go-xkms never reads a version-2 claims set unanchored, so
// AttestKey refuses it and hands back no attestation.
func TestAttestKeyRefusesAnUnanchoredVersion2Certificate(t *testing.T) {
	link := v2Link(t, recV2GrownAttestCertPages, recV2GrownRecord)
	cfg := testConfig()
	cfg.Attestation = &AttestationConfig{}
	b, err := NewBackend(context.Background(), cfg, newTestDevice(link))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b.Close()) })

	att, err := attestRecorded(t, b)
	require.ErrorIs(t, err, dice.ErrClaimsSetV2Unanchored)
	assert.Nil(t, att)
	assert.Zero(t, count(commands(link), tfw.CmdHSMRecordRead), "no record is read for refused evidence")
}

// TestAttestKeyCertificateOnlyReadsNoRecordOverSerial pins that a
// certificate-only request reads no record on serial either: the chain and
// claims are verified, the record is not asked for.
func TestAttestKeyCertificateOnlyReadsNoRecordOverSerial(t *testing.T) {
	link := v2Link(t, recV2GrownAttestCertPages, recV2GrownRecord)
	cfg := testConfig()
	cfg.Attestation = &AttestationConfig{DeviceIDKey: unhex(t, recDeviceIDSPKIHex), CertificateOnly: true}
	b, err := NewBackend(context.Background(), cfg, newTestDevice(link))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b.Close()) })

	att, err := attestRecorded(t, b)
	require.NoError(t, err)
	assert.True(t, att.Anchored)
	assert.Nil(t, att.SecurityEvents, "a certificate-only request reads no record")
	assert.Zero(t, count(commands(link), tfw.CmdHSMRecordRead), "no HSM_RECORD_READ frame for a certificate-only request")
}

func TestAttestKeyReadsNoRecordOverTheNetworkLink(t *testing.T) {
	link := v2Link(t, recV2GrownAttestCertPages, recV2GrownRecord).
		answer(tfw.CmdAttestCSR, unhex(t, recV2GrownAttestCSRHex))
	cfg := testConfig()
	cfg.Attestation = &AttestationConfig{DeviceIDKey: unhex(t, recDeviceIDSPKIHex), NetworkLink: true, CertificateOnly: true}
	b, err := NewBackend(context.Background(), cfg, newTestDevice(link))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b.Close()) })

	att, err := attestRecorded(t, b)
	require.NoError(t, err)
	require.NotEmpty(t, att.Chain)
	assert.True(t, att.Anchored, "the version-2 chain is anchored by the DeviceID key")
	assert.Nil(t, att.SecurityEvents, "the network link reads no record")
	assert.Zero(t, count(commands(link), tfw.CmdHSMRecordRead), "no HSM_RECORD_READ frame on the network link")

	// The approved image's reference comes from the separate version-1
	// recording of the same image, never from this attestation.
	verifier := recordedVerifier(t, provisioned(t, unhex(t, recDeviceIDSPKIHex)))
	verified := verifyRecorded(t, verifier, att)
	signer, err := b.PossessionSigner(att)
	require.NoError(t, err)
	der, err := deviceattest01.SignPossessionCSR(signer, att.Claims, att.Nonce)
	require.NoError(t, err, "the device signed the version-2 request go-xkms builds, byte for byte")
	csr := parseCSR(t, der)
	require.NoError(t, verified.VerifyPossessionCSR(csr, ueidIdentifiers(recUeidHex), recordedApplicationReference(t)))
	require.NoError(t, verified.BindCSRKey(csr))
	assert.True(t, csr.PublicKey.(*ecdsa.PublicKey).Equal(recordedDeviceID(t)),
		"the request is for the key the device attested")
}

func TestAttestKeyAcceptsAnEmptyRecord(t *testing.T) {
	link := v2Link(t, recV2EmptyAttestCertPages, nil)
	att, err := attestRecorded(t, newProvisionedBackend(t, link))
	require.NoError(t, err)
	rec := att.SecurityEvents
	require.NotNil(t, rec)
	assert.Zero(t, rec.Count)
	assert.Zero(t, rec.Dropped)
	assert.Empty(t, rec.Entries)
	_, err = securityevent.VerifyDetached(rec.ClaimsSet, rec.Digest)
	require.NoError(t, err)
	assert.Equal(t, 1, count(commands(link), tfw.CmdHSMRecordRead), "index 0 answered a range error")

	// The empty record's certificate refuses a record that has an entry.
	link = v2Link(t, recV2EmptyAttestCertPages, recV2GrownRecord)
	_, err = attestRecorded(t, newProvisionedBackend(t, link))
	require.ErrorIs(t, err, ErrSecurityEventMismatch)
}

// interposer lets a second AttestKey start while the first is reading the
// record, and records the order the frames reached the device in.
type interposer struct {
	*fakeLink
	once  sync.Once
	start func()

	// heldAtRead is whether the wire was held when the first record read
	// reached the device.
	heldAtRead bool
	wire       *sync.Mutex
}

func (l *interposer) Write(p []byte) (int, error) {
	if f, _, err := tfw.Decode(p); err == nil && f.Cmd() == tfw.CmdHSMRecordRead {
		l.once.Do(func() {
			if l.wire.TryLock() {
				l.wire.Unlock()
			} else {
				l.heldAtRead = true
			}
			l.start()
		})
	}
	return l.fakeLink.Write(p)
}

func TestTheRecordReadHoldsTheWireWithTheCertificate(t *testing.T) {
	link := &interposer{fakeLink: v2Link(t, recV2GrownAttestCertPages, recV2GrownRecord)}
	cfg := testConfig()
	cfg.RequestTimeout = 5 * time.Second // the interposed pause is not a slow device
	cfg.Attestation = &AttestationConfig{DeviceIDKey: unhex(t, recDeviceIDSPKIHex)}
	b, err := NewBackend(context.Background(), cfg, tfw.New(link, tfw.WithTimeout(5*time.Second)))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b.Close()) })

	link.wire = b.wire
	second := make(chan error, 1)
	link.start = func() {
		go func() {
			_, err := attestRecorded(t, b)
			second <- err
		}()
	}
	_, err = attestRecorded(t, b)
	require.NoError(t, err)
	require.NoError(t, <-second)
	assert.True(t, link.heldAtRead, "the record is read under the hold the certificate was taken under")

	pages := len(recV2GrownAttestCertPages)
	var want []tfw.Cmd
	for range 2 {
		for range pages {
			want = append(want, tfw.CmdAttestCert)
		}
		for range recV2GrownRecord {
			want = append(want, tfw.CmdHSMRecordRead)
		}
	}
	assert.Equal(t, want, commands(link.fakeLink), "each certificate's record is read before the next certificate is taken")
}
