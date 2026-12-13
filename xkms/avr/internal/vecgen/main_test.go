// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"bytes"
	"errors"
	"io/fs"
	"os"
	"path/filepath"
	"strings"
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
	// Stale outside files a run that reached them would rewrite: a header
	// with a zero signature and a valid Go mirror with another certificate,
	// so a mirror read that escaped would splice, not fail on the content.
	outside := copyTo(t, dir, headerPath)
	stale, err := replaceDefine(mustRead(t, outside), "TFWV_ALIAS_CERT_SIG", make([]byte, 64))
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(outside, stale, 0o600); err != nil {
		t.Fatal(err)
	}
	outsideM := copyTo(t, dir, mirrorPath)
	staleM := staleMirror(t, mustRead(t, outsideM), 40)
	if err := os.WriteFile(outsideM, staleM, 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(outside, filepath.Join(root, "link.h")); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(outsideM, filepath.Join(root, "link.go")); err != nil {
		t.Fatal(err)
	}
	// A name that is not local is refused by the lexical check itself
	// (errNotUnderRoot), not by os.Root; a local symlink out of the root is
	// refused by os.Root.
	for _, name := range []string{"../uccs_vectors.h", "sub/../../uccs_vectors.h", outside} {
		if err := run(root, name, m); !errors.Is(err, errNotUnderRoot) {
			t.Errorf("%s: run = %v, want errNotUnderRoot", name, err)
		}
	}
	if err := run(root, "link.h", m); !isPathError(err) {
		t.Errorf("link.h: run = %v, want a path error", err)
	}
	for _, name := range []string{"../vectors_test.go", "sub/../../vectors_test.go", outsideM} {
		if err := run(root, h, name); !errors.Is(err, errNotUnderRoot) {
			t.Errorf("mirror %s: run = %v, want errNotUnderRoot", name, err)
		}
	}
	if err := run(root, h, "link.go"); !isPathError(err) {
		t.Errorf("mirror link.go: run = %v, want a path error", err)
	}
	if !bytes.Equal(mustRead(t, outside), stale) {
		t.Error("run rewrote a header outside the root")
	}
	if !bytes.Equal(mustRead(t, outsideM), staleM) {
		t.Error("run rewrote a mirror outside the root")
	}
}

// isPathError: err comes from the path policy (localName or os.Root), not
// from reading or splicing a file's content.
func isPathError(err error) bool {
	if err == nil || strings.Contains(err.Error(), "vecAliasCertHex") {
		return false
	}
	var pe *fs.PathError
	return errors.Is(err, errNotUnderRoot) || errors.As(err, &pe)
}

// staleMirror returns m with an n-byte zero certificate in vecAliasCertHex.
func staleMirror(t *testing.T, m []byte, n int) []byte {
	t.Helper()
	out, err := SpliceMirror(m, &Vectors{Cert: make([]byte, n)})
	if err != nil {
		t.Fatal(err)
	}
	return out
}

