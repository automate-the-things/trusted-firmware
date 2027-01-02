// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package tfw

// The exported API of every public package of sdk/go, compared with the
// listing recorded in testdata/api/. A changed function or method signature,
// struct field or field order, interface method, constant type or value,
// variable type, build constraint or package path fails the test and names
// the symbol. When a change is meant, rewrite the listings and commit them
// with the change:
//
//	go test . -run TestAPISurface -update-api
//
// An update that only adds is written. One that drops or changes a listed
// symbol fails, names the symbols and writes nothing, unless the run says that
// is meant:
//
//	go test . -run TestAPISurface -update-api -allow-api-removal
//
// The public packages are those scripts/api-doc-check.py reads: every
// directory under sdk/go not under internal/ or testdata/ whose package is
// not main. Each is keyed by its directory relative to the module, so a moved
// package fails, and recorded in a file named after that directory. Every
// non-test .go file counts, whatever its build constraint: a symbol from a
// file with a //go:build line or a _GOOS/_GOARCH name carries the constraint
// as a mark, a symbol in every build carries none. Types are written as the
// source spells them. Constants are listed with the type and the value the
// type checker computes, run once per build variant: the exported ones, and
// the unexported ones an exported type, field or signature uses (the N of a
// [N]byte). A constant it cannot evaluate fails the test; no value is guessed.

import (
	"errors"
	"flag"
	"fmt"
	"go/ast"
	gobuild "go/build"
	"go/build/constraint"
	"go/constant"
	"go/importer"
	"go/parser"
	"go/token"
	"go/types"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"testing"
)

var (
	updateAPI       = flag.Bool("update-api", false, "rewrite testdata/api/*.txt from the exported API of sdk/go")
	allowAPIRemoval = flag.Bool("allow-api-removal", false, "with -update-api: record a listed symbol that is gone or changed")
)

const apiDir = "testdata/api"

func TestAPISurface(t *testing.T) {
	pkgs, err := apiPackages(".")
	if err != nil {
		t.Fatal(err)
	}
	if len(pkgs) == 0 {
		t.Fatal("no public package found under sdk/go")
	}
	if *updateAPI {
		updateAPIListings(t, pkgs)
		return
	}
	listed := map[string]bool{}
	for rel, lines := range pkgs {
		path := filepath.Join(apiDir, apiFileName(rel))
		listed[path] = true
		got := apiText(lines)
		want, err := os.ReadFile(path)
		if err != nil {
			t.Errorf("package %s: %v (run with -update-api to record it)", rel, err)
			continue
		}
		if changed := apiDiff(string(want), got); len(changed) > 0 {
			t.Errorf("package %s: the exported API differs from %s for %s;\n"+
				"if the change is meant, rerun with -update-api and commit the listing:\n%s",
				rel, path, strings.Join(changed, ", "), apiLineDiff(string(want), got))
		}
	}
	recorded, err := filepath.Glob(filepath.Join(apiDir, "*.txt"))
	if err != nil {
		t.Fatal(err)
	}
	for _, path := range recorded {
		if !listed[path] {
			t.Errorf("%s lists a package sdk/go no longer has at that path (run with -update-api to drop it)", path)
		}
	}
}

// updateAPIListings rewrites testdata/api/ from pkgs. It writes nothing when
// that drops or changes a listed symbol and -allow-api-removal is not given.
func updateAPIListings(t *testing.T, pkgs map[string][]string) {
	t.Helper()
	paths, err := filepath.Glob(filepath.Join(apiDir, "*.txt"))
	if err != nil {
		t.Fatal(err)
	}
	recorded := map[string]string{}
	for _, path := range paths {
		text, err := os.ReadFile(path)
		if err != nil {
			t.Fatal(err)
		}
		recorded[filepath.Base(path)] = string(text)
	}
	current := map[string]string{}
	for rel, lines := range pkgs {
		current[apiFileName(rel)] = apiText(lines)
	}
	if dropped := apiDropped(recorded, current); len(dropped) > 0 && !*allowAPIRemoval {
		t.Fatalf("the update drops or changes listed symbols, and nothing was written: %s;\n"+
			"if that is meant, rerun with -update-api -allow-api-removal", strings.Join(dropped, ", "))
	}
	if err := os.RemoveAll(apiDir); err != nil {
		t.Fatal(err)
	}
	if err := os.MkdirAll(apiDir, 0o755); err != nil {
		t.Fatal(err)
	}
	for file, text := range current {
		if err := os.WriteFile(filepath.Join(apiDir, file), []byte(text), 0o644); err != nil {
			t.Fatal(err)
		}
	}
}

