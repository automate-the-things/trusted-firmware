#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Every test a document cites by its exact name exists (#1443), and a cited
C test that host-test builds has run (#1567).

A requirement table proves a clause by naming the test that checks it. When
the test is renamed or removed, the table keeps citing it and the clause loses
its proof without anyone noticing. This check reads every backticked exact
test name in docs/**/*.md (docs/plans/ and docs/reference/ excepted: plans
name tests still to be written, the reference pages are vendor text) and
requires one of:

  - a definition in the tree: C `void test_x(...) {` (with its body, in a .c
    or .h file), Go `func TestX(` (a method too) or a Go `var`/`const`/`type
    TestX` (the SDK's exported test fixtures), Python `def test_x(` or a
    unittest `class TestX(`;
  - a file whose basename, without its extension, is the name (a test
    binary such as `test_bus`, built from test_bus.c);
  - a word of a make target or recipe (Makefile, mk/*.mk) naming it.

With --ran DIR (host-test passes its build directory), a cited C test must
also have run. A C source does not say whether a runner registers a test, a
main reaches that runner, or the preprocessor keeps it, so the check does not
parse C: it reads what the run printed. Every host-test binary keeps its
output in DIR/<binary>.out, and Unity prints one `file:line:test_x:PASS` line
per test it runs. A cited C test defined in a host-test source (a file a
result line names, or one whose name is a binary's, test_bus.c for
DIR/test_bus.out) counts only with a PASS line under its name. IGNORE does
not count: an ignored test proves nothing; FAIL already fails host-test. A C
test defined only outside the host-test sources (an integration, Cortex-M or
boot harness, which host-test does not run) needs its definition, as without
--ran. A test defined in a helper file that is no binary's source, nor named
by a result line, also needs only its definition.

A name is `test_[a-z0-9_]+` or `Test[A-Z][A-Za-z0-9_]*`, alone between
backticks. A name with a glob `*` (`TestDeviceAttest*`) names a prefix family,
not one test, and is out of scope; so is a path (`test_bus.c`) or a subtest
(`TestX/case`).

Each miss prints as `file:line: name` and the check exits 1. There is no
allow-list: a miss is fixed by citing the test that exists or by writing (and
registering) the test the clause needs.

Usage: doc-cite-check.py [--root DIR] [--ran DIR]
"""

import os
import re
import subprocess
import sys

CITE = re.compile(r"`(test_[a-z0-9_]+|Test[A-Z][A-Za-z0-9_]*)`")
# C sources and headers are the only files read for C definitions; a .py or
# .md file holding C text proves nothing (#1567).
C_EXTS = {".c", ".h"}
# C: void test_x(...) {, a definition with its body (static or not).
C_DEF = re.compile(r"\bvoid\s+(test_[a-z0-9_]+)\s*\([^;{}]*\)\s*\{")
# Unity: file:line:test_x:PASS  (FAIL and IGNORE may carry a message).
UNITY_RESULT = re.compile(r"^(.+?):[0-9]+:(test_[a-z0-9_]+):(PASS|FAIL|IGNORE)\b", re.M)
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


def known_names(root, files):
    """(names, c_defs): every name a citation may resolve to (definitions,
    file stems, make words), and each C test name's defining files."""
    names = set()
    c_defs = {}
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
            for name in C_DEF.findall(read(root, rel)):
                c_defs.setdefault(name, set()).add(rel)
        elif is_make_file(rel):
            names.update(WORD.findall(read(root, rel)))
    return names, c_defs


def ran_tests(root, ran_dir):
    """(passed, sources, binaries) from the Unity output kept in
    ran_dir/*.out: the test names with a PASS line, the files the result
    lines name (relative to root), and the binaries' names."""
    passed, sources, binaries = set(), set(), set()
    try:
        entries = sorted(os.listdir(ran_dir))
    except OSError:
        entries = []
    for entry in entries:
        if not entry.endswith(".out"):
            continue
        binaries.add(entry[:-len(".out")])
        try:
            with open(os.path.join(ran_dir, entry), encoding="utf-8", errors="replace") as f:
                text = f.read()
        except OSError:
            continue
        for path, name, verdict in UNITY_RESULT.findall(text.replace("\r", "")):
            if os.path.isabs(path):
                path = os.path.relpath(path, root)
            sources.add(os.path.normpath(path).replace(os.sep, "/"))
            if verdict == "PASS":
                passed.add(name)
    return passed, sources, binaries


def doc_files(files):
    return sorted(f for f in files
                  if f.startswith("docs/") and f.endswith(".md")
                  and not f.startswith(EXCLUDED_DOC_DIRS))


def citations(text):
    """(line, name) for every exact test name cited in text."""
    for i, line in enumerate(text.splitlines(), 1):
        for name in CITE.findall(line):
            yield i, name


def misses(root, ran_dir=None):
    """(file, line, name, reason) for every citation that fails."""
    files = tree_files(root)
    names, c_defs = known_names(root, files)
    if ran_dir is not None:
        passed, sources, binaries = ran_tests(root, ran_dir)

    def host_source(rel):
        stem = os.path.splitext(rel.rsplit("/", 1)[-1])[0]
        return rel in sources or (rel.endswith(".c") and stem in binaries)

    out = []
    for rel in doc_files(files):
        for line, name in citations(read(root, rel)):
            if name in c_defs:
                if (ran_dir is not None and name not in passed and name not in names
                        and any(host_source(f) for f in c_defs[name])):
                    out.append((rel, line, name, "a host-test source defines it, but no host-test run passed it"))
            elif name not in names:
                out.append((rel, line, name, "cited as a test, but no test, test binary or make target has that name"))
    return out


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ran_dir = None
    args = list(argv)
    while args:
        if len(args) >= 2 and args[0] == "--root":
            root = args[1]
        elif len(args) >= 2 and args[0] == "--ran":
            ran_dir = args[1]
        else:
            print(__doc__.strip().splitlines()[-1], file=sys.stderr)
            return 2
        args = args[2:]
    if ran_dir is not None and not os.path.isdir(ran_dir):
        print(f"doc-cite-check: --ran {ran_dir}: no such directory", file=sys.stderr)
        return 2
    found = misses(root, ran_dir)
    for rel, line, name, reason in found:
        print(f"{rel}:{line}: {name}: {reason}")
    if found:
        print(f"doc-cite-check: {len(found)} cited test name(s) not found", file=sys.stderr)
        return 1
    print("doc-cite-check: every cited test exists" + (" and every cited host-test C test ran" if ran_dir else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
