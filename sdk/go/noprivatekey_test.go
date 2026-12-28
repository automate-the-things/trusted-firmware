package tfw

import (
	"fmt"
	"go/ast"
	"go/importer"
	"go/parser"
	"go/token"
	"go/types"
	"io/fs"
	"maps"
	"os"
	"path"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"testing"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

// The SDK holds no private key: a caller signs through a crypto.Signer. These
// tests read every source file under sdk/go, whatever its build tag, and fail
// on the names of the standard library that parse, make or hold one.

const ecdhPath = "crypto/ecdh"

// privateKeyNames is, per package, the names that parse, make or hold a
// private key. A dot import of any of these packages is reported too.
var privateKeyNames = map[string][]string{
	"crypto/x509":    {"ParsePKCS8PrivateKey", "ParseECPrivateKey", "ParsePKCS1PrivateKey"},
	"crypto/ecdsa":   {"GenerateKey", "ParseRawPrivateKey", "PrivateKey"},
	"crypto/ed25519": {"GenerateKey", "NewKeyFromSeed", "PrivateKey"},
	"crypto/rsa":     {"GenerateKey", "GenerateMultiPrimeKey", "PrivateKey"},
	"crypto/dsa":     {"GenerateKey", "PrivateKey"},
	"crypto/mlkem": strings.Fields("GenerateKey768 NewDecapsulationKey768 DecapsulationKey768 " +
		"GenerateKey1024 NewDecapsulationKey1024 DecapsulationKey1024"),
	"crypto/elliptic": {"GenerateKey"},
	ecdhPath:          {"PrivateKey"},
	"crypto/tls":      {"LoadX509KeyPair", "X509KeyPair"},
}

// ecdhMethods make a private key from a crypto/ecdh curve. What a selector of
// these names is called on may be declared in another file, so go/types
// resolves it; one it cannot resolve is reported.
var ecdhMethods = map[string]bool{"GenerateKey": true, "NewPrivateKey": true}

// privateKeyUses returns each use of private-key code in the source files of
// one directory, by file name, as "<file>:<line>: <what>".
func privateKeyUses(std types.Importer, sources map[string][]byte) ([]string, error) {
	fset := token.NewFileSet()
	var files []*ast.File
	for _, name := range slices.Sorted(maps.Keys(sources)) {
		file, err := parser.ParseFile(fset, name, sources[name], parser.SkipObjectResolution)
		if err != nil {
			return nil, err
		}
		files = append(files, file)
	}

	// The files of every build tag are checked as one package, and only the
	// standard library is imported, so type errors are expected: what they
	// leave unresolved is reported below.
	info := &types.Info{Uses: map[*ast.Ident]types.Object{}}
	conf := types.Config{Importer: std, Error: func(error) {}}
	_, _ = conf.Check("p", fset, files, info)

	var uses []string
	for _, file := range files {
		found, err := fileKeyUses(fset, file, info)
		if err != nil {
			return nil, err
		}
		uses = append(uses, found...)
	}
	return uses, nil
}

func fileKeyUses(fset *token.FileSet, file *ast.File, info *types.Info) ([]string, error) {
	var uses []string
	report := func(n ast.Node, what string) {
		pos := fset.Position(n.Pos())
		uses = append(uses, fmt.Sprintf("%s:%d: %s", pos.Filename, pos.Line, what))
	}

	imported := map[string]string{} // the name a package has in this file, to its path
	for _, spec := range file.Imports {
		pkg, err := strconv.Unquote(spec.Path.Value)
		if err != nil {
			return nil, err
		}
		if _, listed := privateKeyNames[pkg]; !listed {
			continue
		}
		local := path.Base(pkg)
		if spec.Name != nil {
			local = spec.Name.Name
		}
		if local == "." {
			report(spec, "dot import of "+pkg)
			continue
		}
		imported[local] = pkg
	}

	ast.Inspect(file, func(n ast.Node) bool {
		sel, ok := n.(*ast.SelectorExpr)
		if !ok {
			return true
		}
		if x, ok := sel.X.(*ast.Ident); ok {
			if pkg := imported[x.Name]; slices.Contains(privateKeyNames[pkg], sel.Sel.Name) {
				report(sel, pkg+"."+sel.Sel.Name)
				return true
			}
		}
		if !ecdhMethods[sel.Sel.Name] {
			return true
		}
		switch obj := info.Uses[sel.Sel]; {
		case obj == nil:
			report(sel, "unresolved ."+sel.Sel.Name)
		case obj.Pkg() != nil && obj.Pkg().Path() == ecdhPath:
			report(sel, ecdhPath+" ."+sel.Sel.Name)
		}
		return true
	})
	return uses, nil
}

func TestSDKHoldsNoPrivateKey(t *testing.T) {
	dirs := map[string]map[string][]byte{} // the source files of each directory
	err := filepath.WalkDir(".", func(name string, d fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if d.IsDir() || !strings.HasSuffix(name, ".go") || strings.HasSuffix(name, "_test.go") {
			return nil
		}
		src, err := os.ReadFile(name)
		if err != nil {
			return err
		}
		dir := filepath.Dir(name)
		if dirs[dir] == nil {
			dirs[dir] = map[string][]byte{}
		}
		dirs[dir][name] = src
		return nil
	})
	require.NoError(t, err)
	std := importer.Default()
	for dir, sources := range dirs {
		uses, err := privateKeyUses(std, sources)
		require.NoError(t, err, dir)
		assert.Empty(t, uses, "sdk/go holds no private key: take a crypto.Signer")
	}
	require.NotEmpty(t, dirs, "no Go source found under sdk/go")
}

func TestPrivateKeyUses(t *testing.T) {
	std := importer.Default()
	for _, tc := range []struct {
		name, imports, body string
		want                []string // nil: nothing reported
	}{
		{"x509 PKCS #8", `"crypto/x509"`, `var _, _ = x509.ParsePKCS8PrivateKey(nil)`, []string{"crypto/x509.ParsePKCS8PrivateKey"}},
		{"x509 SEC 1", `"crypto/x509"`, `var _, _ = x509.ParseECPrivateKey(nil)`, []string{"crypto/x509.ParseECPrivateKey"}},
		{"x509 PKCS #1", `"crypto/x509"`, `var _, _ = x509.ParsePKCS1PrivateKey(nil)`, []string{"crypto/x509.ParsePKCS1PrivateKey"}},
		{"ecdsa generate", `"crypto/ecdsa"`, `var _, _ = ecdsa.GenerateKey(nil, nil)`, []string{"crypto/ecdsa.GenerateKey"}},
		{"ecdsa raw", `"crypto/ecdsa"`, `var _, _ = ecdsa.ParseRawPrivateKey(nil, nil)`, []string{"crypto/ecdsa.ParseRawPrivateKey"}},
		{"ecdsa type", `"crypto/ecdsa"`, `func f(*ecdsa.PrivateKey) {}`, []string{"crypto/ecdsa.PrivateKey"}},
		{"ed25519 generate", `"crypto/ed25519"`, `var _, _, _ = ed25519.GenerateKey(nil)`, []string{"crypto/ed25519.GenerateKey"}},
		{"ed25519 seed", `"crypto/ed25519"`, `var _ = ed25519.NewKeyFromSeed(nil)`, []string{"crypto/ed25519.NewKeyFromSeed"}},
		{"ed25519 type", `"crypto/ed25519"`, `type s struct{ k ed25519.PrivateKey }`, []string{"crypto/ed25519.PrivateKey"}},
		{"rsa generate", `"crypto/rsa"`, `var _, _ = rsa.GenerateKey(nil, 2048)`, []string{"crypto/rsa.GenerateKey"}},
		{"rsa multi-prime", `"crypto/rsa"`, `var _, _ = rsa.GenerateMultiPrimeKey(nil, 3, 2048)`, []string{"crypto/rsa.GenerateMultiPrimeKey"}},
		{"rsa type", `"crypto/rsa"`, `var _ = k.(*rsa.PrivateKey)`, []string{"crypto/rsa.PrivateKey"}},
		{"dsa generate", `"crypto/dsa"`, `var _ = dsa.GenerateKey(nil, nil)`, []string{"crypto/dsa.GenerateKey"}},
		{"dsa type", `"crypto/dsa"`, `func f(*dsa.PrivateKey) {}`, []string{"crypto/dsa.PrivateKey"}},
		{"mlkem 768 generate", `"crypto/mlkem"`, `var _, _ = mlkem.GenerateKey768()`, []string{"crypto/mlkem.GenerateKey768"}},
		{"mlkem 768 seed", `"crypto/mlkem"`, `var _, _ = mlkem.NewDecapsulationKey768(nil)`, []string{"crypto/mlkem.NewDecapsulationKey768"}},
		{"mlkem 768 type", `"crypto/mlkem"`, `func f(*mlkem.DecapsulationKey768) {}`, []string{"crypto/mlkem.DecapsulationKey768"}},
		{"mlkem 1024 generate", `"crypto/mlkem"`, `var _, _ = mlkem.GenerateKey1024()`, []string{"crypto/mlkem.GenerateKey1024"}},
		{"mlkem 1024 seed", `"crypto/mlkem"`, `var _, _ = mlkem.NewDecapsulationKey1024(nil)`, []string{"crypto/mlkem.NewDecapsulationKey1024"}},
		{"mlkem 1024 type", `"crypto/mlkem"`, `func f(*mlkem.DecapsulationKey1024) {}`, []string{"crypto/mlkem.DecapsulationKey1024"}},
		{"elliptic generate", `"crypto/elliptic"`, `var _, _, _, _ = elliptic.GenerateKey(nil, nil)`, []string{"crypto/elliptic.GenerateKey"}},
		{"ecdh type", `"crypto/ecdh"`, `var _ *ecdh.PrivateKey`, []string{"crypto/ecdh.PrivateKey"}},
		{"ecdh generate", `"crypto/ecdh"`, `var _, _ = ecdh.P256().GenerateKey(nil)`, []string{"crypto/ecdh .GenerateKey"}},
		{"ecdh from bytes", `"crypto/ecdh"`, `func f(c ecdh.Curve) { c.NewPrivateKey(nil) }`, []string{"crypto/ecdh .NewPrivateKey"}},
		{"ecdh generate, a method value", `"crypto/ecdh"`, `func f(c ecdh.Curve) { _ = c.GenerateKey }`, []string{"crypto/ecdh .GenerateKey"}},
		{"ecdh from bytes, a method value", `"crypto/ecdh"`, `func f(c ecdh.Curve) { _ = c.NewPrivateKey }`, []string{"crypto/ecdh .NewPrivateKey"}},
		{"ecdh curve of a public key", `"crypto/ecdsa"`, `func f(k *ecdsa.PublicKey) { e, _ := k.ECDH(); e.Curve().GenerateKey(nil) }`,
			[]string{"crypto/ecdh .GenerateKey"}},
		{"a receiver that does not resolve", `"example.com/curves"`, `var _, _ = curves.New().GenerateKey(nil)`, []string{"unresolved .GenerateKey"}},
		{"tls files", `"crypto/tls"`, `var _, _ = tls.LoadX509KeyPair("", "")`, []string{"crypto/tls.LoadX509KeyPair"}},
		{"tls bytes", `"crypto/tls"`, `var _, _ = tls.X509KeyPair(nil, nil)`, []string{"crypto/tls.X509KeyPair"}},

		{"import alias", `ec "crypto/ecdsa"`, `func f(*ec.PrivateKey) {}`, []string{"crypto/ecdsa.PrivateKey"}},
		{"two uses", `"crypto/rsa"`, `func f(*rsa.PrivateKey) { rsa.GenerateKey(nil, 2048) }`,
			[]string{"crypto/rsa.PrivateKey", "crypto/rsa.GenerateKey"}},
		{"another package's GenerateKey beside ecdh", "\"crypto/ecdh\"\n\"crypto/ecdsa\"",
			`var _, _ = ecdsa.GenerateKey(nil, nil)`, []string{"crypto/ecdsa.GenerateKey"}},
		{"dot import of x509", `. "crypto/x509"`, ``, []string{`dot import of crypto/x509`}},
		{"dot import of ecdsa", `. "crypto/ecdsa"`, `func f(*PrivateKey) {}`, []string{`dot import of crypto/ecdsa`}},
		{"dot import of ed25519", `. "crypto/ed25519"`, ``, []string{`dot import of crypto/ed25519`}},
		{"dot import of rsa", `. "crypto/rsa"`, ``, []string{`dot import of crypto/rsa`}},
		{"dot import of dsa", `. "crypto/dsa"`, ``, []string{`dot import of crypto/dsa`}},
		{"dot import of mlkem", `. "crypto/mlkem"`, ``, []string{`dot import of crypto/mlkem`}},
		{"dot import of elliptic", `. "crypto/elliptic"`, ``, []string{`dot import of crypto/elliptic`}},
		{"dot import of ecdh", `. "crypto/ecdh"`, ``, []string{`dot import of crypto/ecdh`}},
		{"dot import of tls", `. "crypto/tls"`, ``, []string{`dot import of crypto/tls`}},

		{"comment", `"crypto/ecdsa"`, "// f takes no *ecdsa.PrivateKey.\nfunc f() {}", nil},
		{"signer", `"crypto"`, `func f(crypto.Signer) {}`, nil},
		{"public key", `"crypto/ecdsa"`, `func f(*ecdsa.PublicKey) {}`, nil},
		{"random numbers", `"crypto/rand"`, `var _, _ = rand.Read(nil)`, nil},
		{"mlkem public key", `"crypto/mlkem"`, `var _, _ = mlkem.NewEncapsulationKey768(nil)`, nil},
		{"another type's GenerateKey beside ecdh", `"crypto/ecdh"`,
			"type gen struct{ peer *ecdh.PublicKey }\nfunc (gen) GenerateKey() {}\nfunc f(g gen) { g.GenerateKey() }", nil},
	} {
		t.Run(tc.name, func(t *testing.T) {
			src := "package p\n\nimport (\n" + tc.imports + "\n)\n\n" + tc.body + "\n"
			got, err := privateKeyUses(std, map[string][]byte{"p.go": []byte(src)})
			require.NoError(t, err)
			require.Len(t, got, len(tc.want), "%q", got)
			for i, want := range tc.want {
				assert.Regexp(t, `^p\.go:\d+: `, got[i])
				assert.True(t, strings.HasSuffix(got[i], ": "+want), "%q does not report %q", got[i], want)
			}
		})
	}

	got, err := privateKeyUses(std, map[string][]byte{
		"curve.go": []byte("package p\n\nimport \"crypto/ecdh\"\n\nvar curve = ecdh.P256()\n"),
		"use.go":   []byte("package p\n\nfunc f() {\n\tcurve.GenerateKey(nil)\n\tcurve.NewPrivateKey(nil)\n}\n"),
	})
	require.NoError(t, err)
	assert.Equal(t, []string{"use.go:4: crypto/ecdh .GenerateKey", "use.go:5: crypto/ecdh .NewPrivateKey"}, got,
		"a curve declared in one file and used in another")

	_, err = privateKeyUses(std, map[string][]byte{"p.go": []byte("not Go")})
	assert.Error(t, err, "a file that does not parse is not a clean one")
}
