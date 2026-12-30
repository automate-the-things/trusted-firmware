// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package tfw

import (
	"bytes"
	"fmt"
	"go/ast"
	gobuild "go/build"
	"go/build/constraint"
	"go/importer"
	"go/parser"
	"go/token"
	"go/types"
	"io"
	"io/fs"
	"maps"
	"os"
	"os/exec"
	"path"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"sync"
	"testing"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

// The SDK holds no private key: a caller signs through a crypto.Signer. These
// tests read every source file under sdk/go, whatever its build tag, and fail
// on the names of the standard library that parse, make or hold one.

const (
	ecdhPath = "crypto/ecdh"
	hpkePath = "crypto/hpke"
)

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
	"crypto/mldsa":    strings.Fields("GenerateKey NewPrivateKey PrivateKey"),
	hpkePath:          strings.Fields("NewDHKEMPrivateKey NewHybridPrivateKey NewMLKEMPrivateKey PrivateKey"),
	"crypto/elliptic": {"GenerateKey"},
	ecdhPath:          {"PrivateKey"},
	"crypto/tls":      {"LoadX509KeyPair", "X509KeyPair"},
}

// keyMethods make a private key from a crypto/ecdh curve or a crypto/hpke KEM.
// What a selector of these names is called on may be declared in another file,
// so go/types resolves it; one it cannot resolve is reported.
var keyMethods = strings.Fields("GenerateKey NewPrivateKey DeriveKeyPair")

// platforms is each GOOS/GOARCH pair the toolchain builds for.
var platforms = sync.OnceValues(func() ([]string, error) {
	out, err := exec.Command("go", "tool", "dist", "list").Output()
	return strings.Fields(string(out)), err
})

// constraints returns the build constraints of a file: its //go:build line, or
// without one its // +build lines.
func constraints(file *ast.File) ([]constraint.Expr, error) {
	var goBuild, plusBuild []constraint.Expr
	for _, group := range file.Comments {
		if group.Pos() > file.Package {
			break
		}
		for _, comment := range group.List {
			isGoBuild := constraint.IsGoBuild(comment.Text)
			if !isGoBuild && !constraint.IsPlusBuild(comment.Text) {
				continue
			}
			expr, err := constraint.Parse(comment.Text)
			if err != nil {
				return nil, err
			}
			if isGoBuild {
				goBuild = append(goBuild, expr)
			} else {
				plusBuild = append(plusBuild, expr)
			}
		}
	}
	if len(goBuild) != 0 {
		return goBuild, nil
	}
	return plusBuild, nil
}

// importsC reports whether a file is a cgo one.
func importsC(file *ast.File) bool {
	return slices.ContainsFunc(file.Imports, func(spec *ast.ImportSpec) bool {
		pkg, err := strconv.Unquote(spec.Path.Value)
		return err == nil && pkg == "C"
	})
}

// tagSets returns the sets of files the go command builds together, by file
// name: one for each platform and choice of the other tags the files name. A
// file no set holds is an error, since nothing would check it.
//
// cgo is one of those tags. A file that imports C names it by that import: the
// go command leaves the file out of a build without cgo, which MatchFile does
// not do.
func tagSets(sources map[string][]byte, files map[string]*ast.File) ([][]string, error) {
	pairs, err := platforms()
	if err != nil {
		return nil, err
	}
	platformTags := map[string]bool{"unix": true}
	for _, pair := range pairs {
		goos, goarch, _ := strings.Cut(pair, "/")
		platformTags[goos], platformTags[goarch] = true, true
	}

	choices := map[string]bool{} // the tags a build may set or leave out
	for _, file := range files {
		if importsC(file) {
			choices["cgo"] = true
		}
		exprs, err := constraints(file)
		if err != nil {
			return nil, err
		}
		for _, expr := range exprs {
			expr.Eval(func(tag string) bool {
				if !platformTags[tag] {
					choices[tag] = true
				}
				return true
			})
		}
	}
	builds := [][]string{nil}
	for _, tag := range slices.Sorted(maps.Keys(choices)) {
		for _, tags := range builds {
			builds = append(builds, append(slices.Clone(tags), tag))
		}
	}

	ctx := gobuild.Default
	ctx.CgoEnabled, ctx.ToolTags = false, nil // cgo and the tool tags are choices too
	ctx.OpenFile = func(name string) (io.ReadCloser, error) {
		return io.NopCloser(bytes.NewReader(sources[name])), nil
	}
	names := slices.Sorted(maps.Keys(sources))
	unbuilt := maps.Clone(sources)
	seen := map[string]bool{}
	var sets [][]string
	for _, pair := range pairs {
		ctx.GOOS, ctx.GOARCH, _ = strings.Cut(pair, "/")
		for _, ctx.BuildTags = range builds {
			cgo := slices.Contains(ctx.BuildTags, "cgo")
			var set []string
			for _, name := range names {
				if !cgo && importsC(files[name]) {
					continue
				}
				match, err := ctx.MatchFile(filepath.Split(name))
				if err != nil {
					return nil, err
				}
				if match {
					set = append(set, name)
					delete(unbuilt, name)
				}
			}
			if key := strings.Join(set, "\n"); !seen[key] {
				seen[key] = true
				sets = append(sets, set)
			}
		}
	}
	if len(unbuilt) != 0 {
		return nil, fmt.Errorf("no build holds %q", slices.Sorted(maps.Keys(unbuilt)))
	}
	return sets, nil
}

