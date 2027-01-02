// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package xkms_test

// The exported API of every public package of this module, compared with the
// listing recorded in testdata/api/. An exported name added, removed or
// changed fails the test and is named: a function or method signature, a
// struct field, its order or its tag, a constant's type or value, a variable's
// type, what an alias stands for. When a change is meant, rewrite the listings
// and commit them with the change:
//
//	go test . -run TestAPISurface -update-api
//
// An update that only adds is written. One that drops or changes a listed
// symbol fails, names the symbols and writes nothing, unless the run says that
// is meant:
//
//	go test . -run TestAPISurface -update-api -allow-api-removal
//
// The public packages are the module's own that are not under internal/ and
// not a command. Each is recorded in a file named after its directory. The
// types are the compiler's, read from the export data `go list -export` names,
// so the type of a variable declared by its value alone is recorded too. A
// type of another package is written with that package's import path.

import (
	"bytes"
	"errors"
	"flag"
	"fmt"
	"go/ast"
	"go/importer"
	"go/parser"
	"go/token"
	"go/types"
	"io"
	"io/fs"
	"maps"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
	"strings"
	"testing"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

var (
	updateAPI       = flag.Bool("update-api", false, "rewrite testdata/api/*.txt from the exported API of xkms")
	allowAPIRemoval = flag.Bool("allow-api-removal", false, "with -update-api: record a listed symbol that is gone or changed")
)

const apiDir = "testdata/api"

func TestAPISurface(t *testing.T) {
	exported := map[string][]string{}
	for dir, pkg := range publicPackages(t) {
		exported[apiFile(dir)] = apiListing(pkg)
	}
	recorded := map[string][]string{}
	records := os.DirFS(apiDir)
	entries, err := fs.ReadDir(records, ".")
	if !*updateAPI || !errors.Is(err, fs.ErrNotExist) { // the first update has no record to read
		require.NoError(t, err)
	}
	for _, e := range entries {
		text, err := fs.ReadFile(records, e.Name())
		require.NoError(t, err)
		recorded[e.Name()] = strings.Split(strings.TrimSuffix(string(text), "\n"), "\n")
	}

	if *updateAPI {
		if dropped := apiDropped(recorded, exported); len(dropped) > 0 && !*allowAPIRemoval {
			t.Fatalf("the update drops or changes listed symbols, and nothing was written:\n%s\n"+
				"if that is meant, rerun with -update-api -allow-api-removal", strings.Join(dropped, "\n"))
		}
		require.NoError(t, os.RemoveAll(apiDir))
		require.NoError(t, os.MkdirAll(apiDir, 0o750))
		for file, lines := range exported {
			require.NoError(t, os.WriteFile(filepath.Join(apiDir, file), []byte(strings.Join(lines, "\n")+"\n"), 0o600))
		}
		return
	}

	files := maps.Clone(recorded)
	maps.Copy(files, exported)
	for _, file := range slices.Sorted(maps.Keys(files)) {
		for _, d := range apiDiff(recorded[file], exported[file]) {
			t.Errorf("%s/%s: %s", apiDir, file, d)
		}
	}
	if t.Failed() {
		t.Log("a change that is meant updates the record in the same commit: go test . -run TestAPISurface -update-api")
	}
}

// TestAPISurfaceSeesChanges breaks one fact of a package at a time and expects
// the difference that names it.
func TestAPISurfaceSeesChanges(t *testing.T) {
	const src = `package p

const Limit uint8 = 4

var ErrGone error

func Open(name string) error { return nil }

type Mode = uint8

type Level int

type Set[T comparable] map[T]bool

type base struct{}

func (base) Reset() {}

type Dev struct {
	base
	Name string ` + "`json:\"name\"`" + `
	Slot int
	fd   int
}

func (d *Dev) Close() error { return nil }

func (d Dev) hidden() {}

type secret struct{ Field int }
`
	listing := func(src string) []string {
		fset := token.NewFileSet()
		file, err := parser.ParseFile(fset, "p.go", src, 0)
		require.NoError(t, err)
		pkg, err := (&types.Config{}).Check("example.com/p", fset, []*ast.File{file}, nil)
		require.NoError(t, err)
		return apiListing(pkg)
	}
	was := listing(src)

	for _, tc := range []struct {
		name, old, new string
		diff           []string
	}{
		{"unexported names only", "fd   int", "file int", nil},
		{"unexported method", "hidden()", "covert()", nil},
		{"added", "type secret struct", "type Secret struct", []string{"+ Secret type struct", "+ Secret.Field field 0 int"}},
		{"removed", "var ErrGone error", "", []string{"- ErrGone var error"}},
		{"constant value", "uint8 = 4", "uint8 = 5", []string{"- Limit const uint8 = 4", "+ Limit const uint8 = 5"}},
		{"constant type", "Limit uint8", "Limit uint16", []string{"- Limit const uint8 = 4", "+ Limit const uint16 = 4"}},
		{"function signature", "name string)", "name []byte)", []string{"- Open func(name string) error", "+ Open func(name []byte) error"}},
		{"alias target", "Mode = uint8", "Mode = uint16", []string{"- Mode type = uint8", "+ Mode type = uint16"}},
		{"underlying type", "Level int", "Level uint", []string{"- Level type int", "+ Level type uint"}},
		{"type constraint", "T comparable", "T ~int", []string{"- Set[T comparable] type map[T]bool", "+ Set[T ~int] type map[T]bool"}},
		{"field type", "Slot int", "Slot uint", []string{"- Dev.Slot field 2 int", "+ Dev.Slot field 2 uint"}},
		{"field tag", `json:"name"`, `json:"id"`, []string{`- Dev.Name field 1 string "json:\"name\""`, `+ Dev.Name field 1 string "json:\"id\""`}},
		{"receiver", "(d *Dev) Close", "(d Dev) Close", []string{"- Dev.Close method *Dev func() error", "+ Dev.Close method Dev func() error"}},
		{"promoted method", "func (base) Reset() {}", "", []string{"- Dev.Reset method Dev func()"}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			require.Contains(t, src, tc.old)
			assert.Equal(t, tc.diff, apiDiff(was, listing(strings.Replace(src, tc.old, tc.new, 1))))
		})
	}
}