// TestAPIDropped holds what an update refuses without -allow-api-removal: a
// recorded line that is gone, by its listing and symbol, and no addition.
func TestAPIDropped(t *testing.T) {
	const p = "package p\nF func(a int)\nK const uint8 = 1\n"
	recorded := map[string]string{"p.txt": p}
	cases := map[string]struct {
		recorded, current map[string]string
		want              string
	}{
		"unchanged":       {recorded, map[string]string{"p.txt": p}, ""},
		"symbol added":    {recorded, map[string]string{"p.txt": p + "L const uint8 = 2\n"}, ""},
		"package added":   {recorded, map[string]string{"p.txt": p, "q.txt": "package q\n"}, ""},
		"nothing listed":  {nil, recorded, ""},
		"symbol removed":  {recorded, map[string]string{"p.txt": "package p\nK const uint8 = 1\n"}, "p.txt: F"},
		"symbol changed":  {recorded, map[string]string{"p.txt": "package p\nF func(a int64)\nK const uint8 = 1\n"}, "p.txt: F"},
		"removed, added":  {recorded, map[string]string{"p.txt": "package p\nF func(a int)\nL const uint8 = 1\n"}, "p.txt: K"},
		"package removed": {recorded, nil, "p.txt: F, p.txt: K, p.txt: package"},
		"package moved":   {recorded, map[string]string{"q.txt": p}, "p.txt: F, p.txt: K, p.txt: package"},
	}
	for name, c := range cases {
		if got := strings.Join(apiDropped(c.recorded, c.current), ", "); got != c.want {
			t.Errorf("%s: dropped %q, want %q", name, got, c.want)
		}
	}
}

// TestAPISurfaceSeesChanges proves the listing names each kind of change:
// a signature, a struct field and its place, an interface method, a
// constant's type or value (an unexported one a public type uses included),
// and a symbol gone from one build variant.
func TestAPISurfaceSeesChanges(t *testing.T) {
	before := map[string]string{
		"p.go": `package p
type S struct { A int; b int; C, D string; *E }
type I interface { M(x int) error; io.Reader }
type B struct { X [n]byte }
func F(a int) (int, error) { return 0, nil }
func (s *S) G(ctx Ctx) {}
func (s s2) H() {}
const n = 4
const K uint8 = 1
const ( L = iota; N )
var V = errors.New("v")
`,
		"p_linux.go": "package p\nfunc Only() {}\n",
		"q.go":       "//go:build !linux\n\npackage p\nfunc Only() {}\n",
	}
	cases := map[string]struct{ file, from, to, symbols string }{
		"signature":    {"p.go", "func F(a int) (int, error)", "func F(a int64) (int, error)", "F"},
		"method":       {"p.go", "func (s *S) G(ctx Ctx)", "func (s S) G(ctx Ctx)", "S.G"},
		"field":        {"p.go", "C, D string", "C string; D []byte", "S.D"},
		"interface":    {"p.go", "M(x int) error", "M(x int) (int, error)", "I.M"},
		"const type":   {"p.go", "const K uint8 = 1", "const K uint16 = 1", "K"},
		"const value":  {"p.go", "const K uint8 = 1", "const K uint8 = 2", "K"},
		"array length": {"p.go", "const n = 4", "const n = 5", "n"},
		"iota":         {"p.go", "L = iota; N", "L = iota; _; N", "N"},
		"field order":  {"p.go", "C, D string", "D, C string", "S.C, S.D"},
		"variant":      {"q.go", "func Only() {}", "", "Only"},
	}
	base := apiOfSources(t, before)
	for _, want := range []string{"package p", "S type struct, with unexported fields", "S.A field 0 int",
		"S.C field 2 string", "S.E embedded 4 *E", "B type struct", "B.X field 0 [n]byte",
		"S.G method *S func(ctx Ctx)", "I.M method func(x int) error", "I.io.Reader embedded io.Reader",
		"F func(a int) (int, error)", "n const untyped int = 4", "K const uint8 = 1",
		"L const untyped int = 0", "N const untyped int = 1", "V var error",
		"Only func() [build linux]", "Only func() [build !linux]"} {
		if !strings.Contains(base, want+"\n") {
			t.Errorf("listing has no line %q:\n%s", want, base)
		}
	}
	for _, unexported := range []string{"S.b ", "H "} {
		if strings.Contains(base, unexported) {
			t.Errorf("listing names an unexported symbol %q:\n%s", unexported, base)
		}
	}
	for name, c := range cases {
		srcs := map[string]string{}
		for f, src := range before {
			srcs[f] = src
		}
		srcs[c.file] = strings.Replace(before[c.file], c.from, c.to, 1)
		if srcs[c.file] == before[c.file] {
			t.Fatalf("%s: %q not in %s", name, c.from, c.file)
		}
		changed := apiDiff(base, apiOfSources(t, srcs))
		if strings.Join(changed, ", ") != c.symbols {
			t.Errorf("%s: changed symbols %v, want [%s]", name, changed, c.symbols)
		}
	}
}

