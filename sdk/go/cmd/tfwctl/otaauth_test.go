// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"encoding/hex"
	"errors"
	"io/fs"
	"os"
	"path/filepath"
	"strings"
	"testing"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

// writeSigFile writes body to a file in a fresh t.TempDir() and returns its path.
func writeSigFile(t *testing.T, body []byte) string {
	t.Helper()
	path := filepath.Join(t.TempDir(), "sig")
	require.NoError(t, os.WriteFile(path, body, 0o600))
	return path
}

// TestTakeOTASigKeepsTheBytesInOrder gives a signature of 64 distinct bytes in
// each form and proves takeOTASig returns them in order, and the other
// arguments in order: a fixture of one repeated byte cannot show either.
func TestTakeOTASigKeepsTheBytesInOrder(t *testing.T) {
	want := make([]byte, tfw.OTAAuthSigLen)
	for i := range want {
		want[i] = byte(i)
	}
	text := hex.EncodeToString(want)

	cases := []struct {
		name string
		flag string
	}{
		{"hex flag", "--sig=" + text},
		{"raw file", "--sig-file=" + writeSigFile(t, want)},
		{"upper-case hex file", "--sig-file=" + writeSigFile(t, []byte(strings.ToUpper(text)+"\n"))},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			sig, rest, found, err := takeOTASig([]string{"--activate", tc.flag, "image.bin"})
			require.NoError(t, err)
			require.True(t, found)
			assert.Equal(t, want, sig[:])
			assert.Equal(t, []string{"--activate", "image.bin"}, rest)
		})
	}
}

// TestTakeOTASigWithoutAFlagReturnsTheArgs: no --sig or --sig-file leaves the
// arguments as they were and the signature zero.
func TestTakeOTASigWithoutAFlagReturnsTheArgs(t *testing.T) {
	sig, rest, found, err := takeOTASig([]string{"now"})
	require.NoError(t, err)
	assert.False(t, found)
	assert.Equal(t, []string{"now"}, rest)
	assert.Equal(t, [tfw.OTAAuthSigLen]byte{}, sig)
}

// TestTakeOTASigRefusals covers each refusal: a second flag, a hex of the wrong
// length, a raw file of the wrong length and a file that cannot be read. Each
// comes after a positional argument, which the refusal must not return. The
// texts are written out, so that a flag left out of a message fails here.
func TestTakeOTASigRefusals(t *testing.T) {
	good := "--sig=" + strings.Repeat("ee", tfw.OTAAuthSigLen)
	missing := "--sig-file=" + filepath.Join(t.TempDir(), "absent")
	const wrongLength = "the authorization is 64 bytes: --sig=<128 hex digits> or --sig-file=<path>"

	cases := []struct {
		name string
		args []string
		want string
	}{
		{"twice", []string{"now", good, good}, "give the authorization once: --sig=<128 hex digits> or --sig-file=<path>"},
		{"126 hex digits", []string{"now", "--sig=" + strings.Repeat("ee", tfw.OTAAuthSigLen-1)}, wrongLength},
		{"130 hex digits", []string{"now", "--sig=" + strings.Repeat("ee", tfw.OTAAuthSigLen+1)}, wrongLength},
		{"63-byte file", []string{"now", "--sig-file=" + writeSigFile(t, fill(tfw.OTAAuthSigLen-1, 0xEE))}, wrongLength},
		{"65-byte file", []string{"now", "--sig-file=" + writeSigFile(t, fill(tfw.OTAAuthSigLen+1, 0xEE))}, wrongLength},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			_, rest, found, err := takeOTASig(tc.args)
			require.Error(t, err)
			assert.False(t, found)
			assert.Nil(t, rest)
			assert.Equal(t, tc.want, err.Error())
		})
	}

	t.Run("missing file wraps the os error", func(t *testing.T) {
		_, rest, found, err := takeOTASig([]string{"now", missing})
		require.Error(t, err)
		assert.False(t, found)
		assert.Nil(t, rest)
		assert.True(t, strings.HasPrefix(err.Error(), missing+": "), err.Error())
		assert.True(t, errors.Is(err, fs.ErrNotExist), err.Error())
	})
}

// TestNeedOTASigNamesTheVerbAndBothForms: the refusal names the verb and both
// ways to give the authorization, in a text written out here.
func TestNeedOTASigNamesTheVerbAndBothForms(t *testing.T) {
	assert.EqualError(t, needOTASig("ota-confirm"),
		"ota-confirm needs the row key's authorization, sent as OTA_AUTH first: --sig=<128 hex digits> or --sig-file=<path>")
}
