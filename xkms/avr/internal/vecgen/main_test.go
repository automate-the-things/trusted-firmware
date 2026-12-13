// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"bytes"
	"errors"
	"io/fs"
	"os"
	"path/filepath"
	"testing"
)

// TestHeaderIsCurrent fails when testdata/uccs_vectors.h or the Go mirror
// is not, byte for byte, what `make vectors` would write.
func TestHeaderIsCurrent(t *testing.T) {
	h, err := os.ReadFile("../../../../testdata/uccs_vectors.h")
	if err != nil {
		t.Fatal(err)
	}
	v, err := Derive(h)
	if err != nil {
		t.Fatal(err)
	}
	out, err := SpliceHeader(h, v)
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(out, h) {
		t.Error("testdata/uccs_vectors.h is not what vecgen writes: run make vectors")
	}
	m, err := os.ReadFile("../../vectors_test.go")
	if err != nil {
		t.Fatal(err)
	}
	mout, err := SpliceMirror(m, v)
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(mout, m) {
		t.Error("avr/vectors_test.go's vecAliasCertHex is not what vecgen writes: run make vectors")
	}
}

// TestDeriveIsDeterministic: two runs, the same bytes.
func TestDeriveIsDeterministic(t *testing.T) {
	h, err := os.ReadFile("../../../../testdata/uccs_vectors.h")
	if err != nil {
		t.Fatal(err)
	}
	a, err := Derive(h)
	if err != nil {
		t.Fatal(err)
	}
	b, err := Derive(h)
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(a.Cert, b.Cert) || !bytes.Equal(a.V2Cert, b.V2Cert) {
		t.Error("two runs wrote different certificates")
	}
}


// TestRunRefusesANameOutsideTheRoot: -header and -mirror name files under
// -root; a name that leaves it, absolute, through .. or through a symlink,
// is refused and the file outside is left as it is.
func TestRunRefusesANameOutsideTheRoot(t *testing.T) {
	dir := t.TempDir()
	root := filepath.Join(dir, "root")
	if err := os.Mkdir(root, 0o700); err != nil {
		t.Fatal(err)
	}
	h := filepath.Base(copyTo(t, root, headerPath))
	m := filepath.Base(copyTo(t, root, mirrorPath))
	outside := copyTo(t, dir, headerPath)
	// A stale signature: a run that reached the file would rewrite it.
	stale, err := replaceDefine(mustRead(t, outside), "TFWV_ALIAS_CERT_SIG", make([]byte, 64))
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(outside, stale, 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(outside, filepath.Join(root, "link.h")); err != nil {
		t.Fatal(err)
	}
	for _, name := range []string{"../uccs_vectors.h", "sub/../../uccs_vectors.h", outside, "link.h"} {
		if err := run(root, name, m); err == nil {
			t.Errorf("%s: run returned nil", name)
		}
		if err := run(root, h, name); err == nil {
			t.Errorf("mirror %s: run returned nil", name)
		}
	}
	if !bytes.Equal(mustRead(t, outside), stale) {
		t.Error("run rewrote a file outside the root")
	}
}

// TestDerLenRefusesWhatDoesNotFit: a length past two bytes is an error, not
// a truncated length.
func TestDerLenRefusesWhatDoesNotFit(t *testing.T) {
	for n, want := range map[int][]byte{
		0: {0x00}, 0x7F: {0x7F}, 0x80: {0x81, 0x80}, 0xFF: {0x81, 0xFF},
		0x100: {0x82, 0x01, 0x00}, 0xFFFF: {0x82, 0xFF, 0xFF},
	} {
		got, err := derLen(n)
		if err != nil || !bytes.Equal(got, want) {
			t.Errorf("derLen(%#x) = %x, %v; want %x", n, got, err, want)
		}
	}
	for _, n := range []int{-1, 0x10000, 0x10100} {
		if got, err := derLen(n); !errors.Is(err, errTooLong) {
			t.Errorf("derLen(%#x) = %x, %v; want errTooLong", n, got, err)
		}
	}
}

// TestDeriveRefusesClaimsTooLongToEncode: Derive returns the error.
func TestDeriveRefusesClaimsTooLongToEncode(t *testing.T) {
	h, err := replaceDefine(mustRead(t, headerPath), "TFWV_UCCS", make([]byte, 0x10000))
	if err != nil {
		t.Fatal(err)
	}
	if v, err := Derive(h); !errors.Is(err, errTooLong) {
		t.Errorf("Derive = %v, %v; want errTooLong", v, err)
	}
}

// TestWriteFileMode: a file vecgen creates is 0600; one it rewrites keeps
// its mode.
func TestWriteFileMode(t *testing.T) {
	dir := t.TempDir()
	root, err := os.OpenRoot(dir)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = root.Close() })
	if err := os.WriteFile(filepath.Join(dir, "old.h"), nil, 0o640); err != nil {
		t.Fatal(err)
	}
	if err := os.Chmod(filepath.Join(dir, "old.h"), 0o640); err != nil {
		t.Fatal(err)
	}
	for name, want := range map[string]fs.FileMode{"new.h": 0o600, "old.h": 0o640} {
		if err := writeFile(root, name, []byte("x")); err != nil {
			t.Fatal(err)
		}
		fi, err := os.Stat(filepath.Join(dir, name))
		if err != nil {
			t.Fatal(err)
		}
		if fi.Mode().Perm() != want {
			t.Errorf("%s: mode %v, want %v", name, fi.Mode().Perm(), want)
		}
	}
	if err := writeFile(root, "../escape.h", nil); err == nil {
		t.Error("writeFile ../escape.h returned nil")
	}
}

func mustRead(t *testing.T, p string) []byte {
	t.Helper()
	b, err := os.ReadFile(p)
	if err != nil {
		t.Fatal(err)
	}
	return b
}
