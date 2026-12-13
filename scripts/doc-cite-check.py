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
body, outside comments. A definition alone proves nothing: the test counts
only with evidence that it runs. When the citing line names a defining file
(`test/unit/test_mcxn94x_eeprom.c`, or its basename), the citation is that
file's definition; otherwise it is every definition of the name, and each
needs its evidence. The evidence is:

  - without --ran: a Unity runner registers it, `RUN_TEST(test_x`, or a
    harness's `main` calls it, `test_x(` in main's body (the simavr
    boot_harness.c calls its tests directly). A static test in a .c file
    must be registered or called in that same file; a test in a header or a
    non-static one may be registered by any C file;
  - with --ran: make passes the result file of every test binary the current
    host-test ran (<binary>.out, nested suites such as build/host/boot/
    included); each listed file must be readable or the check fails, and a
    file it does not list is never read, so a stale output proves nothing.
    Unity prints `path:line:test_x:PASS` per test it runs, the path being
    the runner's source. A definition in a host-test source (a file a result
    line names, a .c whose name is a listed binary's, or a header such a
    file includes) counts only with a PASS line for the name whose path is
    the defining file, a file that includes the defining header, or, for a
    non-static definition, any runner that does not define the name itself.
    A PASS of another board's same-named static test never counts. IGNORE
    does not count; FAIL already fails host-test. A definition outside the
    host-test sources (an integration, Cortex-M or boot harness) needs the
    evidence of the mode without --ran.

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
C_MAIN = re.compile(r"\bint\s+main\s*\([^;{}]*\)\s*\{")
C_INCLUDE = re.compile(r'^\s*#\s*include\s*["<]([^">]+)[">]', re.M)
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
# make: NAME =, :=, ::=, :::=, +=, ?=, != (with override/export), not a rule.
MAKE_ASSIGN = re.compile(r"^\s*(?:(?:override|export|private)\s+)*[^:#=\s]+\s*(?::{1,3}|[+?!])?=")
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


def strip_c_comments(text):
    """text with every C comment blanked (newlines kept), strings intact."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if c == "/" and text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif c == "/" and text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(" " + "\n" * text.count("\n", i, j))
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1])
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


def main_bodies(code):
    """The body of every `int main(...) {` in comment-free C code."""
    bodies = []
    for m in C_MAIN.finditer(code):
        depth, i = 1, m.end()
        while i < len(code) and depth:
            depth += {"{": 1, "}": -1}.get(code[i], 0)
            i += 1
        bodies.append(code[m.end():i])
    return bodies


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
    """Every C file's comment-free text, its test definitions and mains."""

    def __init__(self, root, files):
        self.code = {}
        self.defs = {}      # name -> {file: static}
        for rel in files:
            if os.path.splitext(rel)[1] in C_EXTS:
                code = strip_c_comments(read(root, rel))
                self.code[rel] = code
                for static, name in C_DEF.findall(code):
                    self.defs.setdefault(name, {})[rel] = bool(static)
        self._includes = {}

    def includes(self, rel):
        """Basenames of the files rel #includes."""
        if rel not in self._includes:
            self._includes[rel] = {os.path.basename(p) for p in C_INCLUDE.findall(self.code.get(rel, ""))}
        return self._includes[rel]

    def runs(self, rel, name):
        """rel registers name with RUN_TEST or calls it from its main."""
        code = self.code.get(rel, "")
        if name not in code:
            return False
        if re.search(r"\bRUN_TEST\s*\(\s*%s\b" % name, code):
            return True
        call = re.compile(r"\b%s\s*\(" % name)
        return any(call.search(body) for body in main_bodies(code))

    def registered(self, name, rel):
        """A runner or harness main runs the definition of name in rel."""
        if self.defs[name][rel] and rel.endswith(".c"):
            return self.runs(rel, name)
        return any(self.runs(f, name) for f in self.code)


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
        for src, name, verdict in UNITY_RESULT.findall(text.replace("\r", "")):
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
    """(line, text, name) for every exact test name cited in text."""
    for i, line in enumerate(text.splitlines(), 1):
        for name in CITE.findall(line):
            yield i, line, name


def cited_defs(line, defs):
    """The definitions the citing line names by path or basename, else all."""
    named = [f for f in defs
             if f in line or re.search(r"(?<![\w./-])%s(?![\w.])" % re.escape(os.path.basename(f)), line)]
    return sorted(named or defs)


def misses(root, results=None):
    """(file, line, name, reason) for every citation that fails. results is
    None (no --ran) or the list of result files host-test wrote."""
    files = tree_files(root)
    names = known_names(root, files)
    ctree = CTree(root, files)
    passed, sources, binaries = set(), set(), set()
    if results is not None:
        passed, sources, binaries = ran_tests(root, results)

    def runner(f):
        stem = os.path.splitext(f.rsplit("/", 1)[-1])[0]
        return f in sources or (f.endswith(".c") and stem in binaries)

    runners = sorted(f for f in ctree.code if runner(f))

    def host_source(f):
        if runner(f):
            return True
        return f.endswith(".h") and any(os.path.basename(f) in ctree.includes(r) for r in runners)

    def pass_counts(src, name, f):
        if src == f:
            return True
        if f.endswith(".h"):
            return os.path.basename(f) in ctree.includes(src)
        return not ctree.defs[name][f] and src not in ctree.defs[name]

    def failure(name, f):
        if results is not None and host_source(f):
            if any(n == name and pass_counts(src, name, f) for src, n in passed):
                return None
            return "%s defines it for host-test, but no host-test run of that file passed it" % f
        if ctree.registered(name, f):
            return None
        return "%s defines it, but no runner registers it (RUN_TEST) and no harness main calls it" % f

    out = []
    for rel in doc_files(files):
        for line, text, name in citations(read(root, rel)):
            if name in ctree.defs:
                for f in cited_defs(text, ctree.defs[name]):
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
