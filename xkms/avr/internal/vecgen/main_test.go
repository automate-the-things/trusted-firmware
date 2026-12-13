// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"bytes"
	"os"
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
