package main

import (
	"bytes"
	"crypto/ed25519"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/asn1"
	"errors"
	"flag"
	"math/big"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
	"time"

	"github.com/jeremyhahn/trusted-firmware/sdk/go/internal/vectors"
)

// tfwctl's output is a public surface (row #1547, public-surface-stability,
// docs/public-surface-stability/): scripts parse it. These tests hold the usage text
// and every verb's text and JSON output against the bench device to the
// goldens in testdata/, one file per verb. A change to what tfwctl prints
// fails here; when the change is meant, rewrite the goldens with
//
//	go test ./cmd/tfwctl -run TestGolden -update
//
// and commit them with the change. What varies between runs is masked: the
// operator key's temporary path. The alias certificate is fixed (Ed25519
// signs deterministically) so its bytes and length are part of the golden.

var updateGoldens = flag.Bool("update", false, "rewrite the testdata/*.golden files from tfwctl's output")

// goldenKeyPath stands for the operator key's temporary path in a golden.
const goldenKeyPath = "<key.pem>"

// goldenAliasCert is benchAliasCert's shape with a fixed key: an Ed25519
// signature is a function of the key and the message, so the DER is the same
// on every run.
func goldenAliasCert(t *testing.T) []byte {
	t.Helper()
	key := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{0x47}, ed25519.SeedSize))
	val, err := asn1.Marshal(struct{ UCCS []byte }{[]byte(vectors.AppEvWithUccs)})
	if err != nil {
		t.Fatal(err)
	}
	tmpl := &x509.Certificate{
		SerialNumber: big.NewInt(0x40),
		Subject:      pkix.Name{CommonName: "tfw Alias"},
		NotBefore:    time.Date(2020, 1, 1, 0, 0, 0, 0, time.UTC),
		NotAfter:     time.Date(9999, 12, 31, 23, 59, 59, 0, time.UTC),
		ExtraExtensions: []pkix.Extension{
			{Id: asn1.ObjectIdentifier{2, 23, 133, 5, 4, 6}, Critical: true, Value: val},
		},
	}
	der, err := x509.CreateCertificate(nil, tmpl, tmpl, key.Public(), key)
	if err != nil {
		t.Fatal(err)
	}
	return der
}

// goldenVerbs is every verb tfwctl runs against the bench device, in the
// order its golden lists them. goldenKeyPath stands for the operator key.
var goldenVerbs = [][]string{
	{"ping", "hello", "there"},
	{"caps"},
	{"pin", "3"},
	{"pin", "14"},
	{"sys"},
	{"app"},
	{"app-cmd", "0x00"},
	{"reset"},
	{"reset", "boot"},
	{"mode", "3", "in"},
	{"mode", "3", "out"},
	{"mode", "3", "pullup"},
	{"read", "3"},
	{"read", "4"},
	{"write", "3", "1"},
	{"timer", "3", "1", "5s"},
	{"timer-cancel", "3", "apply"},
	{"timer-query", "3"},
	{"timer-query", "0"},
	{"ota-status"},
	{"ota-info", "1"},
	{"ota-activate", otaSig},
	{"ota-activate", otaSig, "now"},
	{"ota-confirm", otaSig},
	{"analog", "3"},
	{"adc-ref", "vcc"},
	{"adc-ref", "external"},
	{"adc-ref", "internal"},
	{"pwm", "3", "128"},
	{"tone", "3", "440"},
	{"notone", "3"},
	{"pulse-in", "3", "1", "50ms"},
	{"pulse-capture", "3", "1", "4", "50ms"},
	{"eeprom-read", "0x10", "2"},
	{"eeprom-write", "0x10", "dead"},
	{"i2c", "0x50", "-", "2"},
	{"spi", "10", "beef"},
	{"i2c-config", "400000"},
	{"spi-config", "0", "1", "lsb"},
	{"spi-config", "3", "0", "msb"},
	{"1wire-reset", "3"},
	{"1wire-reset", "4"},
	{"1wire-write", "3", "cc44"},
	{"1wire-read", "3", "2"},
	{"attest", nonce16},
	{"attest-cert", nonce32},
	{"attest-csr", "--nonce", nonce32},
	{"auth", nonce16, goldenKeyPath},
	{"auth", nonce16, goldenKeyPath, "--", "read", "3"},
}