// A package is keyed by its path, so one that moves leaves its recorded
// listing behind, and two packages of one name are listed apart.
func TestAPISurfaceKeysPackagesByPath(t *testing.T) {
	root := t.TempDir()
	write := func(rel, src string) {
		t.Helper()
		path := filepath.Join(root, filepath.FromSlash(rel))
		if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, []byte(src), 0o644); err != nil {
			t.Fatal(err)
		}
	}
	write("go.mod", "module example.com/m\n\ngo 1.21\n")
	write("a/p/p.go", "package p\nconst X = 1\n")
	write("b/p/p.go", "package p\nconst Y = 2\n")
	pkgs, err := apiPackages(root)
	if err != nil {
		t.Fatal(err)
	}
	if len(pkgs) != 2 || pkgs["a/p"] == nil || pkgs["b/p"] == nil {
		t.Fatalf("packages %v, want a/p and b/p", pkgs)
	}
	if apiFileName("a/p") == apiFileName("b/p") {
		t.Fatalf("a/p and b/p share the listing %s", apiFileName("a/p"))
	}
	if err := os.Rename(filepath.Join(root, "a"), filepath.Join(root, "c")); err != nil {
		t.Fatal(err)
	}
	moved, err := apiPackages(root)
	if err != nil {
		t.Fatal(err)
	}
	if moved["a/p"] != nil || moved["c/p"] == nil {
		t.Fatalf("after a/p moved to c/p: packages %v", moved)
	}
}

// A constant the type checker cannot evaluate fails the listing.
func TestAPISurfaceRefusesAnUnknownConstant(t *testing.T) {
	fset := token.NewFileSet()
	f, err := parser.ParseFile(fset, "p.go", "package p\nconst K = undefined.Value\n", parser.ParseComments)
	if err != nil {
		t.Fatal(err)
	}
	if _, err := apiLines(fset, []*ast.File{f}, importer.Default()); err == nil {
		t.Fatal("a constant with no value was listed")
	}
}

func apiOfSources(t *testing.T, srcs map[string]string) string {
	t.Helper()
	names := make([]string, 0, len(srcs))
	for name := range srcs {
		names = append(names, name)
	}
	sort.Strings(names)
	fset := token.NewFileSet()
	var files []*ast.File
	for _, name := range names {
		f, err := parser.ParseFile(fset, name, srcs[name], parser.SkipObjectResolution|parser.ParseComments)
		if err != nil {
			t.Fatal(err)
		}
		files = append(files, f)
	}
	lines, err := apiLines(fset, files, importer.Default())
	if err != nil {
		t.Fatal(err)
	}
	return apiText(lines)
}

// apiText is a listing as its file holds it.
func apiText(lines []string) string {
	return strings.Join(lines, "\n") + "\n"
}