// TestAPIDropped holds what an update refuses without -allow-api-removal: a
// recorded line that is gone, by its listing, and no addition.
func TestAPIDropped(t *testing.T) {
	const open, limit = "Open func(name string) error", "Limit const uint8 = 4"
	recorded := map[string][]string{"p.txt": {limit, open}}

	for _, tc := range []struct {
		name               string
		recorded, exported map[string][]string
		want               []string
	}{
		{"unchanged", recorded, recorded, nil},
		{"symbol added", recorded, map[string][]string{"p.txt": {limit, "Mode type = uint8", open}}, nil},
		{"package added", recorded, map[string][]string{"p.txt": {limit, open}, "q.txt": {open}}, nil},
		{"nothing listed", nil, recorded, nil},
		{"symbol removed", recorded, map[string][]string{"p.txt": {limit}}, []string{"p.txt: " + open}},
		{"symbol changed", recorded, map[string][]string{"p.txt": {"Limit const uint8 = 5", open}}, []string{"p.txt: " + limit}},
		{"package removed", recorded, nil, []string{"p.txt: " + limit, "p.txt: " + open}},
		{"package moved", recorded, map[string][]string{"q.txt": {limit, open}}, []string{"p.txt: " + limit, "p.txt: " + open}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			assert.Equal(t, tc.want, apiDropped(tc.recorded, tc.exported))
		})
	}
}

// publicPackages is the module's public packages, read from their export data
// and keyed by their directory in the module.
func publicPackages(t *testing.T) map[string]*types.Package {
	t.Helper()
	const format = "{{if .Export}}{{.ImportPath}}\t{{.Export}}\t{{.Name}}" +
		"{{with .Module}}{{if .Main}}\t{{.Path}}{{end}}{{end}}{{end}}"
	var stderr bytes.Buffer
	list := exec.Command("go", "list", "-export", "-deps", "-tags", "codec_json", "-f", format, "./...")
	list.Stderr = &stderr
	out, err := list.Output()
	require.NoError(t, err, "go list: %s", &stderr)

	export := map[string]string{}
	dirs := map[string]string{}
	for line := range strings.Lines(string(out)) {
		f := strings.Split(strings.TrimSpace(line), "\t")
		export[f[0]] = f[1]
		if len(f) < 4 || f[2] == "main" {
			continue
		}
		dir := strings.TrimPrefix(strings.TrimPrefix(f[0], f[3]), "/")
		if !slices.Contains(strings.Split(dir, "/"), "internal") {
			dirs[dir] = f[0]
		}
	}

	gc := importer.ForCompiler(token.NewFileSet(), "gc", func(path string) (io.ReadCloser, error) {
		return os.Open(export[path])
	})
	pkgs := map[string]*types.Package{}
	for dir, path := range dirs {
		pkgs[dir], err = gc.Import(path)
		require.NoError(t, err)
	}
	return pkgs
}

