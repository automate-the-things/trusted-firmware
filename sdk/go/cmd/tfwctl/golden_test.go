// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"bytes"
	"crypto/ed25519"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/asn1"
	"errors"
	"flag"
	"fmt"
	"go/ast"
	"go/parser"
	"go/token"
	"go/types"
	"maps"
	"math/big"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"slices"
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

// goldenNoNewline follows, on a line of its own, output whose last line has
// no newline, so a verb that loses its final newline changes its golden.
const goldenNoNewline = `\ no newline at the end of `

// goldenEnd is out as it is, then goldenNoNewline and the stream's name when
// out does not end in a newline.
func goldenEnd(out, stream string) string {
	if strings.HasSuffix(out, "\n") {
		return out
	}
	if out != "" {
		out += "\n"
	}
	return out + goldenNoNewline + stream + "\n"
}

// goldenStreams is what a verb wrote, as its golden holds it: stdout as it
// is, then each line of stderr marked "stderr| ", a carriage return written
// \r, so the two streams stay apart and ota-stage's progress, which redraws
// one line, stays readable. Each stream that lacks a final newline is marked.
func goldenStreams(stdout, errOut string) string {
	s := goldenEnd(stdout, "stdout")
	if errOut == "" {
		return s
	}
	var b strings.Builder
	b.WriteString(s)
	for _, line := range strings.SplitAfter(strings.ReplaceAll(errOut, "\r", `\r`), "\n") {
		if line != "" {
			b.WriteString("stderr| " + line)
		}
	}
	return goldenEnd(b.String(), "stderr")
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
			var errOut bytes.Buffer
			prev := stderr
			stderr = &errOut
			got, err := runVerb(t, bench, asJSON, real...)
			stderr = prev
			if err != nil {
				t.Fatalf("%v (json %v): %v", args, asJSON, err)
			}
			prompt := "$ tfwctl "
			if asJSON {
				prompt += "-json "
			}
			b := files[verb]
			b.WriteString(prompt + strings.Join(args, " ") + "\n")
			b.WriteString(goldenStreams(toGolden.Replace(got), toGolden.Replace(errOut.String())))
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
	names, err := filepath.Glob("*.go")
	if err != nil {
		t.Fatal(err)
	}
	fset := token.NewFileSet()
	var files []*ast.File
	for _, name := range names {
		if strings.HasSuffix(name, "_test.go") {
			continue
		}
		file, err := parser.ParseFile(fset, name, nil, 0)
		if err != nil {
			t.Fatal(err)
		}
		files = append(files, file)
	}
	verbs, err := verbsOf(fset, files)
	if err != nil {
		t.Fatal(err)
	}
	return verbs
}