// apiFileName is the listing of the package at rel, the directory relative
// to the module: the module's own package is _module, a directory under it
// has each / written __ (a directory named _module is never walked).
func apiFileName(rel string) string {
	if rel == "." {
		return "_module.txt"
	}
	return strings.ReplaceAll(rel, "/", "__") + ".txt"
}

// apiPackages maps the path relative to the module of each public package
// of the module at root to the sorted lines of its exported API.
func apiPackages(root string) (map[string][]string, error) {
	modPath, err := apiModulePath(root)
	if err != nil {
		return nil, err
	}
	imp := &apiImporter{root: root, modPath: modPath, std: importer.Default(), pkgs: map[string]*types.Package{}}
	out := map[string][]string{}
	byFile := map[string]string{}
	err = filepath.WalkDir(root, func(path string, d os.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if !d.IsDir() {
			return nil
		}
		if path != root {
			base := d.Name()
			if base == "internal" || base == "testdata" || strings.HasPrefix(base, ".") || strings.HasPrefix(base, "_") {
				return filepath.SkipDir
			}
		}
		files, err := filepath.Glob(filepath.Join(path, "*.go"))
		if err != nil {
			return err
		}
		fset := token.NewFileSet()
		var parsed []*ast.File
		for _, file := range files {
			if strings.HasSuffix(file, "_test.go") {
				continue
			}
			f, err := parser.ParseFile(fset, file, nil, parser.SkipObjectResolution|parser.ParseComments)
			if err != nil {
				return err
			}
			parsed = append(parsed, f)
		}
		if len(parsed) == 0 || parsed[0].Name.Name == "main" {
			return nil
		}
		rel, err := filepath.Rel(root, path)
		if err != nil {
			return err
		}
		rel = filepath.ToSlash(rel)
		if other, dup := byFile[apiFileName(rel)]; dup {
			return fmt.Errorf("packages %s and %s would share the listing %s", other, rel, apiFileName(rel))
		}
		byFile[apiFileName(rel)] = rel
		lines, err := apiLines(fset, parsed, imp)
		if err != nil {
			return fmt.Errorf("package %s: %w", rel, err)
		}
		out[rel] = lines
		return nil
	})
	return out, err
}

// apiModulePath reads the module path from root/go.mod.
func apiModulePath(root string) (string, error) {
	data, err := os.ReadFile(filepath.Join(root, "go.mod")) // #nosec G304 -- the module's own go.mod
	if err != nil {
		return "", err
	}
	for _, line := range strings.Split(string(data), "\n") {
		if mod, ok := strings.CutPrefix(strings.TrimSpace(line), "module "); ok {
			return strings.Trim(strings.TrimSpace(mod), `"`), nil
		}
	}
	return "", errors.New(filepath.Join(root, "go.mod") + ": no module line")
}

// apiImporter gives the type checker the module's own packages, checked
// from source for this host's build, and every other package from its
// compiled export data. A package that does not resolve leaves its uses
// invalid; a constant that needs one then fails the listing.
type apiImporter struct {
	root, modPath string
	std           types.Importer
	pkgs          map[string]*types.Package
}

func (im *apiImporter) Import(path string) (*types.Package, error) {
	if pkg, ok := im.pkgs[path]; ok {
		return pkg, nil
	}
	rel, inModule := strings.CutPrefix(path, im.modPath+"/")
	if !inModule {
		pkg, err := im.std.Import(path)
		if err != nil {
			return nil, err
		}
		im.pkgs[path] = pkg
		return pkg, nil
	}
	dir := filepath.Join(im.root, filepath.FromSlash(rel))
	entries, err := os.ReadDir(dir)
	if err != nil {
		return nil, err
	}
	fset := token.NewFileSet()
	var files []*ast.File
	for _, e := range entries {
		name := e.Name()
		if e.IsDir() || !strings.HasSuffix(name, ".go") || strings.HasSuffix(name, "_test.go") {
			continue
		}
		if ok, err := gobuild.Default.MatchFile(dir, name); err != nil || !ok {
			if err != nil {
				return nil, err
			}
			continue
		}
		f, err := parser.ParseFile(fset, filepath.Join(dir, name), nil, parser.SkipObjectResolution)
		if err != nil {
			return nil, err
		}
		files = append(files, f)
	}
	conf := types.Config{Importer: im, Error: func(error) {}}
	pkg, _ := conf.Check(path, fset, files, nil)
	im.pkgs[path] = pkg
	return pkg, nil
}