// apiFile is the record of the package in dir, "" for the module's root.
func apiFile(dir string) string {
	if dir == "" {
		return "_module.txt"
	}
	return strings.ReplaceAll(dir, "/", "__") + ".txt"
}

// apiListing is the package's exported API, one fact a line, each line
// starting with the symbol it is about.
func apiListing(pkg *types.Package) []string {
	lines := []string{"package " + pkg.Name()}
	add := func(format string, args ...any) { lines = append(lines, fmt.Sprintf(format, args...)) }
	str := func(typ types.Type) string { return types.TypeString(typ, types.RelativeTo(pkg)) }

	for _, name := range pkg.Scope().Names() {
		obj := pkg.Scope().Lookup(name)
		if !obj.Exported() {
			continue
		}
		switch o := obj.(type) {
		case *types.Const:
			add("%s const %s = %s", name, str(o.Type()), o.Val().ExactString())
		case *types.Var:
			add("%s var %s", name, str(o.Type()))
		case *types.Func:
			add("%s %s", name, str(o.Type()))
		case *types.TypeName:
			if o.IsAlias() {
				add("%s type = %s", name, str(types.Unalias(o.Type())))
				continue
			}
			// The declared type as a string carries its type parameters.
			if s, ok := o.Type().Underlying().(*types.Struct); ok {
				addStruct(add, str, str(o.Type()), name, s)
			} else {
				add("%s type %s", str(o.Type()), str(o.Type().Underlying()))
			}
			addMethods(add, str, name, o.Type())
		}
	}
	return lines
}

// addStruct lists a struct's exported fields, each with its place among all
// the fields, and whether it has unexported ones.
func addStruct(add func(string, ...any), str func(types.Type) string, decl, name string, s *types.Struct) {
	var fields [][]any
	for i := range s.NumFields() {
		f := s.Field(i)
		if !f.Exported() {
			continue
		}
		kind := "field"
		if f.Embedded() {
			kind = "embedded"
		}
		tag := ""
		if s.Tag(i) != "" {
			tag = fmt.Sprintf(" %q", s.Tag(i))
		}
		fields = append(fields, []any{name, f.Name(), kind, i, str(f.Type()), tag})
	}
	unexported := ""
	if len(fields) < s.NumFields() {
		unexported = ", with unexported fields"
	}
	add("%s type struct%s", decl, unexported)
	for _, f := range fields {
		add("%s.%s %s %d %s%s", f...)
	}
}

// addMethods lists the exported methods of a declared type, promoted ones
// included, with the receiver each needs.
func addMethods(add func(string, ...any), str func(types.Type) string, name string, typ types.Type) {
	onValue := types.NewMethodSet(typ)
	onPointer := types.NewMethodSet(types.NewPointer(typ))
	for i := range onPointer.Len() {
		m := onPointer.At(i).Obj()
		if !m.Exported() {
			continue
		}
		recv := "*" + name
		if onValue.Lookup(m.Pkg(), m.Name()) != nil {
			recv = name
		}
		add("%s.%s method %s %s", name, m.Name(), recv, str(m.Type()))
	}
}

// apiDiff is what the listing now differs in from the recorded one: "- " and a
// line only recorded, "+ " and a line only exported now.
func apiDiff(recorded, exported []string) []string {
	var diff []string
	for _, line := range recorded {
		if !slices.Contains(exported, line) {
			diff = append(diff, "- "+line)
		}
	}
	for _, line := range exported {
		if !slices.Contains(recorded, line) {
			diff = append(diff, "+ "+line)
		}
	}
	return diff
}

// apiDropped lists, by listing and in order, each recorded line the exported
// API lacks: a symbol that is gone or changed. Both maps go from a listing's
// file name to its lines; a listing that is gone drops every line it held.
func apiDropped(recorded, exported map[string][]string) []string {
	var dropped []string
	for _, file := range slices.Sorted(maps.Keys(recorded)) {
		for _, line := range recorded[file] {
			if !slices.Contains(exported[file], line) {
				dropped = append(dropped, file+": "+line)
			}
		}
	}
	return dropped
}