// verbsOf reads the verbs files dispatch: each case of a `switch cmd` and
// each value compared with flag.Arg(0). A verb may be a string literal or a
// constant of the package that is one (or a sum of such); anything else is
// an error naming its place, so no verb goes unread.
func verbsOf(fset *token.FileSet, files []*ast.File) (map[string]bool, error) {
	consts := map[string]ast.Expr{}
	for _, file := range files {
		for _, decl := range file.Decls {
			d, ok := decl.(*ast.GenDecl)
			if !ok || d.Tok != token.CONST {
				continue
			}
			for _, spec := range d.Specs {
				sp := spec.(*ast.ValueSpec)
				for i, n := range sp.Names {
					if i < len(sp.Values) {
						consts[n.Name] = sp.Values[i]
					}
				}
			}
		}
	}
	var eval func(e ast.Expr, depth int) (string, bool)
	eval = func(e ast.Expr, depth int) (string, bool) {
		switch x := e.(type) {
		case *ast.BasicLit:
			if x.Kind == token.STRING {
				v, err := strconv.Unquote(x.Value)
				return v, err == nil
			}
		case *ast.Ident:
			if v, ok := consts[x.Name]; ok && depth < len(consts) {
				return eval(v, depth+1)
			}
		case *ast.ParenExpr:
			return eval(x.X, depth)
		case *ast.BinaryExpr:
			if x.Op == token.ADD {
				a, okA := eval(x.X, depth)
				b, okB := eval(x.Y, depth)
				return a + b, okA && okB
			}
		}
		return "", false
	}
	verbs := map[string]bool{}
	var problems []string
	verb := func(e ast.Expr) {
		v, ok := eval(e, 0)
		if !ok {
			problems = append(problems, fmt.Sprintf("%s: %s is not a string literal or a string constant of the package",
				fset.Position(e.Pos()), types.ExprString(e)))
			return
		}
		verbs[v] = true
	}
	isArg0 := func(e ast.Expr) bool {
		call, ok := e.(*ast.CallExpr)
		if !ok || len(call.Args) != 1 {
			return false
		}
		sel, ok := call.Fun.(*ast.SelectorExpr)
		if !ok || sel.Sel.Name != "Arg" {
			return false
		}
		if pkg, ok := sel.X.(*ast.Ident); !ok || pkg.Name != "flag" {
			return false
		}
		arg, ok := call.Args[0].(*ast.BasicLit)
		return ok && arg.Value == "0"
	}
	for _, file := range files {
		ast.Inspect(file, func(n ast.Node) bool {
			switch n := n.(type) {
			case *ast.SwitchStmt:
				if tag, ok := n.Tag.(*ast.Ident); !ok || tag.Name != "cmd" {
					return true
				}
				for _, c := range n.Body.List {
					for _, e := range c.(*ast.CaseClause).List {
						verb(e)
					}
				}
			case *ast.BinaryExpr:
				if n.Op != token.EQL {
					return true
				}
				switch {
				case isArg0(n.X):
					verb(n.Y)
				case isArg0(n.Y):
					verb(n.X)
				}
			}
			return true
		})
	}
	if len(problems) > 0 {
		return nil, fmt.Errorf("verbs the dispatch code names that cannot be read:\n%s", strings.Join(problems, "\n"))
	}
	return verbs, nil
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

// usageText is what tfwctl prints for -h, flags included.
func usageText(t *testing.T) string {
	t.Helper()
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
	return stderr.String()
}

// TestGoldenUsage holds the usage text to its golden.
func TestGoldenUsage(t *testing.T) {
	checkGolden(t, "help", goldenEnd(usageText(t), "stderr"))
}

// sharedUsageLines is the lines of the usage text with more than one entry: the
// first one's verb, to the whole syntax of those after it.
var sharedUsageLines = map[string][]string{
	"tone":        {"notone <pin>"},
	"eeprom-read": {"eeprom-write <addr> <hex>"},
	"1wire-reset": {"1wire-write <pin> <hex>", "1wire-read <pin> <count>"},
}

// usageEntries returns the verbs with an entry in the usage text: the first
// word of a line indented by two spaces, and on a shared line that of each
// column that is a listed syntax. Any other column is a description.
func usageEntries(text string) map[string]bool {
	entries := map[string]bool{}
	for _, line := range regexp.MustCompile(`(?m)^  \S.*$`).FindAllString(text, -1) {
		columns := regexp.MustCompile(` {2,}`).Split(line[2:], -1)
		first, _, _ := strings.Cut(columns[0], " ")
		entries[first] = true
		for _, column := range columns[1:] {
			if slices.Contains(sharedUsageLines[first], column) {
				word, _, _ := strings.Cut(column, " ")
				entries[word] = true
			}
		}
	}
	return entries
}

// A word of a description is not an entry, wherever it stands in it.
func TestUsageEntriesReadsNoDescription(t *testing.T) {
	got := usageEntries("commands\n" +
		"  ping [text]        echo text through the device\n" +
		"                     reset is not an entry here\n" +
		"  tone <pin> <hz>                  notone <pin>\n" +
		"  eeprom-read <addr> <count>       eeprom-write is not an entry here\n" +
		"  caps\n")
	want := map[string]bool{"ping": true, "tone": true, "notone": true, "eeprom-read": true, "caps": true}
	if !maps.Equal(got, want) {
		t.Fatalf("entries %v, want %v", got, want)
	}
}

// Every verb tfwctl dispatches has an entry in the usage text. The verbs the
// Ethernet allow-list (src/proto/link_eth.h) answers are the ones it names.
func TestUsageNamesEveryDispatchedVerb(t *testing.T) {
	text := usageText(t)
	verbs := dispatchedVerbs(t)
	if len(verbs) == 0 {
		t.Fatal("read no verb from the dispatch code")
	}
	entries := usageEntries(text)
	for v := range verbs {
		if !entries[v] {
			t.Errorf("%s: dispatched, but the usage text has no entry for it", v)
		}
	}
	for _, v := range []string{"ota-activate [now]", "ota-confirm"} {
		if entry := "\n  " + v + " --sig=<128 hex digits>|--sig-file=<path>\n"; !strings.Contains(text, entry) {
			t.Errorf("the usage text has no entry %q", entry)
		}
	}
	const network = "Over Ethernet the device answers only caps, pin, app, attest, attest-cert, attest-csr, " +
		"ota-stage, ota-status, ota-activate and ota-confirm."
	if !strings.Contains(strings.Join(strings.Fields(text), " "), network) {
		t.Errorf("the usage text does not say %q", network)
	}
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

// A golden holds stderr apart from stdout, and marks a stream that ends
// without a newline: dropping the progress line or the final newline changes
// what is recorded.
func TestGoldenStreamsKeepStderrAndTheFinalNewline(t *testing.T) {
	const out = "state idle\n"
	const progress = "\rota-stage: 128/261 bytes\rota-stage: 261/261 bytes\n"
	got := goldenStreams(out, progress)
	if want := out + `stderr| \rota-stage: 128/261 bytes\rota-stage: 261/261 bytes` + "\n"; got != want {
		t.Fatalf("golden %q, want %q", got, want)
	}
	for name, c := range map[string]struct{ stdout, stderr string }{
		"progress gone":            {out, ""},
		"progress moved to stdout": {out + progress, ""},
		"stdout newline lost":      {strings.TrimSuffix(out, "\n"), progress},
		"stderr newline lost":      {out, strings.TrimSuffix(progress, "\n")},
	} {
		if goldenStreams(c.stdout, c.stderr) == got {
			t.Errorf("%s: the golden did not change", name)
		}
	}
	if goldenEnd("pong", "stdout") == goldenEnd("pong\n", "stdout") {
		t.Error("a lost final newline left the golden the same")
	}
}

// A verb named by a constant is read, and one the reader cannot resolve
// fails rather than going unread.
func TestDispatchedVerbsResolvesConstants(t *testing.T) {
	read := func(src string) (map[string]bool, error) {
		fset := token.NewFileSet()
		f, err := parser.ParseFile(fset, "main.go", src, 0)
		if err != nil {
			t.Fatal(err)
		}
		return verbsOf(fset, []*ast.File{f})
	}
	verbs, err := read(`package main
const verbX = "x"
const (
	prefix   = "y"
	verbPort = "ports2"
	alias    = verbX
)
func run(cmd string) {
	switch cmd {
	case "a", verbX:
	case prefix + "z", alias:
	}
	if flag.Arg(0) == verbPort || "w" == flag.Arg(0) {
	}
}
`)
	if err != nil {
		t.Fatal(err)
	}
	want := []string{"a", "ports2", "w", "x", "yz"}
	var got []string
	for v := range verbs {
		got = append(got, v)
	}
	sort.Strings(got)
	if strings.Join(got, " ") != strings.Join(want, " ") {
		t.Fatalf("verbs %v, want %v", got, want)
	}
	for _, bad := range []string{
		"package main\nfunc run(cmd string) { switch cmd { case strings.ToLower(\"Q\"): } }\n",
		"package main\nfunc run(cmd string) { const local = \"l\"; switch cmd { case local: } }\n",
		"package main\nfunc main() { if flag.Arg(0) == name() {} }\n",
	} {
		if _, err := read(bad); err == nil {
			t.Errorf("a verb that cannot be resolved was skipped without an error:\n%s", bad)
		}
	}
}
