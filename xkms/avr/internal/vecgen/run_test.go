// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"bytes"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"flag"
	"os"
	"path/filepath"
	"testing"
)

const (
	headerPath = "../../../../testdata/uccs_vectors.h"
	mirrorPath = "../../vectors_test.go"
)

// copyTo writes src's bytes to a file in dir and returns its path.
func copyTo(t *testing.T, dir, src string) string {
	t.Helper()
	b, err := os.ReadFile(src)
	if err != nil {
		t.Fatal(err)
	}
	p := filepath.Join(dir, filepath.Base(src))
	if err := os.WriteFile(p, b, 0o644); err != nil {
		t.Fatal(err)
	}
	return p
}

func TestRunLeavesCurrentFilesAsTheyAre(t *testing.T) {
	dir := t.TempDir()
	h, m := copyTo(t, dir, headerPath), copyTo(t, dir, mirrorPath)
	if err := run(dir, filepath.Base(h), filepath.Base(m)); err != nil {
		t.Fatal(err)
	}
	for got, want := range map[string]string{h: headerPath, m: mirrorPath} {
		g, _ := os.ReadFile(got)
		w, _ := os.ReadFile(want)
		if !bytes.Equal(g, w) {
			t.Errorf("run rewrote %s", want)
		}
	}
}

func TestMainRewritesTheNamedFiles(t *testing.T) {
	dir := t.TempDir()
	h, m := copyTo(t, dir, headerPath), copyTo(t, dir, mirrorPath)
	// Both files start stale: a zero signature in the header and another
	// certificate in the mirror, so main must write each to match.
	staleH, err := replaceDefine(mustRead(t, h), "TFWV_ALIAS_CERT_SIG", make([]byte, 64))
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(h, staleH, 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(m, staleMirror(t, mustRead(t, m), 40), 0o600); err != nil {
		t.Fatal(err)
	}
	if bytes.Equal(staleH, mustRead(t, headerPath)) {
		t.Fatal("the seeded header is not stale")
	}
	args, fs := os.Args, flag.CommandLine
	t.Cleanup(func() { os.Args, flag.CommandLine = args, fs })
	flag.CommandLine = flag.NewFlagSet("vecgen", flag.ContinueOnError)
	os.Args = []string{"vecgen", "-root", dir, "-header", filepath.Base(h), "-mirror", filepath.Base(m)}
	main()
	if !bytes.Equal(mustRead(t, h), mustRead(t, headerPath)) {
		t.Error("main left the stale header unlike the checked-in header")
	}
	if !bytes.Equal(mustRead(t, m), mustRead(t, mirrorPath)) {
		t.Error("main left the stale mirror unlike the checked-in mirror")
	}
}

func TestRunRefusesWhatItCannotRead(t *testing.T) {
	dir := t.TempDir()
	h := filepath.Base(copyTo(t, dir, headerPath))
	m := filepath.Base(copyTo(t, dir, mirrorPath))
	if err := os.WriteFile(filepath.Join(dir, "empty.h"), nil, 0o600); err != nil {
		t.Fatal(err)
	}
	for name, args := range map[string][3]string{
		"no root":           {filepath.Join(dir, "absent"), h, m},
		"no header":         {dir, "absent.h", m},
		"header w/o values": {dir, "empty.h", m},
		"no mirror":         {dir, h, "absent.go"},
		"mirror w/o cert":   {dir, h, "empty.h"},
	} {
		if err := run(args[0], args[1], args[2]); err == nil {
			t.Errorf("%s: run returned nil", name)
		}
	}
}

func TestCheckRefusesAChainThatIsNotTheElements(t *testing.T) {
	h, err := os.ReadFile(headerPath)
	if err != nil {
		t.Fatal(err)
	}
	v, err := Derive(h)
	if err != nil {
		t.Fatal(err)
	}
	key, err := TestKey()
	if err != nil {
		t.Fatal(err)
	}
	tcb, err := tcbInfo()
	if err != nil {
		t.Fatal(err)
	}
	if err := check(v, key, tcb, v.TBSDigest); err != nil {
		t.Fatalf("the derived vectors: %v", err)
	}

	other, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	garbled := *v
	garbled.CertPad = []byte{0x30, 0x00}
	for name, c := range map[string]func() error{
		"another key":     func() error { return check(v, other, tcb, v.TBSDigest) },
		"another digest":  func() error { return check(v, key, tcb, make([]byte, 32)) },
		"another tcbInfo": func() error { return check(v, key, append(bytes.Clone(tcb), 0), v.TBSDigest) },
		"an unparsable":   func() error { return check(&garbled, key, tcb, v.TBSDigest) },
	} {
		if err := c(); err == nil {
			t.Errorf("%s: check returned nil", name)
		}
	}
}

func TestSpliceRefusesAFileWithoutTheDefines(t *testing.T) {
	h, err := os.ReadFile(headerPath)
	if err != nil {
		t.Fatal(err)
	}
	v, err := Derive(h)
	if err != nil {
		t.Fatal(err)
	}
	if _, err := SpliceHeader([]byte("/* empty */\n"), v); err == nil {
		t.Error("SpliceHeader of a header without the defines returned nil")
	}
	noLen := bytes.ReplaceAll(h, []byte("TFWV_ALIAS_CERT_LEN"), []byte("TFWV_ALIAS_CERT_SIZE"))
	if _, err := SpliceHeader(noLen, v); err == nil {
		t.Error("SpliceHeader of a header without TFWV_ALIAS_CERT_LEN returned nil")
	}
	if _, err := SpliceMirror([]byte("package avr\n"), v); err == nil {
		t.Error("SpliceMirror of a file without the certificate returned nil")
	}
	if _, err := Derive(nil); err == nil {
		t.Error("Derive of an empty header returned nil")
	}
}
