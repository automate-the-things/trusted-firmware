package main

import (
	"bytes"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/sha256"
	"crypto/x509"
	"encoding/hex"
	"errors"
	"fmt"
	"strings"

	"github.com/jeremyhahn/go-xkms/pkg/attestation/dice"
)

// linePrefix starts every line of the report src/tz/tfm/ns/dice_report.c
// writes.
const linePrefix = "tfw-ns: dice "

// Report is what the NS application on TF-M read from the DICE partition.
type Report struct {
	Nonce       []byte // the nonce it asked the alias certificate for
	DeviceIDPub []byte // the DeviceID point, X||Y
	AliasPub    []byte // the alias point, X||Y
	Cert        []byte // the alias certificate, DER
}

// Tier is the crypto tier the partition was started at, which the alias
// certificate's notSecure flag states (TFW_DICE_TIER, plan 608 slice 3).
type Tier string

const (
	// TierSoftware: the key is computed in software; notSecure must be set.
	TierSoftware Tier = "software"
	// TierHardware: the port backs the HUK in hardware; no flag is permitted.
	TierHardware Tier = "hardware"
)

var errReport = errors.New("tfw-dice-check: report")

// Parse reads the report out of a UART log: one nonce, deviceid-pub,
// alias-pub and alias-cert line each, then ok. A FAIL line is the NS
// application's own refusal and is returned as the error.
func Parse(log []byte) (*Report, error) {
	r := &Report{}
	fields := map[string]*[]byte{
		"nonce":        &r.Nonce,
		"deviceid-pub": &r.DeviceIDPub,
		"alias-pub":    &r.AliasPub,
		"alias-cert":   &r.Cert,
	}
	sizes := map[string]int{"nonce": 32, "deviceid-pub": 64, "alias-pub": 64}
	ok := false
	for _, line := range strings.Split(string(log), "\n") {
		_, rest, found := strings.Cut(strings.TrimRight(line, "\r"), linePrefix)
		if !found {
			continue
		}
		if ok {
			return nil, fmt.Errorf("%w: %q after ok", errReport, rest)
		}
		key, val, _ := strings.Cut(rest, " ")
		switch key {
		case "ok":
			ok = true
			continue
		case "FAIL":
			return nil, fmt.Errorf("%w: the NS application failed: %s", errReport, val)
		}
		dst, known := fields[key]
		if !known {
			return nil, fmt.Errorf("%w: unknown line %q", errReport, key)
		}
		if *dst != nil {
			return nil, fmt.Errorf("%w: %s twice", errReport, key)
		}
		b, err := hex.DecodeString(val)
		if err != nil {
			return nil, fmt.Errorf("%w: %s: %v", errReport, key, err)
		}
		if n, fixed := sizes[key]; (fixed && len(b) != n) || len(b) == 0 {
			return nil, fmt.Errorf("%w: %s is %d bytes", errReport, key, len(b))
		}
		*dst = b
	}
	for _, key := range []string{"nonce", "deviceid-pub", "alias-pub", "alias-cert"} {
		if *fields[key] == nil {
			return nil, fmt.Errorf("%w: no %s line", errReport, key)
		}
	}
	if !ok {
		return nil, fmt.Errorf("%w: no ok line", errReport)
	}
	return r, nil
}

// point is the uncompressed SEC1 form of an X||Y P-256 point.
func point(xy []byte) []byte {
	return append([]byte{4}, xy...)
}

// Check holds the report to the profile go-xkms device-attest-01's "dice"
// format verifies: the certificate is the alias key's, signed with
// ECDSA-SHA256 by the DeviceID key the partition reported, and dice.Verify
// accepts it for the nonce with a DiceTcbInfo, a UEID and the flags the
// tier states.
//
// The DeviceID point anchors the leaf here, in place of TrustedRoots: the
// QEMU run has no provisioned DeviceID certificate, so the check is that the
// partition's own DeviceID key signed it.
func Check(r *Report, tier Tier) (*dice.Evidence, error) {
	opts := dice.VerifyOptions{
		ExpectedNonce:           r.Nonce,
		RequireTcbInfo:          true,
		RequireUeid:             true,
		RequireDeviceSignedLeaf: true,
	}
	switch tier {
	case TierSoftware:
		opts.PermittedFlags.NotSecure = true
	case TierHardware:
	default:
		return nil, fmt.Errorf("tfw-dice-check: tier %q is not software or hardware", tier)
	}

	leaf, err := x509.ParseCertificate(r.Cert)
	if err != nil {
		return nil, fmt.Errorf("tfw-dice-check: alias certificate: %w", err)
	}
	pub, isECDSA := leaf.PublicKey.(*ecdsa.PublicKey)
	if !isECDSA {
		return nil, errors.New("tfw-dice-check: the alias certificate's key is not ECDSA")
	}
	pubBytes, err := pub.Bytes()
	if err != nil || !bytes.Equal(pubBytes, point(r.AliasPub)) {
		return nil, errors.New("tfw-dice-check: the alias certificate is not for the alias key the partition reported")
	}
	devid, err := ecdsa.ParseUncompressedPublicKey(elliptic.P256(), point(r.DeviceIDPub))
	if err != nil {
		return nil, fmt.Errorf("tfw-dice-check: deviceid-pub: %w", err)
	}
	if leaf.SignatureAlgorithm != x509.ECDSAWithSHA256 {
		return nil, fmt.Errorf("tfw-dice-check: the alias certificate is signed with %v, not ECDSA-SHA256", leaf.SignatureAlgorithm)
	}
	digest := sha256.Sum256(leaf.RawTBSCertificate)
	if !ecdsa.VerifyASN1(devid, digest[:], leaf.Signature) {
		return nil, errors.New("tfw-dice-check: the DeviceID key the partition reported did not sign the alias certificate")
	}

	ev, err := dice.Verify([]*x509.Certificate{leaf}, &opts)
	if err != nil {
		return nil, fmt.Errorf("tfw-dice-check: dice: %w", err)
	}
	if tier == TierSoftware && !ev.Flags.NotSecure {
		return nil, errors.New("tfw-dice-check: a software tier's alias certificate does not set notSecure")
	}
	return ev, nil
}