// apiLines lists the exported API of one package's files, one symbol per
// line, the symbol first, sorted and without positions. The first line names
// the package.
func apiLines(fset *token.FileSet, files []*ast.File, imp types.Importer) ([]string, error) {
	set := map[string]bool{"package " + files[0].Name.Name: true}
	marks := map[*ast.File]string{}
	for _, f := range files {
		mark, err := apiBuildMark(fset, f)
		if err != nil {
			return nil, err
		}
		marks[f] = mark
	}
	for _, f := range files {
		add := func(format string, args ...any) { set[fmt.Sprintf(format, args...)+marks[f]] = true }
		for _, decl := range f.Decls {
			switch d := decl.(type) {
			case *ast.FuncDecl:
				if !d.Name.IsExported() {
					continue
				}
				if d.Recv == nil {
					add("%s func%s", d.Name.Name, apiSignature(d.Type))
					continue
				}
				recv := d.Recv.List[0].Type
				if !ast.IsExported(apiRecvName(recv)) {
					continue
				}
				add("%s.%s method %s func%s", apiRecvName(recv), d.Name.Name, types.ExprString(recv), apiSignature(d.Type))
			case *ast.GenDecl:
				apiGenDecl(d, add)
			}
		}
	}
	consts, err := apiConstLines(fset, files, marks, imp)
	if err != nil {
		return nil, err
	}
	for _, l := range consts {
		set[l] = true
	}
	lines := make([]string, 0, len(set))
	for l := range set {
		lines = append(lines, l)
	}
	sort.Strings(lines)
	return lines, nil
}

// The GOOS and GOARCH values a file name's last elements select on, as
// go/build knows them (go/build/syslist.go).
var (
	apiKnownOS = strings.Fields("aix android darwin dragonfly freebsd hurd illumos ios js linux nacl netbsd " +
		"openbsd plan9 solaris wasip1 windows zos")
	apiKnownArch = strings.Fields("386 amd64 amd64p32 arm armbe arm64 arm64be loong64 mips mipsle mips64 " +
		"mips64le mips64p32 mips64p32le ppc ppc64 ppc64le riscv riscv64 s390 s390x sparc sparc64 wasm")
)

// apiBuildMark is " [build <constraint>]" for a file built only under a
// constraint, from its _GOOS/_GOARCH name and its //go:build line, or "".
func apiBuildMark(fset *token.FileSet, f *ast.File) (string, error) {
	in := func(list []string, s string) bool {
		for _, v := range list {
			if v == s {
				return true
			}
		}
		return false
	}
	var parts []string
	name := strings.TrimSuffix(strings.TrimSuffix(filepath.Base(fset.Position(f.Package).Filename), ".go"), "_test")
	if i := strings.Index(name, "_"); i >= 0 {
		l := strings.Split(name[i:], "_")
		n := len(l)
		switch {
		case n >= 3 && in(apiKnownOS, l[n-2]) && in(apiKnownArch, l[n-1]):
			parts = append(parts, l[n-2], l[n-1])
		case in(apiKnownOS, l[n-1]) || in(apiKnownArch, l[n-1]):
			parts = append(parts, l[n-1])
		}
	}
	for _, cg := range f.Comments {
		if cg.Pos() > f.Package {
			break
		}
		for _, c := range cg.List {
			if !constraint.IsGoBuild(c.Text) {
				continue
			}
			x, err := constraint.Parse(c.Text)
			if err != nil {
				return "", fmt.Errorf("%s: %w", fset.Position(c.Pos()), err)
			}
			if len(parts) > 0 {
				parts = append(parts, "("+x.String()+")")
			} else {
				parts = append(parts, x.String())
			}
		}
	}
	if len(parts) == 0 {
		return "", nil
	}
	return " [build " + strings.Join(parts, " && ") + "]", nil
}