// checkGolden compares got with testdata/<name>.golden, or rewrites the file
// under -update.
func checkGolden(t *testing.T, name, got string) {
	t.Helper()
	path := filepath.Join("testdata", name+".golden")
	if *updateGoldens {
		if err := os.MkdirAll("testdata", 0o750); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, []byte(got), 0o600); err != nil {
			t.Fatal(err)
		}
		return
	}
	want, err := os.ReadFile(path) // #nosec G304 -- a fixed testdata name
	if err != nil {
		t.Fatalf("%v (run with -update to write it)", err)
	}
	if diff := goldenDiff(string(want), got); diff != "" {
		t.Fatalf("tfwctl's output differs from %s (a public surface: docs/public-surface-stability/); "+
			"if the change is meant, rerun with -update and commit the golden:\n%s", path, diff)
	}
}

// goldenDiff names the first line where want and got differ, or "".
func goldenDiff(want, got string) string {
	if want == got {
		return ""
	}
	w, g := strings.Split(want, "\n"), strings.Split(got, "\n")
	for i := 0; i < max(len(w), len(g)); i++ {
		var wl, gl string
		if i < len(w) {
			wl = w[i]
		}
		if i < len(g) {
			gl = g[i]
		}
		if wl != gl {
			return "line " + strconv.Itoa(i+1) + ":\n  golden: " + wl + "\n  output: " + gl
		}
	}
	return "the files differ only in their line count"
}

// TestGoldenVerbOutput runs each verb against the bench device, text then
// JSON, and compares what tfwctl printed with the verb's golden.
func TestGoldenVerbOutput(t *testing.T) {
	key := writeTestECKey(t)
	cert := goldenAliasCert(t)
	var order []string
	files := map[string]*strings.Builder{}
	for _, args := range goldenVerbs {
		verb := args[0]
		if files[verb] == nil {
			files[verb] = &strings.Builder{}
			order = append(order, verb)
		}
		real := make([]string, len(args))
		for i, a := range args {
			real[i] = strings.ReplaceAll(a, goldenKeyPath, key)
		}
		for _, asJSON := range []bool{false, true} {
			got, err := runVerb(t, &benchDevice{cert: cert}, asJSON, real...)
			if err != nil {
				t.Fatalf("%v (json %v): %v", args, asJSON, err)
			}
			prompt := "$ tfwctl "
			if asJSON {
				prompt += "-json "
			}
			b := files[verb]
			b.WriteString(prompt + strings.Join(args, " ") + "\n")
			b.WriteString(strings.ReplaceAll(got, key, goldenKeyPath))
			if !strings.HasSuffix(got, "\n") {
				b.WriteString("\n")
			}
		}
	}
	for _, verb := range order {
		t.Run(verb, func(t *testing.T) { checkGolden(t, verb, files[verb].String()) })
	}
}

// TestGoldenUsage holds the usage text tfwctl prints for -h, flags included.
func TestGoldenUsage(t *testing.T) {
	cmd := exec.Command(os.Args[0], "-test.run=^$", "--", "-h") // #nosec G204 -- the test binary itself
	cmd.Env = append(os.Environ(), mainEnv+"=1")
	var stdout, stderr bytes.Buffer
	cmd.Stdout, cmd.Stderr = &stdout, &stderr
	err := cmd.Run()
	var exit *exec.ExitError
	if err != nil && !errors.As(err, &exit) {
		t.Fatalf("running tfwctl -h: %v", err)
	}
	if stdout.Len() != 0 {
		t.Fatalf("tfwctl -h wrote %q to stdout, want the usage on stderr only", stdout.String())
	}
	checkGolden(t, "help", stderr.String())
}

// The comparison fails, naming the line, when one line of a golden changes.
func TestGoldenDiffNamesTheChangedLine(t *testing.T) {
	want, err := os.ReadFile(filepath.Join("testdata", "ping.golden"))
	if err != nil {
		t.Fatal(err)
	}
	lines := strings.Split(string(want), "\n")
	lines[1] += " changed"
	diff := goldenDiff(string(want), strings.Join(lines, "\n"))
	if !strings.HasPrefix(diff, "line 2:") {
		t.Fatalf("one changed line: diff %q, want it named as line 2", diff)
	}
	if goldenDiff(string(want), string(want)) != "" {
		t.Fatal("identical output reported as a difference")
	}
	if goldenDiff(string(want), string(want)+"\n") == "" {
		t.Fatal("an extra line was not reported")
	}
}
