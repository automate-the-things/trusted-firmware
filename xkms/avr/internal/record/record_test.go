//go:build record && tfwsim

// Copyright (c) 2026 Jeremy Hahn
// Copyright (c) 2026 Automate The Things, LLC
//
// This file is part of trusted-firmware.
//
// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

// Package record captures the frames the element simulator answers a
// device-attest-01 enrolment with, and prints them as the Go literals
// xkms/avr/device_attest_vectors_test.go and
// xkms/avr/record_vectors_test.go pin.
//
// It is a recorder, not a test: it builds only with the record tag, which no
// gate runs a test with. make xkms-vet compiles and vets it. The version-1
// frames are recorded with
//
//	make BUILD_DIR=build/tmpl-v1 TFWSIM_ALIAS_TMPL=v1 tfwsim-atecc608a
//	dir=$(make -s --no-print-directory BUILD_DIR=build/tmpl-v1 TFWSIM_ALIAS_TMPL=v1 host-dir | tail -n 1)
//	cd xkms && TFWSIM_ALIAS_TMPL=v1 TFWSIM_DIR=$PWD/../$dir go test -tags record,tfwsim -count=1 -v ./avr/internal/record
//
// and the output pasted. Each run prints new signatures (the element signs
// with a fresh k), so its output is never compared with the pinned literals;
// a re-recording replaces them, with this command beside them.
//
// TFWSIM_ALIAS_TMPL=v1 on both the build and the run: the default build is
// version 2, whose certificates the version-1 replay refuses (it configures
// no anchor), and the build directory of its own keeps the two templates'
// objects apart, as make xkms-test-v1 does.
package record

import (
	"bytes"
	"context"
	"crypto/x509"
	"encoding/hex"
	"fmt"
	"io"
	"os"
	"strings"
	"sync"
	"testing"
	"time"

	deviceattest01 "github.com/jeremyhahn/go-xkms/pkg/acme/challenges/device-attest-01"
	"github.com/jeremyhahn/go-xkms/pkg/types"
	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/tfwsim"
	"github.com/jeremyhahn/trusted-firmware/xkms/avr"
	"github.com/stretchr/testify/require"
)

// tap keeps every byte the simulator writes, so the responses can be decoded
// after the exchange exactly as they crossed the wire.
type tap struct {
	io.ReadWriter
	mu sync.Mutex
	rx bytes.Buffer
}

func (t *tap) Read(p []byte) (int, error) {
	n, err := t.ReadWriter.Read(p)
	t.mu.Lock()
	t.rx.Write(p[:n])
	t.mu.Unlock()
	return n, err
}

// drain decodes the responses received since the last drain.
func (t *tap) drain() []tfw.Frame {
	t.mu.Lock()
	buf := append([]byte(nil), t.rx.Bytes()...)
	t.rx.Reset()
	t.mu.Unlock()
	var out []tfw.Frame
	for len(buf) > 0 {
		f, n, err := tfw.Decode(buf)
		if err != nil || n == 0 {
			buf = buf[1:]
			continue
		}
		if f.IsResponse() {
			out = append(out, f)
		}
		buf = buf[n:]
	}
	return out
}

func literal(name string, b []byte) string {
	h := hex.EncodeToString(b)
	var s strings.Builder
	fmt.Fprintf(&s, "%s = \"\" +\n", name)
	for len(h) > 64 {
		fmt.Fprintf(&s, "\t\"%s\" +\n", h[:64])
		h = h[64:]
	}
	fmt.Fprintf(&s, "\t\"%s\"\n", h)
	return s.String()
}

func show(t *testing.T, name string, frames []tfw.Frame) {
	for i, f := range frames {
		t.Logf("%s[%d] cmd=%#x status=%d\n%s", name, i, uint8(f.Cmd()), f.Status, literal(name, f.Payload))
	}
}

func TestRecord(t *testing.T) {
	link := &tap{}
	device := tfwsim.StartElementVia(t, func(rw io.ReadWriter) io.ReadWriter {
		link.ReadWriter = rw
		return link
	})
	// The simulator's known DeviceID key is pinned before the backend is
	// built: a version-2 claims set is refused unanchored, so without the
	// pin the version-2 capture below would never run.
	spki, err := x509.MarshalPKIXPublicKey(tfwsim.TestDeviceIDPublicKey())
	require.NoError(t, err)
	cfg := avr.DefaultConfig()
	cfg.Attestation = &avr.AttestationConfig{DeviceIDKey: spki}
	backend, err := avr.NewBackend(context.Background(), cfg, device)
	require.NoError(t, err)
	show(t, "caps", link.drain())

	t.Logf("%s", literal("deviceIDSPKI", spki))
	t.Logf("%s", literal("ueid", append([]byte{0x01}, tfwsim.TestSerial[:]...)))

	for _, keyAuth := range []string{"recorded-token.recorded-thumbprint", "another-token.another-thumbprint"} {
		nonce := deviceattest01.DICENonce(keyAuth)
		ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
		_, err := backend.AttestKey(ctx, &types.KeyAttributes{CN: avr.DefaultKeyCN}, nonce)
		require.NoError(t, err)
		show(t, "cert "+keyAuth, link.drain())

		var b [tfw.AliasNonceLen]byte
		copy(b[:], nonce)
		_, err = device.AttestCSR(ctx, b)
		cancel()
		require.NoError(t, err)
		show(t, "csr "+keyAuth, link.drain())
	}

	// Under TFWSIM_ALIAS_TMPL=v2, the default (make tfwsim-atecc608a)
	// the certificates above carry the empty record's digest and AttestKey's
	// record read is the one HSM_RECORD_READ answered with a range error.
	// A reported signal then grows the record, and one more enrolment
	// records the grown record's certificate and HSM_RECORD_READ answers
	// (xkms/avr/record_vectors_test.go).
	if os.Getenv("TFWSIM_ALIAS_TMPL") == "v1" {
		return
	}
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	_, err = device.HSMReport(ctx, tfw.HSMSignalIMAViolation)
	require.NoError(t, err)
	link.drain()
	grownNonce := deviceattest01.DICENonce("recorded-token.recorded-thumbprint")
	_, err = backend.AttestKey(ctx, &types.KeyAttributes{CN: avr.DefaultKeyCN}, grownNonce)
	require.NoError(t, err)
	show(t, "grown", link.drain())

	// The possession request over the grown certificate's claims set, which
	// carries eat_profile and submods (go-xkms#2569).
	var grownBinding [tfw.AliasNonceLen]byte
	copy(grownBinding[:], grownNonce)
	_, err = device.AttestCSR(ctx, grownBinding)
	require.NoError(t, err)
	show(t, "grown csr", link.drain())
}