// apiConstLines lists each constant the API holds with its type and value:
// every exported constant, and every unexported one an exported type, field
// or signature uses. The type checker runs once per build variant, the
// files without a constraint with each group of files of one mark. A
// constant of a marked file carries its mark; one of an unmarked file
// carries none when every variant gives it the same line, and the variant's
// mark on each line otherwise.
func apiConstLines(fset *token.FileSet, files []*ast.File, marks map[*ast.File]string, imp types.Importer) ([]string, error) {
	var common []*ast.File
	groups := map[string][]*ast.File{}
	markOf := map[string]string{}
	for _, f := range files {
		markOf[fset.Position(f.Package).Filename] = marks[f]
		if marks[f] == "" {
			common = append(common, f)
		} else {
			groups[marks[f]] = append(groups[marks[f]], f)
		}
	}
	variants := []string{""}
	if len(groups) > 0 {
		variants = variants[:0]
		for v := range groups {
			variants = append(variants, v)
		}
		sort.Strings(variants)
	}
	var out []string
	unmarked := map[string]map[string]string{} // constant -> variant -> line
	for _, v := range variants {
		vfiles := append(append([]*ast.File(nil), common...), groups[v]...)
		info := &types.Info{Defs: map[*ast.Ident]types.Object{}, Uses: map[*ast.Ident]types.Object{}}
		var errs []string
		conf := types.Config{Importer: imp, Error: func(err error) { errs = append(errs, err.Error()) }}
		pkg, _ := conf.Check(files[0].Name.Name, fset, vfiles, info)
		qualifier := func(p *types.Package) string {
			if p == pkg {
				return ""
			}
			return p.Name()
		}
		for c := range apiUsedConsts(vfiles, info, pkg) {
			if c.Val().Kind() == constant.Unknown || c.Type() == types.Typ[types.Invalid] {
				return nil, fmt.Errorf("constant %s (%s): the type checker gives it no value, and the listing records no guess; its errors: %s",
					c.Name(), fset.Position(c.Pos()), strings.Join(errs, "; "))
			}
			line := fmt.Sprintf("%s const %s = %s", c.Name(), types.TypeString(c.Type(), qualifier), c.Val().ExactString())
			if mark := markOf[fset.Position(c.Pos()).Filename]; mark != "" {
				out = append(out, line+mark)
				continue
			}
			if unmarked[c.Name()] == nil {
				unmarked[c.Name()] = map[string]string{}
			}
			unmarked[c.Name()][v] = line
		}
	}
	for _, byVariant := range unmarked {
		same := len(byVariant) == len(variants)
		for _, line := range byVariant {
			same = same && line == byVariant[variants[0]]
		}
		for v, line := range byVariant {
			if same {
				out = append(out, line)
				break
			}
			out = append(out, line+v)
		}
	}
	return out, nil
}

// apiUsedConsts is every exported constant of pkg declared in files, and
// every unexported one an exported type, struct field, interface method,
// signature or variable type names.
func apiUsedConsts(files []*ast.File, info *types.Info, pkg *types.Package) map[*types.Const]bool {
	used := map[*types.Const]bool{}
	uses := func(n ast.Node) {
		ast.Inspect(n, func(n ast.Node) bool {
			if id, ok := n.(*ast.Ident); ok {
				if c, ok := info.Uses[id].(*types.Const); ok && c.Pkg() == pkg && c.Parent() == pkg.Scope() {
					used[c] = true
				}
			}
			return true
		})
	}
	for _, f := range files {
		for _, decl := range f.Decls {
			switch d := decl.(type) {
			case *ast.FuncDecl:
				if d.Name.IsExported() && (d.Recv == nil || ast.IsExported(apiRecvName(d.Recv.List[0].Type))) {
					uses(d.Type)
				}
			case *ast.GenDecl:
				for _, spec := range d.Specs {
					switch sp := spec.(type) {
					case *ast.TypeSpec:
						if !sp.Name.IsExported() {
							continue
						}
						if sp.TypeParams != nil {
							uses(sp.TypeParams)
						}
						switch tt := sp.Type.(type) {
						case *ast.StructType:
							for _, field := range tt.Fields.List {
								if (len(field.Names) == 0 && ast.IsExported(apiRecvName(field.Type))) ||
									(len(field.Names) > 0 && field.Names[0].IsExported()) {
									uses(field.Type)
								}
							}
						case *ast.InterfaceType:
							for _, m := range tt.Methods.List {
								if len(m.Names) == 0 || m.Names[0].IsExported() {
									uses(m.Type)
								}
							}
						default:
							uses(sp.Type)
						}
					case *ast.ValueSpec:
						exported := false
						for _, n := range sp.Names {
							if c, ok := info.Defs[n].(*types.Const); ok && n.IsExported() {
								used[c] = true
							}
							exported = exported || n.IsExported()
						}
						if d.Tok == token.VAR && exported && sp.Type != nil {
							uses(sp.Type)
						}
					}
				}
			}
		}
	}
	return used
}

