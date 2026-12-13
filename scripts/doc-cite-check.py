#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Every test a document cites by its exact name exists (#1443).

A requirement table proves a clause by naming the test that checks it. When
the test is renamed or removed, the table keeps citing it and the clause loses
its proof without anyone noticing. This check reads every backticked exact
test name in docs/**/*.md (docs/plans/ and docs/reference/ excepted: plans
name tests still to be written, the reference pages are vendor text) and
requires one of:

  - a definition in the tree: C `void test_x(...) {` (static or not, with
    its body, in a .c or .h file) that a Unity runner registers with
    `RUN_TEST(test_x)` or a harness calls as a statement
    (`test_x(&boot, &app);`, `if (on) test_x();`) in a `main` or in a
    function a `main` reaches by calls; a static test or helper is reached
    only from its own file, an arm a constant `#if 0` (or the `#else` of an
    `#if 1`) leaves out never counts, nor do comments or string literals; Go
    `func TestX(` (a method too) or a Go `var`/`const`/`type TestX` (the
    SDK's exported test fixtures), Python `def test_x(` or a unittest
    `class TestX(`;
  - a file whose basename, without its extension, is the name (a test
    binary such as `test_bus`, built from test_bus.c);
  - a word of a make target or recipe (Makefile, mk/*.mk) naming it.

A name is `test_[a-z0-9_]+` or `Test[A-Z][A-Za-z0-9_]*`, alone between
backticks. A name with a glob `*` (`TestDeviceAttest*`) names a prefix family,
not one test, and is out of scope; so is a path (`test_bus.c`) or a subtest
(`TestX/case`).

Each miss prints as `file:line: name` and the check exits 1. There is no
allow-list: a miss is fixed by citing the test that exists or by writing the
test the clause needs.

Usage: doc-cite-check.py [--root DIR]
"""

import os
import re
import subprocess
import sys

CITE = re.compile(r"`(test_[a-z0-9_]+|Test[A-Z][A-Za-z0-9_]*)`")
# C sources and headers are the only files read for C definitions and
# registrations; a .py or .md file holding C text proves nothing (#1567).
C_EXTS = {".c", ".h"}
# C comments and string or character literals, blanked before any C pattern
# runs so a commented-out RUN_TEST or a name in a message never counts.
C_NOISE = re.compile(r"""//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'""", re.S)
# C: RUN_TEST(test_x)  or  RUN_TEST(test_x, line)
C_RUN = re.compile(r"\bRUN_TEST\s*\(\s*(test_[a-z0-9_]+)\s*[,)]")
# C: the head of a function definition, name(...) {, read only at file
# scope: each body is skipped whole, so an if (x) { in one is never a head.
C_FUNC = re.compile(r"\b([A-Za-z_][A-Za-z0-9_]*)\s*\([^;{}]*\)\s*\{")
# C: a static in front of a function head gives it internal linkage: only
# its own file can call or register it.
C_STATIC = re.compile(r"\bstatic\b")
C_VOID_END = re.compile(r"\bvoid\s*$")
# C: any call, name(  (the call graph from main to the helpers it runs).
C_CALLEE = re.compile(r"\b([A-Za-z_][A-Za-z0-9_]*)\s*\(")
# C: a test a harness calls as a statement, test_x(&boot, &app);
# (test/integration/simavr/boot_harness.c): at a line start, after ; { } )
# : ? or , (if (on) test_x();, case 1: test_x();, on ? test_x() : ...),
# or after else or do. A block-scope declaration void test_x(void); is not
# a call: void is none of these.
C_CALL = re.compile(r"(?:(?<=[;{}():?,])|^|\belse\b|\bdo\b)\s*(test_[a-z0-9_]+)\s*\([^;{}]*\)\s*[;,:)]", re.M)
# C: a preprocessor conditional line: #if 0, # elif 1, #else, #endif.
C_PP = re.compile(r"^[ \t]*#[ \t]*(if|ifdef|ifndef|elif|else|endif)\b(.*)$")
C_PP_CONST = re.compile(r"([0-9]+)[uUlL]*")
C_KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "do", "else", "case"}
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
    """text with C comments and literals blanked, newlines kept."""
    return C_NOISE.sub(lambda m: "\n" * m.group().count("\n") if m.group()[0] == "/" else '""', text)


def pp_value(cond):
    """True or False for a constant #if condition (0, 1, (0)); None when the
    condition names a macro, which may go either way."""
    cond = cond.strip()
    while cond.startswith("(") and cond.endswith(")"):
        cond = cond[1:-1].strip()
    m = C_PP_CONST.fullmatch(cond)
    return None if m is None else int(m.group(1)) != 0


def drop_inactive(text):
    """text with every arm a constant conditional never compiles blanked,
    newlines kept: #if 0 up to its #elif, #else or #endif, and the arms after
    an #if 1 or #elif 1; nested conditionals are tracked."""
    out = []
    stack = []  # per open #if: [outer active, an earlier arm always taken]
    active = True
    continued = False
    for line in text.split("\n"):
        if continued:
            continued = line.endswith("\\")
            out.append("")
            continue
        m = C_PP.match(line)
        if not m:
            out.append(line if active else "")
            continue
        continued = line.endswith("\\")
        kind, cond = m.groups()
        if kind in ("if", "ifdef", "ifndef"):
            v = pp_value(cond) if kind == "if" else None
            stack.append([active, v is True])
            active = active and v is not False
        elif stack and kind == "elif":
            outer, taken = stack[-1]
            v = pp_value(cond)
            active = outer and not taken and v is not False
            stack[-1][1] = taken or v is True
        elif stack and kind == "else":
            outer, taken = stack[-1]
            active = outer and not taken
            stack[-1][1] = True
        elif stack and kind == "endif":
            active = stack.pop()[0]
        out.append("")
    return "\n".join(out)


def close_brace(text, start):
    """The index of the brace closing the one at start (the end if none)."""
    depth = 0
    for i in range(start, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return i
    return len(text)


def c_functions(text):
    """(name, static, is_test, body) for every function C text defines at
    file scope. is_test: a void test_x(...) definition."""
    pos = 0
    while True:
        m = C_FUNC.search(text, pos)
        if not m:
            return
        end = close_brace(text, m.end() - 1)
        name = m.group(1)
        if name not in C_KEYWORDS:
            cut = max(text.rfind(";", 0, m.start()), text.rfind("}", 0, m.start()))
            head = "\n".join(l for l in text[cut + 1:m.start()].split("\n")
                             if not l.lstrip().startswith("#"))
            is_test = bool(re.fullmatch(r"test_[a-z0-9_]+", name)) and bool(C_VOID_END.search(head))
            yield name, bool(C_STATIC.search(head)), is_test, text[m.end():end]
        pos = end + 1


def c_run_tests(c_files):
    """Every C test a runner runs: a void test_x(...) definition that a
    Unity RUN_TEST(test_x) or a call statement registers in a main, or in a
    function a main reaches by calls. A name resolves to its own file's
    definition first, else to a non-static one in any file, so a static
    test or helper is reached only from its own file (#1567)."""
    defs = {}  # (file, name) -> [(is_test, body)], one per #ifdef arm
    public = {}
    for rel, funcs in c_files.items():
        for name, static, is_test, body in funcs:
            defs.setdefault((rel, name), []).append((is_test, body))
            if not static and rel not in public.setdefault(name, []):
                public[name].append(rel)

    def resolve(rel, name):
        if (rel, name) in defs:
            return [(rel, name)]
        return [(r, name) for r in public.get(name, ())]

    run = set()
    seen = set()
    todo = [k for k in defs if k[1] == "main"]
    while todo:
        key = todo.pop()
        if key in seen:
            continue
        seen.add(key)
        rel = key[0]
        for _, body in defs[key]:
            for name in C_RUN.findall(body) + C_CALL.findall(body):
                if any(t for k in resolve(rel, name) for t, _ in defs[k]):
                    run.add(name)
            for name in C_CALLEE.findall(body):
                todo.extend(resolve(rel, name))
    return run


def known_names(root, files):
    """Every name a citation may resolve to: definitions, file stems, make words."""
    names = set()
    c_files = {}
    for rel in files:
        base = rel.rsplit("/", 1)[-1]
        stem, ext = os.path.splitext(base)
        names.add(base)
        names.add(stem)
        if ext in SOURCE_EXTS:
            text = read(root, rel)
            for rx in DEFS:
                names.update(rx.findall(text))
        elif ext in C_EXTS:
            c_files[rel] = list(c_functions(drop_inactive(strip_c(read(root, rel)))))
        elif is_make_file(rel):
            names.update(WORD.findall(read(root, rel)))
    names.update(c_run_tests(c_files))
    return names


def doc_files(files):
    return sorted(f for f in files
                  if f.startswith("docs/") and f.endswith(".md")
                  and not f.startswith(EXCLUDED_DOC_DIRS))


def citations(text):
    """(line, name) for every exact test name cited in text."""
    for i, line in enumerate(text.splitlines(), 1):
        for name in CITE.findall(line):
            yield i, name


def misses(root):
    files = tree_files(root)
    names = known_names(root, files)
    out = []
    for rel in doc_files(files):
        for line, name in citations(read(root, rel)):
            if name not in names:
                out.append((rel, line, name))
    return out


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    if len(argv) == 2 and argv[0] == "--root":
        root = argv[1]
    elif argv:
        print(__doc__.strip().splitlines()[-1], file=sys.stderr)
        return 2
    found = misses(root)
    for rel, line, name in found:
        print(f"{rel}:{line}: {name}: cited as a test, but no test, test binary or make target has that name")
    if found:
        print(f"doc-cite-check: {len(found)} cited test name(s) not found", file=sys.stderr)
        return 1
    print("doc-cite-check: every cited test exists")
    return 0


if __name__ == "__main__":
    sys.exit(main())
