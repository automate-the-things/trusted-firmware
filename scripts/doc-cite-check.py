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
    its body, in a .c or .h file) that a Unity runner also registers with
    `RUN_TEST(test_x)` or a harness main calls as a statement in its body
    (`test_x(&boot, &app);`), comments and string literals not counted, Go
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
# C: void test_x(...) {  (static, inline or not): a definition, with its
# body; a forward declaration void test_x(void); is not one. A C name counts
# only when a Unity runner also registers it (RUN_TEST below): defined but
# never run is no proof (#1567).
C_DEF = re.compile(r"\bvoid\s+(test_[a-z0-9_]+)\s*\([^;{}]*\)\s*\{")
# C: RUN_TEST(test_x)  or  RUN_TEST(test_x, line)
C_RUN = re.compile(r"\bRUN_TEST\s*\(\s*(test_[a-z0-9_]+)\s*[,)]")
# C: the head of a main definition, int main(void) {
C_MAIN = re.compile(r"\bmain\s*\([^;{}]*\)\s*\{")
# C: a harness main that calls its test as a statement, test_x(&boot, &app);
# (test/integration/simavr/boot_harness.c), matched only inside main's body.
C_CALL = re.compile(r"(?:(?<=[;{}])|^)\s*(test_[a-z0-9_]+)\s*\([^;{}]*\)\s*;", re.M)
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


def main_bodies(text):
    """The brace-balanced body of every main definition in C text."""
    for m in C_MAIN.finditer(text):
        depth, start = 0, m.end() - 1
        for i in range(start, len(text)):
            if text[i] == "{":
                depth += 1
            elif text[i] == "}":
                depth -= 1
                if depth == 0:
                    yield text[start + 1:i]
                    break
        else:
            yield text[start + 1:]


def known_names(root, files):
    """Every name a citation may resolve to: definitions, file stems, make words."""
    names = set()
    c_defined = set()
    c_registered = set()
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
            text = strip_c(read(root, rel))
            c_defined.update(C_DEF.findall(text))
            c_registered.update(C_RUN.findall(text))
            for body in main_bodies(text):
                c_registered.update(C_CALL.findall(body))
        elif is_make_file(rel):
            names.update(WORD.findall(read(root, rel)))
    names.update(c_defined & c_registered)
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