// apiGenDecl lists a declaration's exported types and variables; constants
// are listed by apiConstLines.
func apiGenDecl(d *ast.GenDecl, add func(string, ...any)) {
	for _, spec := range d.Specs {
		switch sp := spec.(type) {
		case *ast.TypeSpec:
			if !sp.Name.IsExported() {
				continue
			}
			name := sp.Name.Name
			params := ""
			if sp.TypeParams != nil {
				params = "[" + apiFields(sp.TypeParams) + "]"
			}
			if sp.Assign.IsValid() {
				add("%s type%s = %s", name, params, types.ExprString(sp.Type))
				continue
			}
			switch tt := sp.Type.(type) {
			case *ast.StructType:
				apiStruct(name, params, tt, add)
			case *ast.InterfaceType:
				add("%s type%s interface", name, params)
				for _, m := range tt.Methods.List {
					if len(m.Names) == 0 {
						typ := types.ExprString(m.Type)
						add("%s.%s embedded %s", name, typ, typ)
						continue
					}
					for _, n := range m.Names {
						if n.IsExported() {
							add("%s.%s method func%s", name, n.Name, apiSignature(m.Type.(*ast.FuncType)))
						}
					}
				}
			default:
				add("%s type%s %s", name, params, types.ExprString(sp.Type))
			}
		case *ast.ValueSpec:
			if d.Tok != token.VAR {
				continue
			}
			for i, n := range sp.Names {
				if !n.IsExported() {
					continue
				}
				var value ast.Expr
				if i < len(sp.Values) && len(sp.Values) == len(sp.Names) {
					value = sp.Values[i]
				}
				add("%s var %s", n.Name, apiValueType(sp.Type, value))
			}
		}
	}
}

// apiStruct lists a struct type and each exported field with its index
// among all the fields, so a reorder changes the listing; a struct with an
// unexported field says so, without the field's name.
func apiStruct(name, params string, st *ast.StructType, add func(string, ...any)) {
	index, hidden := 0, false
	for _, field := range st.Fields.List {
		typ := types.ExprString(field.Type)
		if len(field.Names) == 0 {
			if embedded := apiRecvName(field.Type); ast.IsExported(embedded) {
				add("%s.%s embedded %d %s", name, embedded, index, typ)
			} else {
				hidden = true
			}
			index++
			continue
		}
		for _, n := range field.Names {
			if n.IsExported() {
				add("%s.%s field %d %s", name, n.Name, index, typ)
			} else {
				hidden = true
			}
			index++
		}
	}
	if hidden {
		add("%s type%s struct, with unexported fields", name, params)
	} else {
		add("%s type%s struct", name, params)
	}
}

// apiValueType is the type of a variable as its declaration names it: the
// declared type, the type its value converts to or builds, or "= value"
// when the syntax names no type.
func apiValueType(typ, value ast.Expr) string {
	if typ != nil {
		return types.ExprString(typ)
	}
	switch v := value.(type) {
	case nil:
		return "= ?"
	case *ast.BasicLit:
		return "untyped " + strings.ToLower(v.Kind.String())
	case *ast.CompositeLit:
		if v.Type != nil {
			return types.ExprString(v.Type)
		}
	case *ast.UnaryExpr:
		if lit, ok := v.X.(*ast.CompositeLit); ok && v.Op == token.AND && lit.Type != nil {
			return "*" + types.ExprString(lit.Type)
		}
	case *ast.CallExpr:
		switch fun := types.ExprString(v.Fun); fun {
		case "errors.New", "fmt.Errorf":
			return "error"
		}
	}
	return "= " + types.ExprString(value)
}