// privateKeyUses returns each use of private-key code in the source files of
// one directory, by file name, as "<file>:<line>: <what>".
func privateKeyUses(std types.Importer, sources map[string][]byte) ([]string, error) {
	fset := token.NewFileSet()
	files := map[string]*ast.File{}
	for name, src := range sources {
		file, err := parser.ParseFile(fset, name, src, parser.ParseComments|parser.SkipObjectResolution)
		if err != nil {
			return nil, err
		}
		files[name] = file
	}
	sets, err := tagSets(sources, files)
	if err != nil {
		return nil, err
	}

	var uses []string
	for _, set := range sets {
		var checked []*ast.File
		for _, name := range set {
			checked = append(checked, files[name])
		}
		// Only the standard library is imported, so type errors are expected:
		// what they leave unresolved is reported below.
		info := &types.Info{Uses: map[*ast.Ident]types.Object{}}
		conf := types.Config{Importer: std, FakeImportC: true, Error: func(error) {}}
		_, _ = conf.Check("p", fset, checked, info)

		for _, file := range checked {
			found, err := fileKeyUses(fset, file, info)
			if err != nil {
				return nil, err
			}
			for _, use := range found {
				if !slices.Contains(uses, use) {
					uses = append(uses, use)
				}
			}
		}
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
			// A variable may shadow the import; an unresolved name is taken for it.
			obj := info.Uses[x]
			_, isPkg := obj.(*types.PkgName)
			if pkg := imported[x.Name]; (isPkg || obj == nil) && slices.Contains(privateKeyNames[pkg], sel.Sel.Name) {
				report(sel, pkg+"."+sel.Sel.Name)
				return true
			}
		}
		if !slices.Contains(keyMethods, sel.Sel.Name) {
			return true
		}
		switch obj := info.Uses[sel.Sel]; {
		case obj == nil:
			report(sel, "unresolved ."+sel.Sel.Name)
		case obj.Pkg() != nil && slices.Contains([]string{ecdhPath, hpkePath}, obj.Pkg().Path()):
			report(sel, obj.Pkg().Path()+" ."+sel.Sel.Name)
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
		{"mldsa generate", `"crypto/mldsa"`, `var _, _ = mldsa.GenerateKey(mldsa.MLDSA65())`, []string{"crypto/mldsa.GenerateKey"}},
		{"mldsa seed", `"crypto/mldsa"`, `var _, _ = mldsa.NewPrivateKey(mldsa.MLDSA65(), nil)`, []string{"crypto/mldsa.NewPrivateKey"}},
		{"mldsa type", `"crypto/mldsa"`, `func f(*mldsa.PrivateKey) {}`, []string{"crypto/mldsa.PrivateKey"}},
		{"hpke type", `"crypto/hpke"`, `func f(hpke.PrivateKey) {}`, []string{"crypto/hpke.PrivateKey"}},
		{"hpke from ecdh", `"crypto/hpke"`, `var _, _ = hpke.NewDHKEMPrivateKey(nil)`, []string{"crypto/hpke.NewDHKEMPrivateKey"}},
		{"hpke from mlkem", `"crypto/hpke"`, `var _, _ = hpke.NewMLKEMPrivateKey(nil)`, []string{"crypto/hpke.NewMLKEMPrivateKey"}},
		{"hpke hybrid", `"crypto/hpke"`, `var _, _ = hpke.NewHybridPrivateKey(nil, nil)`, []string{"crypto/hpke.NewHybridPrivateKey"}},
		{"hpke generate", `"crypto/hpke"`, `var _, _ = hpke.MLKEM768().GenerateKey()`, []string{"crypto/hpke .GenerateKey"}},
		{"hpke from bytes", `"crypto/hpke"`, `func f(k hpke.KEM) { k.NewPrivateKey(nil) }`, []string{"crypto/hpke .NewPrivateKey"}},
		{"hpke derive", `"crypto/hpke"`, `func f(k hpke.KEM) { k.DeriveKeyPair(nil) }`, []string{"crypto/hpke .DeriveKeyPair"}},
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
		{"dot import of mldsa", `. "crypto/mldsa"`, ``, []string{`dot import of crypto/mldsa`}},
		{"dot import of hpke", `. "crypto/hpke"`, ``, []string{`dot import of crypto/hpke`}},
		{"dot import of elliptic", `. "crypto/elliptic"`, ``, []string{`dot import of crypto/elliptic`}},
		{"dot import of ecdh", `. "crypto/ecdh"`, ``, []string{`dot import of crypto/ecdh`}},
		{"dot import of tls", `. "crypto/tls"`, ``, []string{`dot import of crypto/tls`}},

		{"comment", `"crypto/ecdsa"`, "// f takes no *ecdsa.PrivateKey.\nfunc f() {}", nil},
		{"a parameter that shadows the import", `"crypto/dsa"`,
			"type key struct{ PrivateKey int }\nfunc f(dsa key) int { return dsa.PrivateKey }\nvar _ dsa.PublicKey", nil},
		{"signer", `"crypto"`, `func f(crypto.Signer) {}`, nil},
		{"public key", `"crypto/ecdsa"`, `func f(*ecdsa.PublicKey) {}`, nil},
		{"random numbers", `"crypto/rand"`, `var _, _ = rand.Read(nil)`, nil},
		{"mldsa public half", `"crypto/mldsa"`, `var _, _ = mldsa.NewPublicKey(mldsa.MLDSA65(), nil)`, nil},
		{"hpke public half", `"crypto/hpke"`, `var _, _ = hpke.NewDHKEMPublicKey(nil)`, nil},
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

// Two files of different builds may declare one name: a harmless declaration
// does not hide the one that makes a private key.
func TestPrivateKeyUsesReadsEachTagSet(t *testing.T) {
	const (
		harmless = "package p\n\ntype gen struct{}\n\nfunc (gen) GenerateKey(any) {}\n\nvar curve gen\n"
		ecdh     = "package p\n\nimport \"crypto/ecdh\"\n\nvar curve = ecdh.P256()\n"
		use      = "package p\n\nfunc f() { curve.GenerateKey(nil) }\n"
	)
	std := importer.Default()
	for _, tc := range []struct {
		name                    string
		harmlessFile, harmlessC string
		ecdhFile, ecdhC         string
	}{
		{"a tag and its absence", "a.go", "//go:build !hw\n\n", "b.go", "//go:build hw\n\n"},
		{"two tags", "a.go", "//go:build one\n\n", "b.go", "//go:build two && !one\n\n"},
		{"unix and the rest", "a.go", "//go:build unix\n\n", "b.go", "//go:build !unix\n\n"},
		{"file names", "a_linux.go", "", "b_windows_arm64.go", ""},
		{"a tag of a +build line", "a.go", "// +build !hw\n\n", "b.go", "// +build hw\n\n"},
		{"the tags of two +build lines", "a.go", "//go:build !linux\n\n", "b.go", "// +build linux,one\n// +build two\n\n"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			got, err := privateKeyUses(std, map[string][]byte{
				tc.harmlessFile: []byte(tc.harmlessC + harmless),
				tc.ecdhFile:     []byte(tc.ecdhC + ecdh),
				"use.go":        []byte(use),
			})
			require.NoError(t, err)
			assert.Contains(t, got, "use.go:3: crypto/ecdh .GenerateKey")
		})
	}

	importC := func(src string) []byte {
		return []byte(strings.Replace(src, "package p\n", "package p\n\nimport \"C\"\n", 1))
	}
	got, err := privateKeyUses(std, map[string][]byte{
		"a.go":   importC(harmless),
		"b.go":   []byte("//go:build !cgo\n\n" + ecdh),
		"use.go": []byte(use),
	})
	require.NoError(t, err)
	assert.Equal(t, []string{"use.go:3: crypto/ecdh .GenerateKey"}, got, "a cgo file is in no build without cgo")

	got, err = privateKeyUses(std, map[string][]byte{"a.go": importC(ecdh), "use.go": []byte(use)})
	require.NoError(t, err)
	assert.Contains(t, got, "use.go:3: crypto/ecdh .GenerateKey", "a cgo file is in a build with cgo")

	_, err = privateKeyUses(std, map[string][]byte{"p.go": []byte("//go:build linux && windows\n\npackage p\n")})
	assert.ErrorContains(t, err, "p.go", "a file no build holds is not a clean one")
}
