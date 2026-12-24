package tfw

// The exported API of every public package of sdk/go, compared with the
// listing recorded in testdata/api/<package>.txt. A changed function or method
// signature, struct field, interface method, constant or variable type fails
// the test and names the symbol. When a change is meant, rewrite the listings
// and commit them with the change:
//
//	go test . -run TestAPISurface -update-api
//
// The public packages are those scripts/api-doc-check.py reads: every
// directory under sdk/go not under internal/ or testdata/ whose package is
// not main. Every non-test .go file counts, whatever its build constraint, so
// the listing is read from the syntax alone: a type is written as the source
// spells it, and a constant or variable declared without a type is listed
// with the type its value names or, failing that, with its value.

import (
	"flag"
	"fmt"
	"go/ast"
	"go/parser"
	"go/token"
	"go/types"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"testing"
)

var updateAPI = flag.Bool("update-api", false, "rewrite testdata/api/*.txt from the exported API of sdk/go")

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
		if err := os.RemoveAll(apiDir); err != nil {
			t.Fatal(err)
		}
		if err := os.MkdirAll(apiDir, 0o755); err != nil {
			t.Fatal(err)
		}
	}
	for name, lines := range pkgs {
		path := filepath.Join(apiDir, name+".txt")
		got := strings.Join(lines, "\n") + "\n"
		if *updateAPI {
			if err := os.WriteFile(path, []byte(got), 0o644); err != nil {
				t.Fatal(err)
			}
			continue
		}
		want, err := os.ReadFile(path)
		if err != nil {
			t.Errorf("package %s: %v (run with -update-api to record it)", name, err)
			continue
		}
		if changed := apiDiff(string(want), got); len(changed) > 0 {
			t.Errorf("package %s: the exported API differs from %s for %s;\n"+
				"if the change is meant, rerun with -update-api and commit the listing:\n%s",
				name, path, strings.Join(changed, ", "), apiLineDiff(string(want), got))
		}
	}
	if *updateAPI {
		return
	}
	recorded, err := filepath.Glob(filepath.Join(apiDir, "*.txt"))
	if err != nil {
		t.Fatal(err)
	}
	for _, path := range recorded {
		if _, ok := pkgs[strings.TrimSuffix(filepath.Base(path), ".txt")]; !ok {
			t.Errorf("%s lists a package sdk/go no longer has (run with -update-api to drop it)", path)
		}
	}
}

// TestAPISurfaceSeesChanges proves the listing names a changed signature, a
// changed struct field and a changed interface method.
func TestAPISurfaceSeesChanges(t *testing.T) {
	const before = `package p
type S struct { A int; b int; C, D string; *E }
type I interface { M(x int) error; io.Reader }
func F(a int) (int, error) { return 0, nil }
func (s *S) G(ctx Ctx) {}
func (s s2) H() {}
const K uint8 = 1
const ( L = iota; N )
var V = errors.New("v")
`
	cases := map[string]struct{ from, to, symbol string }{
		"signature": {"func F(a int) (int, error)", "func F(a int64) (int, error)", "F"},
		"method":    {"func (s *S) G(ctx Ctx)", "func (s S) G(ctx Ctx)", "S.G"},
		"field":     {"C, D string", "C string; D []byte", "S.D"},
		"interface": {"M(x int) error", "M(x int) (int, error)", "I.M"},
		"constant":  {"const K uint8 = 1", "const K uint16 = 1", "K"},
	}
	base := apiOfSource(t, before)
	for _, want := range []string{"S.A field int", "S.C field string", "S.E embedded *E",
		"S.G method *S func(ctx Ctx)", "I.M method func(x int) error", "I.io.Reader embedded io.Reader",
		"F func(a int) (int, error)", "K const uint8", "L const = iota", "N const = iota", "V var error"} {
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
		src := strings.Replace(before, c.from, c.to, 1)
		if src == before {
			t.Fatalf("%s: %q not in the source", name, c.from)
		}
		changed := apiDiff(base, apiOfSource(t, src))
		if len(changed) != 1 || changed[0] != c.symbol {
			t.Errorf("%s: changed symbols %v, want [%s]", name, changed, c.symbol)
		}
	}
}

func apiOfSource(t *testing.T, src string) string {
	t.Helper()
	f, err := parser.ParseFile(token.NewFileSet(), "p.go", src, parser.SkipObjectResolution)
	if err != nil {
		t.Fatal(err)
	}
	return strings.Join(apiLines([]*ast.File{f}), "\n") + "\n"
}

// apiPackages maps each public package of the tree at root to the sorted
// lines of its exported API.
func apiPackages(root string) (map[string][]string, error) {
	out := map[string][]string{}
	err := filepath.WalkDir(root, func(path string, d os.DirEntry, err error) error {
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
			f, err := parser.ParseFile(fset, file, nil, parser.SkipObjectResolution)
			if err != nil {
				return err
			}
			parsed = append(parsed, f)
		}
		if len(parsed) == 0 || parsed[0].Name.Name == "main" {
			return nil
		}
		name := parsed[0].Name.Name
		if _, dup := out[name]; dup {
			return fmt.Errorf("%s: a second public package named %s", path, name)
		}
		out[name] = apiLines(parsed)
		return nil
	})
	return out, err
}

// apiLines lists the exported API of one package's files, one symbol per
// line, the symbol first, sorted and without positions.
func apiLines(files []*ast.File) []string {
	set := map[string]bool{}
	add := func(format string, args ...any) { set[fmt.Sprintf(format, args...)] = true }
	for _, f := range files {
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
	lines := make([]string, 0, len(set))
	for l := range set {
		lines = append(lines, l)
	}
	sort.Strings(lines)
	return lines
}

func apiGenDecl(d *ast.GenDecl, add func(string, ...any)) {
	var lastType ast.Expr
	var lastValues []ast.Expr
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
				add("%s type%s struct", name, params)
				for _, field := range tt.Fields.List {
					typ := types.ExprString(field.Type)
					if len(field.Names) == 0 {
						if embedded := apiRecvName(field.Type); ast.IsExported(embedded) {
							add("%s.%s embedded %s", name, embedded, typ)
						}
					}
					for _, n := range field.Names {
						if n.IsExported() {
							add("%s.%s field %s", name, n.Name, typ)
						}
					}
				}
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
			kind := d.Tok.String()
			// A const spec with no type and no value repeats the one before it.
			if kind == "const" && sp.Type == nil && len(sp.Values) == 0 {
				sp = &ast.ValueSpec{Names: sp.Names, Type: lastType, Values: lastValues}
			}
			lastType, lastValues = sp.Type, sp.Values
			for i, n := range sp.Names {
				if !n.IsExported() {
					continue
				}
				var value ast.Expr
				if i < len(sp.Values) && len(sp.Values) == len(sp.Names) {
					value = sp.Values[i]
				}
				add("%s %s %s", n.Name, kind, apiValueType(sp.Type, value))
			}
		}
	}
}

// apiValueType is the type of a constant or variable as its declaration
// names it: the declared type, the type its value converts to or builds, or
// "= value" when the syntax names no type.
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
