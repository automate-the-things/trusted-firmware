// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"bytes"
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/x509"
	"encoding/hex"
	"encoding/pem"
	"errors"
	"fmt"
	"os"
	"strings"
	"time"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/serialport"
)

// --write-pubkey is its own mode: it puts a P-256 public key into one of the
// element's public-key slots through PROV_WRITE_PUBKEY, X then Y, and fails
// unless the slot reads back as the key. The file holds a public key and
// nothing else; a private key is refused unparsed.

// writePubKeyFlags are the flags --write-pubkey takes beside itself.
var writePubKeyFlags = map[string]bool{"write-pubkey": true, "slot": true, "baud": true, "timeout": true}

// runWritePubKey checks the mode's flags and its key file before it opens the
// port, so a refusal sends the element nothing. set is every flag given on
// the command line, args the positional arguments.
func runWritePubKey(set, args []string, path string, slot, baud int, timeout time.Duration) error {
	for _, name := range set {
		if !writePubKeyFlags[name] {
			return fmt.Errorf("--%s does not combine with --write-pubkey, which takes a key file, --slot and a port", name)
		}
	}
	if path == "" {
		return errors.New("--slot belongs to --write-pubkey <file>")
	}
	// The firmware answers RANGE for any other slot before it touches the
	// element, which writePubKey would report as a slotUnknown.
	var id uint8
	switch slot {
	case int(tfw.SlotImageSigning):
		id = tfw.SlotImageSigning
	case int(tfw.SlotSecureBootKey):
		id = tfw.SlotSecureBootKey
	default:
		return fmt.Errorf("--write-pubkey requires --slot %d (image signing) or --slot %d (secure boot), the element's public-key slots",
			tfw.SlotImageSigning, tfw.SlotSecureBootKey)
	}
	if len(args) != 1 {
		return fmt.Errorf("--write-pubkey takes one positional argument, the port; got %d", len(args))
	}
	key, err := readPubKey(path)
	if err != nil {
		return err
	}
	link, err := serialport.Open(args[0], baud)
	if err != nil {
		return err
	}
	// By here the write has reported its own result; a Close error on the
	// way out changes nothing written to the device.
	defer func() { _ = link.Close() }()
	return writePubKey(context.Background(), tfw.New(link, tfw.WithTimeout(timeout)), id, key)
}

// slotUnknown is what a failed write leaves. One status covers the words of a
// half and the read-back after them (tfw_prov_write_pubkey,
// src/caps/provision_atecc.c), and X is in the slot before Y is sent.
const slotUnknown = "the write or its read-back failed and the slot's content is unknown"

// halfNotWritten is what BAD_STATE and PROTECTED_REGION prove. The firmware
// answers them before it writes a word of the half it was sent. The error does
// not say which half that was, and Y is sent only once the slot has read back
// the new X, which then stays in it.
const halfNotWritten = "the half it answers was not written; if that was Y, the slot holds the new X beside its old Y"

// writePubKey writes key, X||Y, into slot. Device.ProvWritePubKey compares
// each read-back of the slot with what it sent and fails with a
// *tfw.ReadBackError when they differ, which says what the slot holds.
// BAD_STATE and PROTECTED_REGION are a halfNotWritten. An UNSUPPORTED answer is
// explained by explainUnsupported. Any other failure is a slotUnknown.
func writePubKey(ctx context.Context, dev *tfw.Device, slot uint8, key []byte) error {
	fmt.Printf("  writing the public key into slot %d\n", slot)
	if err := dev.ProvWritePubKey(ctx, slot, key); err != nil {
		var readBack *tfw.ReadBackError
		switch {
		case errors.Is(err, tfw.StatusErrUnsupported):
			return explainUnsupported(ctx, dev, slot, err)
		case errors.As(err, &readBack):
			return fmt.Errorf("write public key into slot %d: %w", slot, err)
		case errors.Is(err, tfw.StatusErrBadState), errors.Is(err, tfw.StatusErrProtectedRegion):
			return fmt.Errorf("write public key into slot %d: %s: %w", slot, halfNotWritten, err)
		default:
			return fmt.Errorf("write public key into slot %d: %s: %w", slot, slotUnknown, err)
		}
	}
	fmt.Printf("  slot %d reads back %s\n", slot, hex.EncodeToString(key))
	return nil
}