// apiSignature is a function type without the func keyword: its type
// parameters, parameters and results.
func apiSignature(ft *ast.FuncType) string {
	s := ""
	if ft.TypeParams != nil {
		s = "[" + apiFields(ft.TypeParams) + "]"
	}
	s += "(" + apiFields(ft.Params) + ")"
	if ft.Results == nil || len(ft.Results.List) == 0 {
		return s
	}
	if len(ft.Results.List) == 1 && len(ft.Results.List[0].Names) == 0 {
		return s + " " + types.ExprString(ft.Results.List[0].Type)
	}
	return s + " (" + apiFields(ft.Results) + ")"
}

func apiFields(fl *ast.FieldList) string {
	if fl == nil {
		return ""
	}
	parts := make([]string, 0, len(fl.List))
	for _, f := range fl.List {
		typ := types.ExprString(f.Type)
		if len(f.Names) == 0 {
			parts = append(parts, typ)
			continue
		}
		names := make([]string, len(f.Names))
		for i, n := range f.Names {
			names[i] = n.Name
		}
		parts = append(parts, strings.Join(names, ", ")+" "+typ)
	}
	return strings.Join(parts, ", ")
}

// apiRecvName is the base type name of a receiver or embedded field:
// T for T, *T, T[K] and pkg.T.
func apiRecvName(e ast.Expr) string {
	for {
		switch x := e.(type) {
		case *ast.StarExpr:
			e = x.X
		case *ast.IndexExpr:
			e = x.X
		case *ast.IndexListExpr:
			e = x.X
		case *ast.SelectorExpr:
			return x.Sel.Name
		case *ast.Ident:
			return x.Name
		default:
			return ""
		}
	}
}

// apiSymbol is the symbol a listing line is about: its first word.
func apiSymbol(line string) string {
	s, _, _ := strings.Cut(line, " ")
	return s
}

// apiDiff names, sorted, each symbol whose lines differ between two listings.
func apiDiff(want, got string) []string {
	w, g := apiSet(want), apiSet(got)
	changed := map[string]bool{}
	for l := range w {
		if !g[l] {
			changed[apiSymbol(l)] = true
		}
	}
	for l := range g {
		if !w[l] {
			changed[apiSymbol(l)] = true
		}
	}
	out := make([]string, 0, len(changed))
	for s := range changed {
		out = append(out, s)
	}
	sort.Strings(out)
	return out
}

// apiLineDiff lists the recorded lines that went (-) and the lines that came (+).
// apiDropped names, sorted, each symbol with a recorded line the current
// listings lack, as "listing: symbol". Both maps go from a listing's file name
// to its text; a listing that is gone drops every symbol it held.
func apiDropped(recorded, current map[string]string) []string {
	dropped := map[string]bool{}
	for file, text := range recorded {
		have := apiSet(current[file])
		for l := range apiSet(text) {
			if !have[l] {
				dropped[file+": "+apiSymbol(l)] = true
			}
		}
	}
	out := make([]string, 0, len(dropped))
	for s := range dropped {
		out = append(out, s)
	}
	sort.Strings(out)
	return out
}

func apiLineDiff(want, got string) string {
	w, g := apiSet(want), apiSet(got)
	var out []string
	for l := range w {
		if !g[l] {
			out = append(out, "- "+l)
		}
	}
	for l := range g {
		if !w[l] {
			out = append(out, "+ "+l)
		}
	}
	sort.Slice(out, func(i, j int) bool {
		if a, b := apiSymbol(out[i][2:]), apiSymbol(out[j][2:]); a != b {
			return a < b
		}
		return out[i] < out[j]
	})
	return strings.Join(out, "\n")
}

func apiSet(listing string) map[string]bool {
	set := map[string]bool{}
	for _, l := range strings.Split(listing, "\n") {
		if l != "" {
			set[l] = true
		}
	}
	return set
}
