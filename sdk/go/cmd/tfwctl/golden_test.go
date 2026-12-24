package main

import (
	"bytes"
	"crypto/ed25519"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/asn1"
	"errors"
	"flag"
	"go/ast"
	"go/parser"
	"go/token"
	"math/big"
	"os"
	"os/exec"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"testing"
	"time"

	"github.com/jeremyhahn/trusted-firmware/sdk/go"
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
// temporary paths of the operator key, the OTA image and the HSM envelope. The alias certificate is fixed (Ed25519
// signs deterministically) so its bytes and length are part of the golden.

var updateGoldens = flag.Bool("update", false, "rewrite the testdata/*.golden files from tfwctl's output")

// The temporary paths of the files a verb reads stand in a golden as these.
const (
	goldenKeyPath      = "<key.pem>"
	goldenImagePath    = "<app.bin>"
	goldenEnvelopePath = "<envelope.cbor>"
)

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
// order its golden lists them. The golden*Path constants stand for the files.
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
	{"ota-stage", goldenImagePath},
	{"ota-stage", "--activate", otaSig, goldenImagePath},
	{"ota-stage", "--activate=now", otaSig, goldenImagePath},
	netcfgSetArgs,
	{"netcfg", "get"},
	netcfgDHCPArgs,
	{"netcfg", "get"},
	{"hsm-heartbeat"},
	{"hsm-report", "ima"},
	{"hsm-verdict", "clear"},
	{"hsm-select", "3"},
	{"hsm-load", goldenEnvelopePath},
	{"hsm-record", "1"},
	{"hsm-records"},
}

// goldenExempt is each verb tfwctl dispatches that has no golden, with the
// reason it cannot run against the bench device.
var goldenExempt = map[string]string{
	"ports": "main answers it before it opens a device: it lists the host's serial ports, which differ per host",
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
	image := writeImage(t, patterned(2*tfw.OTAChunk+5))
	envelope := filepath.Join(t.TempDir(), "envelope.cbor")
	if err := os.WriteFile(envelope, []byte{0xD8, 0x6B}, 0o600); err != nil {
		t.Fatal(err)
	}
	toReal := strings.NewReplacer(goldenKeyPath, key, goldenImagePath, image, goldenEnvelopePath, envelope)
	toGolden := strings.NewReplacer(key, goldenKeyPath, image, goldenImagePath, envelope, goldenEnvelopePath)
	// One EEPROM for every netcfg run, so a get reads back the set before it.
	netEEPROM := &eepromDevice{}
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
			real[i] = toReal.Replace(a)
		}
		for _, asJSON := range []bool{false, true} {
			bench := &benchDevice{cert: cert}
			if verb == "netcfg" {
				bench.eeprom = netEEPROM
			}
			got, err := runVerb(t, bench, asJSON, real...)
			if err != nil {
				t.Fatalf("%v (json %v): %v", args, asJSON, err)
			}
			prompt := "$ tfwctl "
			if asJSON {
				prompt += "-json "
			}
			b := files[verb]
			b.WriteString(prompt + strings.Join(args, " ") + "\n")
			b.WriteString(toGolden.Replace(got))
			if !strings.HasSuffix(got, "\n") {
				b.WriteString("\n")
			}
		}
	}
	for _, verb := range order {
		t.Run(verb, func(t *testing.T) { checkGolden(t, verb, files[verb].String()) })
	}
}

// dispatchedVerbs reads the verbs tfwctl dispatches from its non-test Go files,
// as scripts/cli-doc-check.py does for the CLI page: the string cases of every
// `switch cmd`, and each string main compares flag.Arg(0) against. A nested
// switch on an argument (`in`, `out`, `pullup`) is not on cmd, so it is not a
// verb.
func dispatchedVerbs(t *testing.T) map[string]bool {
	t.Helper()
	files, err := filepath.Glob("*.go")
	if err != nil {
		t.Fatal(err)
	}
	verbs := map[string]bool{}
	str := func(e ast.Expr) (string, bool) {
		lit, ok := e.(*ast.BasicLit)
		if !ok || lit.Kind != token.STRING {
			return "", false
		}
		v, err := strconv.Unquote(lit.Value)
		return v, err == nil
	}
	fset := token.NewFileSet()
	for _, name := range files {
		if strings.HasSuffix(name, "_test.go") {
			continue
		}
		file, err := parser.ParseFile(fset, name, nil, 0)
		if err != nil {
			t.Fatal(err)
		}
		ast.Inspect(file, func(n ast.Node) bool {
			switch n := n.(type) {
			case *ast.SwitchStmt:
				if tag, ok := n.Tag.(*ast.Ident); !ok || tag.Name != "cmd" {
					return true
				}
				for _, c := range n.Body.List {
					for _, e := range c.(*ast.CaseClause).List {
						if v, ok := str(e); ok {
							verbs[v] = true
						}
					}
				}
			case *ast.BinaryExpr:
				call, ok := n.X.(*ast.CallExpr)
				if n.Op != token.EQL || !ok || len(call.Args) != 1 {
					return true
				}
				sel, ok := call.Fun.(*ast.SelectorExpr)
				if !ok || sel.Sel.Name != "Arg" {
					return true
				}
				if pkg, ok := sel.X.(*ast.Ident); !ok || pkg.Name != "flag" {
					return true
				}
				if arg, ok := call.Args[0].(*ast.BasicLit); !ok || arg.Value != "0" {
					return true
				}
				if v, ok := str(n.Y); ok {
					verbs[v] = true
				}
			}
			return true
		})
	}
	return verbs
}

// Every verb tfwctl dispatches has a golden or a named exemption, so a verb
// added without one fails here; an exemption for a verb that is gone or has a
// golden fails too.
func TestGoldenCoversEveryDispatchedVerb(t *testing.T) {
	dispatched := dispatchedVerbs(t)
	if len(dispatched) == 0 {
		t.Fatal("read no verb from the dispatch code")
	}
	recorded := map[string]bool{}
	for _, args := range goldenVerbs {
		recorded[args[0]] = true
	}
	var problems []string
	for v := range dispatched {
		if !recorded[v] && goldenExempt[v] == "" {
			problems = append(problems, v+": dispatched, but has no golden in goldenVerbs and no exemption in goldenExempt")
		}
	}
	for v := range recorded {
		if !dispatched[v] {
			problems = append(problems, v+": has a golden, but tfwctl does not dispatch it")
		}
	}
	for v := range goldenExempt {
		switch {
		case !dispatched[v]:
			problems = append(problems, v+": exempt, but tfwctl does not dispatch it (a stale exemption)")
		case recorded[v]:
			problems = append(problems, v+": exempt, but it has a golden (a stale exemption)")
		}
	}
	sort.Strings(problems)
	if len(problems) != 0 {
		t.Fatalf("goldens and the dispatched verbs disagree:\n%s", strings.Join(problems, "\n"))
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
