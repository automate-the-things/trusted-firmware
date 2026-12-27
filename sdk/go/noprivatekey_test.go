package tfw

import (
	"fmt"
	"go/ast"
	"go/parser"
	"go/token"
	"io/fs"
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
	"crypto/x509":     {"ParsePKCS8PrivateKey", "ParseECPrivateKey", "ParsePKCS1PrivateKey"},
	"crypto/ecdsa":    {"GenerateKey", "ParseRawPrivateKey", "PrivateKey"},
	"crypto/ed25519":  {"GenerateKey", "NewKeyFromSeed", "PrivateKey"},
	"crypto/rsa":      {"GenerateKey", "GenerateMultiPrimeKey", "PrivateKey"},
	"crypto/elliptic": {"GenerateKey"},
	ecdhPath:          {"PrivateKey"},
	"crypto/tls":      {"LoadX509KeyPair", "X509KeyPair"},
}

// ecdhMethods make a private key from a crypto/ecdh curve. The syntax tree
// does not say what a method is called on, so in a file that imports
// crypto/ecdh any selector of these names is reported.
var ecdhMethods = map[string]bool{"GenerateKey": true, "NewPrivateKey": true}

// privateKeyUses returns each use of private-key code in one source file, as
// "<file>:<line>: <what>".
func privateKeyUses(name string, src []byte) ([]string, error) {
	fset := token.NewFileSet()
	file, err := parser.ParseFile(fset, name, src, parser.SkipObjectResolution)
	if err != nil {
		return nil, err
	}
	var uses []string
	report := func(n ast.Node, what string) {
		uses = append(uses, fmt.Sprintf("%s:%d: %s", name, fset.Position(n.Pos()).Line, what))
	}

	imported := map[string]string{} // the name a package has in this file, to its path
	var ecdh bool
	for _, spec := range file.Imports {
		pkg, err := strconv.Unquote(spec.Path.Value)
		if err != nil {
			return nil, err
		}
		if _, listed := privateKeyNames[pkg]; !listed {
			continue
		}
		ecdh = ecdh || pkg == ecdhPath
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
		if ecdh && ecdhMethods[sel.Sel.Name] {
			report(sel, ecdhPath+" ."+sel.Sel.Name)
		}
		return true
	})
	return uses, nil
}

func TestSDKHoldsNoPrivateKey(t *testing.T) {
	var read int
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
		read++
		uses, err := privateKeyUses(name, src)
		if err != nil {
			return err
		}
		assert.Empty(t, uses, "sdk/go holds no private key: take a crypto.Signer")
		return nil
	})
	require.NoError(t, err)
	require.NotZero(t, read, "no Go source found under sdk/go")
}

func TestPrivateKeyUses(t *testing.T) {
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
		{"elliptic generate", `"crypto/elliptic"`, `var _, _, _, _ = elliptic.GenerateKey(nil, nil)`, []string{"crypto/elliptic.GenerateKey"}},
		{"ecdh type", `"crypto/ecdh"`, `var _ *ecdh.PrivateKey`, []string{"crypto/ecdh.PrivateKey"}},
		{"ecdh generate", `"crypto/ecdh"`, `var _, _ = ecdh.P256().GenerateKey(nil)`, []string{"crypto/ecdh .GenerateKey"}},
		{"ecdh from bytes", `"crypto/ecdh"`, `func f(c ecdh.Curve) { c.NewPrivateKey(nil) }`, []string{"crypto/ecdh .NewPrivateKey"}},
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
		{"dot import of elliptic", `. "crypto/elliptic"`, ``, []string{`dot import of crypto/elliptic`}},
		{"dot import of ecdh", `. "crypto/ecdh"`, ``, []string{`dot import of crypto/ecdh`}},
		{"dot import of tls", `. "crypto/tls"`, ``, []string{`dot import of crypto/tls`}},

		{"comment", `"crypto/ecdsa"`, "// f takes no *ecdsa.PrivateKey.\nfunc f() {}", nil},
		{"signer", `"crypto"`, `func f(crypto.Signer) {}`, nil},
		{"public key", `"crypto/ecdsa"`, `func f(*ecdsa.PublicKey) {}`, nil},
		{"random numbers", `"crypto/rand"`, `var _, _ = rand.Read(nil)`, nil},
		{"GenerateKey without ecdh", `"crypto/rand"`, `func f(g gen) { g.GenerateKey(rand.Reader) }`, nil},
	} {
		t.Run(tc.name, func(t *testing.T) {
			src := "package p\n\nimport (\n" + tc.imports + "\n)\n\n" + tc.body + "\n"
			got, err := privateKeyUses("p.go", []byte(src))
			require.NoError(t, err)
			require.Len(t, got, len(tc.want), "%q", got)
			for i, want := range tc.want {
				assert.Regexp(t, `^p\.go:\d+: `, got[i])
				assert.True(t, strings.HasSuffix(got[i], ": "+want), "%q does not report %q", got[i], want)
			}
		})
	}

	_, err := privateKeyUses("p.go", []byte("not Go"))
	assert.Error(t, err, "a file that does not parse is not a clean one")
}