// TestRunRefusedMirrorLeavesTheHeader: a mirror the path policy refuses
// fails the run before the first write, so a stale header stays byte for
// byte as it was.
func TestRunRefusedMirrorLeavesTheHeader(t *testing.T) {
	dir := t.TempDir()
	root := filepath.Join(dir, "root")
	if err := os.Mkdir(root, 0o700); err != nil {
		t.Fatal(err)
	}
	hp := copyTo(t, root, headerPath)
	mp := copyTo(t, root, mirrorPath)
	stale, err := replaceDefine(mustRead(t, hp), "TFWV_ALIAS_CERT_SIG", make([]byte, 64))
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(hp, stale, 0o600); err != nil {
		t.Fatal(err)
	}
	// A mirror that is read but cannot be spliced (no vecAliasCertHex)
	// must leave the header as it is too.
	malformed := filepath.Join(root, "malformed_test.go")
	if err := os.WriteFile(malformed, []byte("package avr\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	for _, name := range []string{mp, "../root/" + filepath.Base(mp), "absent.go", filepath.Base(malformed)} {
		if err := run(root, filepath.Base(hp), name); err == nil {
			t.Errorf("mirror %s: run returned nil", name)
		}
		if !bytes.Equal(mustRead(t, hp), stale) {
			t.Fatalf("mirror %s: run rewrote the header", name)
		}
	}
}

// TestRunResolvesASymlinkBeforeDotDot: with link -> fixtures/subdir,
// link/../vectors_test.go is fixtures/vectors_test.go, not the
// vectors_test.go at the root that cleaning the name lexically gives.
func TestRunResolvesASymlinkBeforeDotDot(t *testing.T) {
	root := t.TempDir()
	h := filepath.Base(copyTo(t, root, headerPath))
	if err := os.MkdirAll(filepath.Join(root, "fixtures", "subdir"), 0o700); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(filepath.Join("fixtures", "subdir"), filepath.Join(root, "link")); err != nil {
		t.Fatal(err)
	}
	cur := mustRead(t, mirrorPath)
	nested := filepath.Join(root, "fixtures", "vectors_test.go")
	top := filepath.Join(root, "vectors_test.go")
	staleTop := staleMirror(t, cur, 48)
	if err := os.WriteFile(nested, staleMirror(t, cur, 40), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(top, staleTop, 0o600); err != nil {
		t.Fatal(err)
	}
	if err := run(root, h, "link/../vectors_test.go"); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(mustRead(t, nested), cur) {
		t.Error("run did not rewrite fixtures/vectors_test.go")
	}
	if !bytes.Equal(mustRead(t, top), staleTop) {
		t.Error("run rewrote vectors_test.go at the root")
	}
	// link/../../vectors_test.go is lexically not local, yet os.Root resolves
	// link first and lands on vectors_test.go inside the root: only the
	// lexical check refuses it.
	if err := run(root, h, "link/../../vectors_test.go"); !errors.Is(err, errNotUnderRoot) {
		t.Errorf("mirror link/../../vectors_test.go: run = %v, want errNotUnderRoot", err)
	}
	if err := run(root, "link/../../"+h, "fixtures/vectors_test.go"); !errors.Is(err, errNotUnderRoot) {
		t.Errorf("header link/../../%s: run = %v, want errNotUnderRoot", h, err)
	}
	if !bytes.Equal(mustRead(t, top), staleTop) {
		t.Error("run rewrote vectors_test.go at the root through link/../..")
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

// TestWriteFileRefusesASymlinkOutOfTheRoot writes through a name that is
// local but is a symlink to a file outside the root: os.Root must refuse it
// and leave the target as it was.
func TestWriteFileRefusesASymlinkOutOfTheRoot(t *testing.T) {
	dir := t.TempDir()
	rootDir := filepath.Join(dir, "root")
	if err := os.Mkdir(rootDir, 0o700); err != nil {
		t.Fatal(err)
	}
	target := filepath.Join(dir, "outside.h")
	want := []byte("outside\n")
	if err := os.WriteFile(target, want, 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(target, filepath.Join(rootDir, "link.h")); err != nil {
		t.Fatal(err)
	}
	root, err := os.OpenRoot(rootDir)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = root.Close() })
	if err := writeFile(root, "link.h", []byte("rewritten\n")); !isPathError(err) {
		t.Errorf("writeFile link.h = %v, want a path error", err)
	}
	if got := mustRead(t, target); !bytes.Equal(got, want) {
		t.Errorf("target outside the root is %q, want %q", got, want)
	}
}

func TestReadFileRefusesASymlinkOutOfTheRoot(t *testing.T) {
	dir := t.TempDir()
	rootDir := filepath.Join(dir, "root")
	if err := os.Mkdir(rootDir, 0o700); err != nil {
		t.Fatal(err)
	}
	target := filepath.Join(dir, "outside.h")
	if err := os.WriteFile(target, []byte("outside\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(target, filepath.Join(rootDir, "link.h")); err != nil {
		t.Fatal(err)
	}
	root, err := os.OpenRoot(rootDir)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = root.Close() })
	b, err := readFile(root, "link.h")
	if !isPathError(err) {
		t.Errorf("readFile link.h = %v, want a path error", err)
	}
	if b != nil {
		t.Errorf("readFile link.h returned %q, want no data", b)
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
