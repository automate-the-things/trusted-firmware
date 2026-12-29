// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"bytes"
	"context"
	"crypto/ecdsa"
	"crypto/sha256"
	"crypto/x509"
	"encoding/pem"
	"math/big"
	"os"
	"path/filepath"
	"strings"
	"testing"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
)

// operatorDevice is a device with an operator session: it verifies
// AUTH_RESPONSE under pub over the serial and nonce it gave out, and answers a
// reserved EEPROM read by whether the session is open. The three switches are
// the faults operatorCheck must see.
type operatorDevice struct {
	pub     *ecdsa.PublicKey
	open    bool
	ungated bool // answers the reserved read with no session
	trusts  bool // takes any signature
	stuck   bool // takes the signature and stays closed
}

func (o *operatorDevice) handle(cmd tfw.Cmd, p []byte) (tfw.Status, []byte) {
	serial := bytes.Repeat([]byte{0x5A}, tfw.SerialLen)
	nonce := bytes.Repeat([]byte{0xC3}, tfw.AuthNonceLen)
	switch cmd {
	case tfw.CmdAttest:
		ev := make([]byte, tfw.EvidenceLen)
		copy(ev[offDeviceID:], serial)
		page := 0 // the nonce asks for the first page, a page number for the rest
		if len(p) == 1 {
			page = int(p[0])
		}
		at := page * 48
		return tfw.StatusOK, append([]byte{byte(page), tfw.EvidenceLen}, ev[at:min(at+48, len(ev))]...)
	case tfw.CmdAuthChallenge:
		o.open = false
		return tfw.StatusOK, nonce
	case tfw.CmdAuthResponse:
		msg := sha256.Sum256(append(append([]byte("tfw-auth-v1"), serial...), nonce...))
		r, s := new(big.Int).SetBytes(p[:32]), new(big.Int).SetBytes(p[32:])
		if !o.trusts && !ecdsa.Verify(o.pub, msg[:], r, s) {
			return tfw.StatusErrCrypto, nil
		}
		o.open = !o.stuck
		return tfw.StatusOK, nil
	case tfw.CmdEEPROMRead:
		if !o.open && !o.ungated {
			return tfw.StatusErrAuthRequired, nil
		}
		return tfw.StatusOK, []byte("TFPR")
	}
	return tfw.StatusErrUnknownCmd, nil
}

var operatorCaps = &tfw.Caps{Features: tfw.FeatureAuthSession}

// operatorKeyFile writes key as a PEM file in dir.
func operatorKeyFile(dir string, key *ecdsa.PrivateKey) string {
	der, err := x509.MarshalPKCS8PrivateKey(key)
	if err != nil {
		panic(err)
	}
	file := filepath.Join(dir, "operator.pem")
	if err := os.WriteFile(file, pem.EncodeToMemory(&pem.Block{Type: "PRIVATE KEY", Bytes: der}), 0o600); err != nil {
		panic(err)
	}
	return file
}

func TestOperatorCheckOpensTheSession(t *testing.T) {
	key := childSigner().key
	o := &operatorDevice{pub: &key.PublicKey}
	operatorCheck(context.Background(), fakeT(t, o.handle), operatorCaps, operatorKeyFile(t.TempDir(), key))
	if !o.open {
		t.Error("operatorCheck passed and the session is not open")
	}
}

// operatorChild runs operatorCheck on o in the child, the device holding the
// key signed with unless o names another.
func operatorChild(o *operatorDevice, caps *tfw.Caps) func() {
	return func() {
		key := childSigner().key
		if o.pub == nil {
			o.pub = &key.PublicKey
		}
		d, _ := fake(o.handle)
		operatorCheck(context.Background(), d, caps, operatorKeyFile(os.TempDir(), key))
	}
}

func init() {
	children["operator no session"] = operatorChild(&operatorDevice{}, &tfw.Caps{})
	children["operator ungated"] = operatorChild(&operatorDevice{ungated: true}, operatorCaps)
	children["operator any key"] = operatorChild(&operatorDevice{trusts: true}, operatorCaps)
	children["operator stays closed"] = operatorChild(&operatorDevice{stuck: true}, operatorCaps)
	// An unbound key is refused as a stranger's is.
	children["operator unbound"] = func() {
		operatorChild(&operatorDevice{pub: &childSigner().key.PublicKey}, operatorCaps)()
	}
}

func TestOperatorCheckRefuses(t *testing.T) {
	for name, want := range map[string]string{
		"operator no session":   "wirecheck: caps: features 0x00000000: no operator session",
		"operator ungated":      "wirecheck: operator: a reserved read before the session answered <nil>",
		"operator any key":      "wirecheck: operator: a stranger's signature answered <nil>",
		"operator stays closed": "wirecheck: operator: a reserved read inside the session",
		"operator unbound":      "wirecheck: operator: the operator's signature: ",
	} {
		if got := runChild(t, name); !strings.Contains(got, want) {
			t.Errorf("%s: stderr %q, want %q", name, got, want)
		}
	}
}
