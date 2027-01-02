// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"context"
	"encoding/hex"
	"errors"
	"fmt"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
)

// The steps for a part whose UDS is an eFuse key it burns itself, the ESP32's
// hmac-p256 tier (src/caps/provision_uds.c). The part has no config zone, no
// locks and no slots: PROV_GENKEY burns the UDS and answers the DeviceID
// point, PROV_PUBKEY reads the point back, and every other provisioning
// command answers UNSUPPORTED.
//
// PROV_GENKEY cannot be undone. It is sent only after PROV_PUBKEY has said
// that the part is empty, and at most once in a run, whatever its answer.

// deviceIDKeyOf is what a DeviceID point proves the part holds. A secure
// element whose older firmware answers PROV_INFO with UNSUPPORTED gets these
// steps too, and answers PROV_PUBKEY with the point of the key in its DeviceID
// slot (src/caps/provision_atecc.c). It never answers NOT_PROVISIONED, so
// nothing is burned on it, and a text that follows that answer names the UDS
// alone.
const deviceIDKeyOf = "a DeviceID key (" + unsupportedParts + ")"

// udsPresence is what one PROV_PUBKEY says of the part. The zero value is
// "not known", which permits no burn.
type udsPresence int

const (
	udsUnknown udsPresence = iota
	udsEmpty
	// udsPresent is a DeviceID point: a deviceIDKeyOf.
	udsPresent
)

// udsState reads whether the part holds a DeviceID key. It burns nothing. The
// point is set for udsPresent only and lies on P-256; the error is set for
// udsUnknown only: a status other than NOT_PROVISIONED, no reply, a short reply
// or bytes that are not a point on the curve.
func udsState(ctx context.Context, dev *tfw.Device) (udsPresence, []byte, error) {
	point, err := dev.ProvPubKey(ctx, tfw.SlotDeviceID)
	if errors.Is(err, tfw.StatusErrNotProvisioned) {
		return udsEmpty, nil, nil
	}
	if err == nil {
		err = requireOnCurveP256(point)
	}
	if err != nil {
		return udsUnknown, nil, fmt.Errorf("read the DeviceID point: %w", err)
	}
	return udsPresent, point, nil
}

// udsPlan is --dry-run: it reads the part's state and says what --commit
// would send. A state it cannot read is an error, as it is for --commit.
func udsPlan(ctx context.Context, dev *tfw.Device) error {
	state, point, err := udsState(ctx, dev)
	if err != nil {
		return fmt.Errorf("%w; --commit would burn nothing", err)
	}
	fmt.Print("\nplan -- DRY RUN, nothing will be written\n\n")
	if state == udsPresent {
		fmt.Printf("  the part holds %s; deviceid %s\n", deviceIDKeyOf, hex.EncodeToString(point))
		fmt.Println("  NOTE: --commit will refuse this part: an eFuse UDS is burned once and cannot be replaced.")
		return nil
	}
	fmt.Println("  the part holds no UDS")
	fmt.Printf("  burn the UDS eFuse key and derive the DeviceID key  slot %d   IRREVERSIBLE\n", tfw.SlotDeviceID)
	return nil
}

// runUDSVerify passes a part that holds a DeviceID key whose point is on the
// curve, and returns the point. It burns nothing.
func runUDSVerify(ctx context.Context, dev *tfw.Device) ([]byte, error) {
	state, point, err := udsState(ctx, dev)
	if err != nil {
		return nil, err
	}
	if state != udsPresent {
		return nil, errors.New("the part holds no UDS: it is not provisioned")
	}
	fmt.Printf("deviceid  %s\n", hex.EncodeToString(point))
	return point, nil
}

// runUDSCommit burns the UDS of an empty part and returns its DeviceID point.
//
// A PROV_GENKEY that does not answer with a point may still have burned: the
// part can fail after the burn, or its reply can be lost. So the part is read
// once more and its answer decides the result. PROV_GENKEY is not sent again.
func runUDSCommit(ctx context.Context, dev *tfw.Device) ([]byte, error) {
	state, point, err := udsState(ctx, dev)
	if err != nil {
		return nil, fmt.Errorf("%w; nothing was burned", err)
	}
	if state != udsEmpty {
		return nil, &commitError{fmt.Sprintf("the part already holds %s; an eFuse UDS cannot be replaced; its DeviceID is %s; "+
			"--verify --record joins it to a record", deviceIDKeyOf, hex.EncodeToString(point))}
	}

	fmt.Println("  burning the UDS eFuse key (irreversible)")
	point, burnErr := dev.ProvGenKey(ctx, tfw.SlotDeviceID)
	if burnErr == nil {
		burnErr = requireOnCurveP256(point)
	}
	if burnErr != nil {
		state, point, err = udsState(ctx, dev)
		switch state {
		case udsPresent:
			fmt.Printf("  the burn answered %q; the part holds a UDS, and its point was read back\n", burnErr)
		case udsEmpty:
			return nil, fmt.Errorf("burn the UDS: %w; the part reports no UDS", burnErr)
		default:
			return nil, fmt.Errorf("burn the UDS: %w; whether the part holds a UDS is unknown (%w); "+
				"read it with --dry-run before anything else", burnErr, err)
		}
	}

	fmt.Printf("\nrecord this, it is the provisioning record's DeviceID:\n  %s\n", hex.EncodeToString(point))
	return point, nil
}

// udsCommitRecorded is --commit, and with --record it joins the part's point
// to the record --bake-eeprom started. The record is checked before the part
// is sent anything: a refusal after the burn would leave a device no record
// names.
func udsCommitRecorded(ctx context.Context, dev *tfw.Device, recordPath string) error {
	if recordPath != "" {
		if err := recordReadyForPoint(recordPath); err != nil {
			return err
		}
	}
	point, err := runUDSCommit(ctx, dev)
	if err != nil || recordPath == "" {
		return err
	}
	if err := recordPoint(recordPath, point); err != nil {
		return err
	}
	fmt.Printf("record: %s joins the serial to this DeviceID\n", recordPath)
	return nil
}

// udsVerifyRecorded is --verify, and with --record it checks the part's point
// against the record, or joins it when --commit ended before it could.
func udsVerifyRecorded(ctx context.Context, dev *tfw.Device, recordPath string) error {
	point, err := runUDSVerify(ctx, dev)
	if err != nil || recordPath == "" {
		return err
	}
	if err := recordPoint(recordPath, point); err != nil {
		return err
	}
	fmt.Printf("record: %s names this part's DeviceID\n", recordPath)
	return nil
}
