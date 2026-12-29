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
	"crypto/subtle"
	"errors"

	"github.com/jeremyhahn/go-xkms/pkg/attestation/securityevent"
	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
)

// SecurityEventRecord is the device's security-event record (#283), read
// beside the alias certificate whose claims set carries its digest.
//
// The certificate is the authenticated half: its version-2 claims set carries
// the record's Detached Submodule Digest under submods "a6", signed by the
// DeviceID key. The record itself travels unsigned, over HSM_RECORD_READ, and
// is worth something only because AttestKey has checked that its Claims-Set
// digests to that claim. The Claims-Set and the digest are go-xkms's encoding
// (securityevent.Encode, securityevent.DetachedDigest); the adapter encodes
// nothing of its own.
type SecurityEventRecord struct {
	// Entries are the record's entries in index order.
	Entries []securityevent.Entry

	// Count is the number of entries the device holds; len(Entries) == Count.
	Count uint8

	// Dropped is the number of entries lost after the record filled,
	// saturating at 0xFFFF.
	Dropped uint16

	// ClaimsSet is the record's Claims-Set as go-xkms encodes it, the bytes
	// Digest covers.
	ClaimsSet []byte

	// Digest is the Detached Submodule Digest, [alg, digest], the alias
	// certificate's claims set carries, and which ClaimsSet digests to.
	Digest []byte
}

// errRecordMoved is a read whose replies disagree with one another, or whose
// digest is not the claim: the record moved between the mint and the read, or
// during the read. AttestKey retakes the pair once on it and then refuses with
// ErrSecurityEventMismatch.
var errRecordMoved = errors.New("avr backend: the security-event record moved")

// readSecurityEventRecord reads the whole record over HSM_RECORD_READ and
// checks it against claim, the "a6" digest of the verified claims set. The
// caller holds b.wire, the same hold as the ATTEST_CERT whose certificate
// carried claim.
//
// A device error is returned as deviceError maps it. Replies that disagree on
// Count or Dropped, a read that ends before Count entries, and a digest that is
// not claim all return errRecordMoved.
func (b *Backend) readSecurityEventRecord(ctx context.Context, claim []byte) (*SecurityEventRecord, error) {
	got, err := b.device.HSMRecordReadAll(ctx)
	if err != nil {
		return nil, deviceError(err)
	}
	return checkSecurityEventRecord(got, claim)
}

// checkSecurityEventRecord builds the record from the HSM_RECORD_READ replies
// and compares its digest with claim in constant time.
func checkSecurityEventRecord(got []tfw.HSMRecordEntry, claim []byte) (*SecurityEventRecord, error) {
	rec := securityevent.Record{Entries: make([]securityevent.Entry, 0, len(got))}
	for i, e := range got {
		if i == 0 {
			rec.Count, rec.Dropped = e.Count, e.Dropped
		} else if e.Count != rec.Count || e.Dropped != rec.Dropped {
			return nil, errRecordMoved
		}
		rec.Entries = append(rec.Entries, securityevent.Entry{At: e.At, Kind: e.Kind, What: e.What, Result: e.Result})
	}

	// Encode refuses a Count that is not the number of entries read: a
	// record that grew or shrank between two reads.
	claimsSet, err := securityevent.Encode(rec)
	if errors.Is(err, securityevent.ErrCountMismatch) {
		return nil, errRecordMoved
	}
	if err != nil {
		return nil, err
	}
	digest, err := securityevent.DetachedDigest(claimsSet, securityevent.AlgSHA256)
	if err != nil {
		return nil, err
	}
	if subtle.ConstantTimeCompare(digest, claim) != 1 {
		return nil, errRecordMoved
	}
	return &SecurityEventRecord{
		Entries:   rec.Entries,
		Count:     rec.Count,
		Dropped:   rec.Dropped,
		ClaimsSet: claimsSet,
		Digest:    digest,
	}, nil
}
