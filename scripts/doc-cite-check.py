#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Every test a document cites by its exact name exists (#1443), and a cited
C test runs (#1567).

A requirement table proves a clause by naming the test that checks it. When
the test is renamed, removed or no longer run, the table keeps citing it and
the clause loses its proof without anyone noticing. This check reads every
backticked exact test name in docs/**/*.md (docs/plans/ and docs/reference/
excepted: plans name tests still to be written, the reference pages are
vendor text).

A cited C test is one a .c or .h file defines, `void test_x(...) {` with its
body, read with comments, the text of string and character literals and
the code of a branch a constant `#if` drops (`#if 0`, `#if (0)`, `#if !1`)
blanked. A definition alone proves nothing: the test counts
only with evidence that it runs. A citation's clause is the part of its
line between `;`, `|` or sentence ends; every C file the clause names
binds every citation in it (`test_x.c`: `test_a`, `test_b`). A named file
that does not exist is a miss. When the clause names test files (C files
with a test or a main, `test_*` files, or files only such sources include,
like a suite's cases.h, even with no test left in them), the citation is
the definitions those files are or include, and a miss when there is none:
it is never resolved by searching elsewhere, so a board's removed test
never falls back to another board's.
A clause naming no test source cites every definition of the name, and
each needs its evidence. Anything ambiguous is no evidence: an #include two
files could satisfy (the build's -I order picks one, never the nearer
directory), a call or a registration two definitions could satisfy. The evidence is:

  - without --ran: a `main` registers it, `RUN_TEST(test_x` or a macro
    that does (`#define RUN_CASE(f) RUN_TEST(f)`, its own or an included
    file's), or calls it, `test_x(` (the simavr boot_harness.c calls its tests directly), in main
    or in a function main reaches by calls (a name only mentioned, its
    address taken, is not followed). A call binds to the calling file's
    function, else the one included file's, else the one non-static C
    definition. A registration binds the same way to the definition its
    translation unit sees: the file's own test, else the one included
    header's, else the one non-static C definition; a static namesake's
    registration never runs another file's test;
  - with --ran: make passes the result file of every test binary the current
    host-test ran (<binary>.out, nested suites such as build/host/boot/
    included); each listed file must be readable and hold a Unity result
    line, `path:line:name:PASS|FAIL|IGNORE` for any C identifier name (a
    suite that ran no test names no source), or the check fails, and a file
    it does not list is never read, so a stale output proves nothing. Unity
    names the file of the main that called UNITY_BEGIN, so a test is
    host-run when a main that registers it (as above) is named by a result
    line, or is a .c whose name is a listed binary's or a $(HOST_DIR)
    binary's a make file names (a suite dropped from host-test's list keeps
    its rule, so it still needs its PASS); it then counts only
    with a PASS line for the name from such a main, which covers a suite
    split across main.c and cases.c. IGNORE does not count; FAIL already
    fails host-test. A test no host-run main registers (an integration,
    Cortex-M or boot harness) needs the evidence of the mode without --ran.

Any other cited name needs one of: a Go `func TestX(` (a method too) or a Go
`var`/`const`/`type TestX` (the SDK's exported test fixtures), a Python
`def test_x(` or unittest `class TestX(`; a file whose basename, without its
extension, is the name (a test binary such as `test_bus`); or a word of a
make rule line or recipe (Makefile, mk/*.mk), or the last part of a build
path a variable lists (`$(HOST_DIR)/test_x`); a comment, or any other word
of an assignment, resolves nothing.

A name is `test_[a-z0-9_]+` or `Test[A-Z][A-Za-z0-9_]*`, alone between
backticks. A name with a glob `*` (`TestDeviceAttest*`) names a prefix family,
not one test, and is out of scope; so is a path (`test_bus.c`) or a subtest
(`TestX/case`).

Each miss prints as `file:line: name: reason` and the check exits 1. There is
no allow-list: a miss is fixed by citing the test that exists and runs, or by
writing and registering the test the clause needs.

Usage: doc-cite-check.py [--root DIR] [--ran RESULT.out]...
"""

import ast
import os
import re
import subprocess
import sys

CITE = re.compile(r"`(test_[a-z0-9_]+|Test[A-Z][A-Za-z0-9_]*)`")
# C sources and headers are the only files read for C definitions; a .py or
# .md file holding C text proves nothing (#1567).
C_EXTS = {".c", ".h"}
# C: [static] void test_x(...) {, a definition with its body.
C_DEF = re.compile(r"(\bstatic\s+(?:inline\s+)?)?\bvoid\s+(test_[a-z0-9_]+)\s*\([^;{}]*\)\s*\{")
# The last `name(...)` before a top-level `{`: the function it opens.
FUNC_HEAD = re.compile(r"\b([A-Za-z_]\w*)\s*\((?:[^()]|\([^()]*\))*\)\s*$")
# A comment, or a string or character literal (an unterminated one ends at
# its line).
# A call: `name(`, not a keyword's parenthesis (if, while, ...); a name
# that is only mentioned (its address taken, a table entry) is not a call.
CALL = re.compile(r"\b(?!(?:if|while|for|switch|return|sizeof)\b)([A-Za-z_]\w*)\s*\(")
C_TOKEN = re.compile(r'//[^\n]*|/\*.*?(?:\*/|\Z)|"(?:\\.|[^"\\\n])*"?|\'(?:\\.|[^\'\\\n])*\'?', re.S)
CLAUSE_END = re.compile(r"[;|]|\.\s")
PP_COND = re.compile(r"^\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)$")
# An #if condition the check evaluates: integer literals and operators only.
PP_CONST = re.compile(r"^[\s()!~0-9a-fA-FxXuUlL&|=<>+\-*/%^]+$")
PP_NUM_SUFFIX = re.compile(r"\b((?:0[xX][0-9a-fA-F]+)|[0-9]+)[uUlL]+\b")
PP_NODES = (ast.Expression, ast.BoolOp, ast.UnaryOp, ast.BinOp, ast.Compare, ast.Constant,
            ast.And, ast.Or, ast.Not, ast.Invert, ast.UAdd, ast.USub, ast.Add, ast.Sub,
            ast.Mult, ast.FloorDiv, ast.Div, ast.Mod, ast.LShift, ast.RShift, ast.BitAnd,
            ast.BitOr, ast.BitXor, ast.Eq, ast.NotEq, ast.Lt, ast.LtE, ast.Gt, ast.GtE)
INCLUDE_LINE = re.compile(r"[ \t]*#[ \t]*include\b")
# A C file a citing line names: `test/unit/test_x.c`, `cases.h`.
C_PATH = re.compile(r"(?<![\w./-])([\w./-]+\.[ch])(?![\w.])")
# A function-like macro: #define NAME(params) body (continued lines too).
C_MACRO = re.compile(r"^[ \t]*#[ \t]*define[ \t]+([A-Za-z_]\w*)\(([^()]*)\)((?:\\\n|[^\n])*)", re.M)
C_INCLUDE = re.compile(r'^\s*#\s*include\s*["<]([^">]+)[">]', re.M)
# Unity: file:line:test_x:PASS  (FAIL and IGNORE may carry a message).
# Unity names a test with any C identifier (emit_alias_cert), not only the
# narrower citation pattern; an execution time may follow ("PASS (0 ms)").
UNITY_RESULT = re.compile(r"^(.+?):[0-9]+:([A-Za-z_]\w*):(PASS|FAIL|IGNORE)\b", re.M)
DEFS = (
    # Go: func TestX(  or  func (s *S) TestX(
    re.compile(r"\bfunc\s+(?:\([^)]*\)\s*)?(Test[A-Za-z0-9_]*)\s*\("),
    # Go: var/const/type TestX, a test fixture the SDK exports (TestFWHash)
    re.compile(r"\b(?:var|const|type)\s+(Test[A-Za-z0-9_]*)\b"),
    # Python: def test_x(
    re.compile(r"\bdef\s+(test_[a-z0-9_]+)\s*\("),
    # Python: class TestX(  (a unittest case class)
    re.compile(r"\bclass\s+(Test[A-Za-z0-9_]*)\s*[(:]"),
)
SOURCE_EXTS = {".go", ".py"}
WORD = re.compile(r"[A-Za-z0-9_]+")
# make: NAME =, :=, ::=, :::=, +=, ?=, != (with override/export), not a rule.
MAKE_ASSIGN = re.compile(r"^\s*(?:(?:override|export|private)\s+)*[^:#=\s]+\s*(?::{1,3}|[+?!])?=")
# A host-test binary a make file builds or lists: $(HOST_DIR)/test_x.
HOST_BIN = re.compile(r"\$\(HOST_DIR\)/([A-Za-z0-9_-]+)(?![\w./%-])")
MAKE_PATH = re.compile(r"/([A-Za-z0-9_]+)(?![A-Za-z0-9_./-])")
EXCLUDED_DOC_DIRS = ("docs/plans/", "docs/reference/")
SKIP_WALK = {".git", "build", "node_modules"}


def tree_files(root):
    """Tracked files when root is a git work tree, else every file under it."""
    try:
        out = subprocess.run(["git", "-C", root, "ls-files", "-z"],
                             capture_output=True, check=True).stdout
        files = [f for f in out.decode("utf-8", "replace").split("\0") if f]
        if files:
            return files
    except (OSError, subprocess.CalledProcessError):
        pass
    files = []
    for d, dirs, names in os.walk(root):
        dirs[:] = [x for x in dirs if x not in SKIP_WALK]
        for n in names:
            files.append(os.path.relpath(os.path.join(d, n), root).replace(os.sep, "/"))
    return files


def is_make_file(rel):
    return rel == "Makefile" or (rel.startswith("mk/") and rel.endswith(".mk"))


def read(root, rel):
    try:
        with open(os.path.join(root, rel), encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def strip_c(text):
    """text with every C comment and the contents of every string and
    character literal blanked (newlines kept, an #include's path kept), and
    every branch of `#if 0` (or the `#else` of `#if 1`) dropped, so neither
    a diagnostic's text nor disabled code supplies a call, a registration or
    a brace."""
    def blank(m):
        tok = m.group(0)
        nl = "\n" * tok.count("\n")
        if tok.startswith("/"):
            return " " + nl if tok.startswith("/*") else ""
        if tok[0] == '"' and INCLUDE_LINE.match(text, text.rfind("\n", 0, m.start()) + 1):
            return tok
        return tok[0] * 2 + nl
    return drop_disabled(C_TOKEN.sub(blank, text))


def pp_const(cond):
    """"0" or "1" when an #if condition is a constant expression of integer
    literals (`0`, `(0)`, `!1`, `0 && X`... not: a macro or defined() makes
    it unknown), else None."""
    if not PP_CONST.match(cond):
        return None
    expr = re.sub(r"\b0([0-7]+)\b", r"0o\1", PP_NUM_SUFFIX.sub(r"\1", cond))
    expr = expr.replace("&&", " and ").replace("||", " or ").replace("/", "//")
    expr = re.sub(r"!(?!=)", " not ", expr)
    try:
        tree = ast.parse(expr.strip(), mode="eval")
    except SyntaxError:
        return None
    if not all(isinstance(n, PP_NODES) for n in ast.walk(tree)):
        return None
    try:
        value = eval(compile(tree, "<if>", "eval"), {"__builtins__": {}})
    except (ArithmeticError, ValueError, TypeError):
        return None
    return "1" if value else "0"


def drop_disabled(code):
    """code without the lines of a branch the preprocessor never keeps:
    `#if 0`, the `#else`/`#elif` after a taken `#if 1`. A condition on a
    macro keeps every branch (the check does not know the build's flags)."""
    out, stack = [], []     # stack: [state, taken, maybe]; state on|off|any
    for line in code.split("\n"):
        m = PP_COND.match(line)
        if m:
            word, cond = m.group(1), m.group(2).strip()
            const = pp_const(cond) if word in ("if", "elif") else None
            if word in ("if", "ifdef", "ifndef"):
                state = {"0": "off", "1": "on"}.get(const, "any")
                stack.append([state, state == "on", state == "any"])
            elif stack and word == "elif":
                f = stack[-1]
                f[0] = "off" if f[1] else {"0": "off", "1": "on"}.get(const, "any")
                f[1] = f[1] or f[0] == "on"
                f[2] = f[2] or f[0] == "any"
            elif stack and word == "else":
                f = stack[-1]
                f[0] = "off" if f[1] else ("any" if f[2] else "on")
            elif stack and word == "endif":
                stack.pop()
            out.append("")
            continue
        out.append("" if any(f[0] == "off" for f in stack) else line)
    return "\n".join(out)


def functions(code):
    """[(name, body, static)] for every top-level function definition in C
    code stripped by strip_c."""
    found, depth, start, head_end = [], 0, 0, 0
    for i, ch in enumerate(code):
        if ch == "{":
            if depth == 0:
                head_end = i
            depth += 1
        elif ch == "}" and depth:
            depth -= 1
            if depth == 0:
                m = FUNC_HEAD.search(code, start, head_end)
                if m:
                    static = re.search(r"\bstatic\b", code[start:m.start()]) is not None
                    found.append((m.group(1), code[head_end + 1:i], static))
                start = i + 1
        elif ch == ";" and depth == 0:
            start = i + 1
    return found


def macro_args(text, macro, index):
    """The plain names every use of macro in text passes at index (nested
    parentheses kept together, commas inside them not splitting)."""
    found = set()
    for m in re.finditer(r"\b%s\s*\(" % re.escape(macro), text):
        depth, args, cur = 0, [], []
        for ch in text[m.end():]:
            if ch == "(":
                depth += 1
            elif ch == ")" and depth == 0:
                args.append("".join(cur).strip())
                break
            elif ch == ")":
                depth -= 1
            elif ch == "," and depth == 0:
                args.append("".join(cur).strip())
                cur = []
                continue
            cur.append(ch)
        if index < len(args) and re.fullmatch(r"[A-Za-z_]\w*", args[index]):
            found.add(args[index])
    return found


def make_words(text):
    """The words of a makefile's rule lines and recipes, without comments
    or variable assignments."""
    words = set()
    for line in re.sub(r"\\\n", " ", text).splitlines():
        line = re.split(r"(?<!\\)#", line, maxsplit=1)[0]
        if line.startswith("\t"):
            words.update(WORD.findall(line))
        elif ":" in line and not MAKE_ASSIGN.match(line):
            words.update(WORD.findall(line))
        else:
            # A build product a variable lists, $(HOST_DIR)/test_x, which a
            # pattern rule makes: the path's last part, not every word.
            words.update(MAKE_PATH.findall(line))
    return words


class CTree:
    """Every C file's stripped text, its test definitions, its functions
    and the files it includes, and which registrations each `main` reaches.
    Anything ambiguous (an include two files tie for, a call two files
    define) resolves to nothing: no evidence, never a guess."""

    def __init__(self, root, files):
        self.code = {}
        self.defs = {}      # name -> {file: static}
        self.funcs = {}     # file -> {function: [body]}
        self.statics = {}   # file -> {static function}
        self.by_base = {}   # basename -> [file]
        self.where = {}     # function -> {file}
        self.macros = {}    # file -> [(macro, [param], body)]
        for rel in files:
            if os.path.splitext(rel)[1] in C_EXTS:
                code = strip_c(read(root, rel))
                self.code[rel] = code
                self.by_base.setdefault(os.path.basename(rel), []).append(rel)
                for static, name in C_DEF.findall(code):
                    self.defs.setdefault(name, {})[rel] = bool(static)
                self.macros[rel] = [(m, [p.strip() for p in params.split(",")], body)
                                    for m, params, body in C_MACRO.findall(code)]
                fs = self.funcs[rel] = {}
                st = self.statics[rel] = set()
                for fname, body, static in functions(code):
                    fs.setdefault(fname, []).append(body)
                    self.where.setdefault(fname, set()).add(rel)
                    if static:
                        st.add(fname)
        self._direct = {}
        self._includes = {}
        self._reach = {}
        self._regs = {}
        self._wraps = {}

    def resolve(self, rel, inc):
        """The tree file `#include "inc"` in rel names: the path beside rel,
        else the one file whose path ends in inc; none when two do (the
        build's -I order picks one, which the check cannot see: a nearer
        directory is no evidence)."""
        beside = os.path.normpath(os.path.join(os.path.dirname(rel), inc)).replace(os.sep, "/")
        if beside in self.code:
            return [beside]
        found = [f for f in self.by_base.get(os.path.basename(inc), ())
                 if f == inc or f.endswith("/" + inc)]
        return found if len(found) == 1 else []

    def direct(self, rel):
        """The paths of the files rel includes itself."""
        if rel not in self._direct:
            self._direct[rel] = {p for inc in C_INCLUDE.findall(self.code.get(rel, ""))
                                 for p in self.resolve(rel, inc)}
        return self._direct[rel]

    def includes(self, rel):
        """The paths of every file rel includes, directly or through another
        include."""
        if rel not in self._includes:
            seen, todo = set(), [rel]
            while todo:
                f = todo.pop()
                for p in self.direct(f) - seen:
                    seen.add(p)
                    todo.append(p)
            seen.discard(rel)
            self._includes[rel] = seen
        return self._includes[rel]

    def link(self, rel, fn):
        """The file whose function fn a call in rel runs: rel's own, else
        the one included file's, else the one other C file's non-static
        definition; None when there is none or more than one."""
        where = self.where.get(fn, set())
        if rel in where:
            return rel
        inc = sorted(where & self.includes(rel))
        if inc:
            return inc[0] if len(inc) == 1 else None
        ext = [f for f in where if f.endswith(".c") and fn not in self.statics[f]]
        return ext[0] if len(ext) == 1 else None

    def reached(self, main_file):
        """(file, function) for every function main_file's main reaches by
        a call `fn(`, a name in a body that is not called is not followed."""
        if main_file not in self._reach:
            todo = [(main_file, "main")]
            seen = set(todo)
            while todo:
                f, fn = todo.pop()
                for word in {w for body in self.funcs[f][fn] for w in CALL.findall(body)}:
                    g = self.link(f, word) if word in self.where else None
                    if g and (g, word) not in seen:
                        seen.add((g, word))
                        todo.append((g, word))
            self._reach[main_file] = seen
        return self._reach[main_file]

    def bind(self, rel, name):
        """The definition of name that a registration in rel runs: rel's
        own, else the one header rel includes that defines it, else the one
        non-static definition in a C file; None when ambiguous or absent."""
        defs = self.defs.get(name, {})
        if rel in defs:
            return rel
        inc = [f for f in defs if f in self.includes(rel)]
        if inc:
            return inc[0] if len(inc) == 1 else None
        ext = [f for f, static in defs.items() if not static and f.endswith(".c")]
        return ext[0] if len(ext) == 1 else None

    def wrappers(self, rel):
        """{macro: argument index} for every function-like macro rel sees
        (its own or an included file's) that registers or calls the test its
        argument at that index names: `#define RUN_CASE(f) RUN_TEST(f)`,
        through other such macros too. Two visible definitions of a macro
        that disagree leave it out."""
        if rel not in self._wraps:
            defs = {}
            for f in [rel] + sorted(self.includes(rel)):
                for m, params, body in self.macros.get(f, ()):
                    defs.setdefault(m, set()).add((tuple(params), body))
            defs = {m: next(iter(d)) for m, d in defs.items() if len(d) == 1}
            wraps, grown = {}, True
            while grown:
                grown = False
                for m, (params, body) in defs.items():
                    if m in wraps:
                        continue
                    for i, p in enumerate(params):
                        if p and re.fullmatch(r"[A-Za-z_]\w*", p) and (
                                re.search(r"\bRUN_TEST\s*\(\s*%s\b|\b%s\s*\(" % (p, p), body)
                                or any(p in macro_args(body, w, j) for w, j in wraps.items())):
                            wraps[m] = i
                            grown = True
                            break
            self._wraps[rel] = wraps
        return self._wraps[rel]

    def registrations(self, main_file, name):
        """The definitions of name that functions main_file's main reaches
        register with RUN_TEST or call."""
        key = (main_file, name)
        if key not in self._regs:
            rx = re.compile(r"\bRUN_TEST\s*\(\s*%s\b|\b%s\s*\(" % (name, name))
            found = set()
            for f, fn in self.reached(main_file):
                if name not in self.code[f]:
                    continue
                wraps = self.wrappers(f).items()
                if any(rx.search(b) or any(name in macro_args(b, w, i) for w, i in wraps)
                       for b in self.funcs[f][fn]):
                    d = self.bind(f, name)
                    if d:
                        found.add(d)
            self._regs[key] = found
        return self._regs[key]

    def mains(self):
        return sorted(f for f, fs in self.funcs.items() if "main" in fs)

    def runners_of(self, name, rel):
        """The files whose main registers the definition of name in rel."""
        return [m for m in self.mains() if rel in self.registrations(m, name)]

    def test_file(self, rel):
        """A file a citation's clause can name as the test's own: a test
        source, a `test_*` file, or a file only test sources include (a
        suite's cases.h), even with no test left in it."""
        tests = self.test_sources()
        if rel in tests or os.path.basename(rel).startswith("test_"):
            return True
        users = [f for f in self.code if rel in self.direct(f)]
        return bool(users) and all(f in tests for f in users)

    def test_sources(self):
        """Every C file that defines a test or a main."""
        if not hasattr(self, "_tests"):
            self._tests = {f for d in self.defs.values() for f in d}
            self._tests.update(self.mains())
        return self._tests


def known_names(root, files):
    """Every non-C name a citation may resolve to: Go and Python
    definitions, file stems and make rule words."""
    names = set()
    for rel in files:
        base = rel.rsplit("/", 1)[-1]
        stem, ext = os.path.splitext(base)
        names.add(base)
        names.add(stem)
        if ext in SOURCE_EXTS:
            text = read(root, rel)
            for rx in DEFS:
                names.update(rx.findall(text))
        elif is_make_file(rel):
            names.update(make_words(read(root, rel)))
    return names


class RanError(Exception):
    pass


def ran_tests(root, results):
    """(passed, sources, binaries) from the listed Unity result files: the
    (source, test) pairs with a PASS line, the files the result lines name
    (relative to root) and the binaries' names. An unreadable listed file
    raises RanError."""
    passed, sources, binaries = set(), set(), set()
    for path in results:
        try:
            with open(path, encoding="utf-8", errors="replace") as f:
                text = f.read()
        except OSError as e:
            raise RanError("--ran %s: %s" % (path, e.strerror or e))
        base = os.path.basename(path)
        binaries.add(base[:-len(".out")] if base.endswith(".out") else base)
        results_in = UNITY_RESULT.findall(text.replace("\r", ""))
        if not results_in:
            # A suite that ran no test leaves its sources unnamed, and a
            # source no result names would fall back to its registration.
            raise RanError("--ran %s: no Unity result line (the suite ran no test)" % path)
        for src, name, verdict in results_in:
            if os.path.isabs(src):
                src = os.path.relpath(src, root)
            src = os.path.normpath(src).replace(os.sep, "/")
            sources.add(src)
            if verdict == "PASS":
                passed.add((src, name))
    return passed, sources, binaries


def doc_files(files):
    return sorted(f for f in files
                  if f.startswith("docs/") and f.endswith(".md")
                  and not f.startswith(EXCLUDED_DOC_DIRS))


def citations(text):
    """(line, text, name, span) for every exact test name cited in text."""
    for i, line in enumerate(text.splitlines(), 1):
        for m in CITE.finditer(line):
            yield i, line, m.group(1), m.span()


def own_paths(line, span):
    """The C paths in the citation's clause: the part of the line between
    the `;`, `|` or sentence ends around it. Every citation of a list
    (`test_x.c`: `test_a`, `test_b`) owns the list's path."""
    cuts = [0] + [m.end() for m in CLAUSE_END.finditer(line)] + [len(line) + 1]
    lo = max(c for c in cuts if c <= span[0])
    hi = min(c for c in cuts if c >= span[1])
    return [m.group(1) for m in C_PATH.finditer(line) if m.start() >= lo and m.end() <= hi]


def cited_defs(line, span, defs, ctree):
    """(definitions, misses) for the citation at span. When its clause
    names a C file that no longer exists, that is a miss. When it names
    test sources (a C file with a test or a main), the citation is the
    definitions those files are or include, or none and a miss: it never
    falls back to a same-named test elsewhere. A clause naming no test
    source cites every definition."""
    cited, missing = set(), []
    for p in own_paths(line, span):
        found = [p] if p in ctree.code else [f for f in ctree.by_base.get(os.path.basename(p), ())
                                             if f.endswith("/" + p)]
        if not found:
            missing.append("the citation names %s, which does not exist" % p)
        cited.update(f for f in found if ctree.test_file(f))
    if not cited:
        return ([] if missing else sorted(defs)), missing
    covered = sorted(f for f in defs if any(f == c or f in ctree.includes(c) for c in cited))
    if covered:
        return covered, missing
    return [], missing + ["the citation names %s, which does not define it" % ", ".join(sorted(cited))]


def misses(root, results=None):
    """(file, line, name, reason) for every citation that fails. results is
    None (no --ran) or the list of result files host-test wrote."""
    files = tree_files(root)
    names = known_names(root, files)
    ctree = CTree(root, files)
    passed, sources, binaries = set(), set(), set()
    if results is not None:
        passed, sources, binaries = ran_tests(root, results)
    host_bins = {b for rel in files if is_make_file(rel) for b in HOST_BIN.findall(read(root, rel))}

    def host_runner(m):
        """A main host-test owns: a result line names it, a listed binary
        has its name, or the make files build a $(HOST_DIR) binary of its
        name, whether or not host-test still lists and ran it."""
        stem = os.path.splitext(os.path.basename(m))[0]
        return m in sources or stem in binaries or stem in host_bins

    def failure(name, f):
        runners = ctree.runners_of(name, f)
        if not runners:
            return "%s defines it, but no runner registers it (RUN_TEST) and no harness main calls it" % f
        if results is None:
            return None
        host = [m for m in runners if host_runner(m)]
        if not host or any((m, name) in passed for m in host):
            return None
        return "%s defines it for host-test, but no host-test run of that file passed it" % f

    out = []
    for rel in doc_files(files):
        for line, text, name, span in citations(read(root, rel)):
            if name in ctree.defs:
                found, missed = cited_defs(text, span, ctree.defs[name], ctree)
                out.extend((rel, line, name, m) for m in missed)
                for f in found:
                    reason = failure(name, f)
                    if reason:
                        out.append((rel, line, name, reason))
                        break
            elif name not in names:
                out.append((rel, line, name, "cited as a test, but no test, test binary or make target has that name"))
    return out


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    results = None
    args = list(argv)
    while args:
        if len(args) >= 2 and args[0] == "--root":
            root = args[1]
        elif len(args) >= 2 and args[0] == "--ran":
            results = (results or []) + [args[1]]
        else:
            print(__doc__.strip().splitlines()[-1], file=sys.stderr)
            return 2
        args = args[2:]
    try:
        found = misses(root, results)
    except RanError as e:
        print("doc-cite-check: %s (every listed result file must be readable)" % e, file=sys.stderr)
        return 1
    for rel, line, name, reason in found:
        print(f"{rel}:{line}: {name}: {reason}")
    if found:
        print(f"doc-cite-check: {len(found)} cited test name(s) not found or not run", file=sys.stderr)
        return 1
    print("doc-cite-check: every cited test exists" + (", and every cited C test ran" if results is not None
                                                        else ", and every cited C test is registered"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