// explainUnsupported says why the part answered refusal, an UNSUPPORTED, to the
// write of slot. Two parts give that status: one whose UDS is an eFuse key, which
// has no slots (src/caps/provision_uds.c), and an element that reports its
// execution error (src/crypto/atecc608a/atecc.c). An answer to PROV_INFO other
// than UNSUPPORTED rules out the first. UNSUPPORTED there too leaves both: older
// firmware on an element passes the execution error through PROV_INFO as well.
func explainUnsupported(ctx context.Context, dev *tfw.Device, slot uint8, refusal error) error {
	_, efuse, err := readTier(ctx, dev)
	switch {
	case err != nil:
		return fmt.Errorf("write public key into slot %d: %s: %w; the part's tier could not be read: %w",
			slot, slotUnknown, refusal, err)
	case efuse:
		return fmt.Errorf("write public key into slot %d: either this part's UDS is an eFuse key and it has no public-key slots, "+
			"or it is a secure element whose older firmware reports the element's own error this way, and %s: %w",
			slot, slotUnknown, refusal)
	default:
		return fmt.Errorf("write public key into the secure element's slot %d: %s: %w", slot, slotUnknown, refusal)
	}
}

// readPubKey loads the key --write-pubkey names.
func readPubKey(path string) ([]byte, error) {
	b, err := os.ReadFile(path) // #nosec G304 -- the operator names the key file
	if err != nil {
		return nil, err
	}
	xy, err := parsePubKey(b)
	if err != nil {
		return nil, fmt.Errorf("--write-pubkey %s: %w", path, err)
	}
	return xy, nil
}

// parsePubKey returns the X||Y of a P-256 public key given as the raw 64-byte
// point or as a PEM "PUBLIC KEY" block, a SubjectPublicKeyInfo (RFC 5480).
// Either way the point must lie on the curve. A PEM block is the whole file:
// only whitespace may come before or after it.
func parsePubKey(b []byte) ([]byte, error) {
	block, rest := pem.Decode(b)
	if block == nil {
		if len(b) != tfw.OperatorPubkeyLen {
			return nil, fmt.Errorf("%d bytes and no PEM block: want the raw %d-byte X||Y or a PEM PUBLIC KEY",
				len(b), tfw.OperatorPubkeyLen)
		}
		if err := requireOnCurveP256(b); err != nil {
			return nil, err
		}
		return append([]byte(nil), b...), nil
	}
	// pem.Decode skips text before the first block it can decode, a block
	// whose body does not decode included, even one of the same type. The
	// bytes it consumed must start with this block's BEGIN line and hold no
	// other BEGIN line, so the decoded block is the first one in the file.
	t := bytes.TrimLeft(b, " \t\r\n")
	consumed := t[:len(t)-len(rest)]
	if !bytes.HasPrefix(consumed, []byte("-----BEGIN "+block.Type+"-----")) ||
		bytes.Count(consumed, []byte("-----BEGIN ")) != 1 {
		return nil, errors.New("more before the PEM PUBLIC KEY block: want one key")
	}
	if strings.Contains(block.Type, "PRIVATE") {
		return nil, fmt.Errorf("a PEM %s block: --write-pubkey takes the public key only", block.Type)
	}
	if block.Type != "PUBLIC KEY" {
		return nil, fmt.Errorf("a PEM %s block: want PUBLIC KEY, a SubjectPublicKeyInfo", block.Type)
	}
	if len(bytes.TrimSpace(rest)) != 0 {
		return nil, errors.New("more after the PEM PUBLIC KEY block: want one key")
	}
	pub, err := x509.ParsePKIXPublicKey(block.Bytes)
	if err != nil {
		return nil, fmt.Errorf("PEM PUBLIC KEY: %w", err)
	}
	ec, ok := pub.(*ecdsa.PublicKey)
	if !ok {
		return nil, fmt.Errorf("a %T: want an ECDSA P-256 key", pub)
	}
	if ec.Curve != elliptic.P256() {
		return nil, fmt.Errorf("an ECDSA %s key: want P-256", ec.Params().Name)
	}
	sec1, err := ec.Bytes()
	if err != nil {
		return nil, fmt.Errorf("PEM PUBLIC KEY: %w", err)
	}
	// The SEC1 uncompressed form, 0x04 || X || Y.
	return sec1[1:], nil
}
