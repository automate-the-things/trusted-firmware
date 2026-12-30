#!/usr/bin/env python3
"""Tests for licence_check.py: the real docs/licence-allowlist, alone and with
entries added, against CycloneDX files the tests write; and `make licence-check`
on the project's own dependencies. That one needs the tools, the packages and the
module cache of the toolchain image, and fails where one is missing."""

import contextlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import licence_check  # noqa: E402

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ALLOWLIST = os.path.join(REPO, "docs", "licence-allowlist")
SIX = ["MIT", "BSD-2-Clause", "BSD-3-Clause", "Apache-2.0", "ISC", "MPL-2.0"]


def component(name, *licences, **fields):
    """A CycloneDX library component at version 1.0 under the SPDX ids given."""
    c = {"type": "library", "name": name, "version": "1.0", **fields}
    if licences:
        c["licenses"] = [{"license": {"id": i}} for i in licences]
    return c


class AllowlistFile(unittest.TestCase):
    def test_the_real_allowlist_parses_and_holds_the_six_licences(self):
        allow = licence_check.read_allowlist(ALLOWLIST)
        self.assertEqual(allow.licences, set(SIX))
        self.assertEqual(allow.build_test, set())
        self.assertEqual(allow.exceptions, set())


class Check(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)

    def write(self, name, text):
        path = os.path.join(self.dir, name)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
        return path

    def run_main(self, *args):
        """Run the entry point; return its exit code, stdout lines and stderr."""
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = licence_check.main(["licence_check.py", *args])
        return code, out.getvalue().splitlines(), err.getvalue()

    def allowlist(self, *entries):
        """The real allowlist, or a copy of it with entries added."""
        if not entries:
            return ALLOWLIST
        with open(ALLOWLIST, encoding="utf-8") as f:
            return self.write("allowlist", f.read() + "\n".join(entries) + "\n")

    def check(self, components, *entries):
        """Check one BOM, fw.cdx.json; return the exit code and stdout lines."""
        bom = self.write("fw.cdx.json", json.dumps(
            {"bomFormat": "CycloneDX", "specVersion": "1.6",
             "components": components}))
        code, out, err = self.run_main(self.allowlist(*entries), bom)
        self.assertEqual(err, "")
        return code, out

    def test_a_listed_licence_passes(self):
        components = [component(f"dep-{i}", i) for i in SIX]
        components += [
            component("both", "MIT", "ISC"),
            component("tool", "MIT", scope="excluded"),
            component("detected",
                      evidence={"licenses": [{"license": {"id": "MIT"}}]}),
        ]
        self.assertEqual(self.check(components),
                         (0, ["licence-check: 9 dependencies, 0 off the list"]))

    def test_a_licence_off_the_list_fails_with_its_line(self):
        nested = component("outer", "MIT",
                           components=[component("inner", "GPL-2.0-only")])
        either = component("either", licenses=[{"expression": "MIT OR GPL-2.0-only"}])
        self.assertEqual(self.check([
            component("good", "MIT"),
            component("bad", "GPL-3.0-only"),
            component("mixed", "MIT", "GPL-3.0-only"),
            component("tool", "GPL-3.0-only", scope="excluded"),
            component("maybe", "GPL-3.0-only", scope="optional"),
            component("lib", "GPL-3.0-only", group="org"),
            nested,
            either,
        ]), (1, [
            "licence-check: FAIL bad@1.0 GPL-3.0-only shipped fw",
            "licence-check: FAIL mixed@1.0 MIT AND GPL-3.0-only shipped fw",
            "licence-check: FAIL tool@1.0 GPL-3.0-only build-test fw",
            "licence-check: FAIL maybe@1.0 GPL-3.0-only shipped fw",
            "licence-check: FAIL org/lib@1.0 GPL-3.0-only shipped fw",
            "licence-check: FAIL inner@1.0 GPL-2.0-only shipped fw",
            "licence-check: FAIL either@1.0 MIT OR GPL-2.0-only shipped fw",
            "licence-check: 9 dependencies, 7 off the list",
        ]))

    def test_an_unknown_licence_fails(self):
        # No line of the list can cover a licence nobody has read.
        self.assertEqual(self.check([
            component("bare"),
            component("empty", licenses=[{"license": {}}]),
            component("tool", scope="excluded"),
        ],
            "licence unknown",
            "exception bare | unknown | fw | ruling | reason",
            "build-test tool unknown",
        ), (1, [
            "licence-check: FAIL bare@1.0 unknown shipped fw",
            "licence-check: FAIL empty@1.0 unknown shipped fw",
            "licence-check: FAIL tool@1.0 unknown build-test fw",
            "licence-check: 3 dependencies, 3 off the list",
        ]))

    def test_a_build_test_line_does_not_cover_a_shipped_dependency(self):
        lines = ["build-test gpl-tool GPL-3.0-only", "build-test mit-tool MIT"]
        names = [("gpl-tool", "GPL-3.0-only"), ("mit-tool", "MIT")]
        self.assertEqual(
            self.check([component(*n, scope="excluded") for n in names], *lines),
            (0, ["licence-check: 2 dependencies, 0 off the list"]))
        # Shipped, the mark itself is wrong, so a listed licence fails too.
        self.assertEqual(self.check([component(*n) for n in names], *lines), (1, [
            "licence-check: FAIL gpl-tool@1.0 GPL-3.0-only shipped fw",
            "licence-check: FAIL mit-tool@1.0 MIT shipped fw",
            "licence-check: 2 dependencies, 2 off the list",
        ]))

    def test_an_exception_covers_only_its_dependency_and_licence(self):
        line = "exception dep | GPL-3.0-only | fw | ruling | reason"
        self.assertEqual(self.check([component("dep", "GPL-3.0-only")], line),
                         (0, ["licence-check: 1 dependencies, 0 off the list"]))
        self.assertEqual(self.check([
            component("other", "GPL-3.0-only"),
            component("dep", "GPL-2.0-only"),
            component("dep", "GPL-3.0-only", version="2.0", scope="excluded"),
        ], line), (1, [
            "licence-check: FAIL other@1.0 GPL-3.0-only shipped fw",
            "licence-check: FAIL dep@1.0 GPL-2.0-only shipped fw",
            "licence-check: FAIL dep@2.0 GPL-3.0-only build-test fw",
            "licence-check: 3 dependencies, 3 off the list",
        ]))

    def test_a_malformed_allowlist_exits_2(self):
        bom = self.write("fw.cdx.json", '{"bomFormat": "CycloneDX"}')
        self.assertEqual(self.run_main(ALLOWLIST, bom)[0], 0)
        for line in ("MIT", "license MIT", "licence", "licence MIT ISC",
                     "build-test dep", "exception dep | MIT | fw | ruling",
                     "exception dep | MIT | fw | | reason"):
            with self.subTest(line=line):
                path = self.write("allowlist", f"# comment\n\n{line}\n")
                self.assertEqual(self.run_main(path, bom), (
                    2, [], f"licence-check: {path}:3: malformed entry: {line}\n"))
        # An input that is missing or is no SBOM is not a pass either.
        for path in (os.path.join(self.dir, "absent"), self.write("list", "[]"),
                     self.write("other", "{}"), self.write("text", "x")):
            with self.subTest(bom=path):
                code, out, err = self.run_main(ALLOWLIST, path)
                self.assertEqual((code, out), (2, []))
                self.assertIn(path, err)
        self.assertEqual(self.run_main(ALLOWLIST)[0], 2)


class Target(unittest.TestCase):
    # No file read shows the licence of these: the three images are collections of
    # packages, the libraries of OP-TEE's TA kit hold files with no licence tag, and
    # the Xtensa HAL's sources are not in ESP-IDF.
    UNREAD = {"base-image", "esp-base-image", "go-image", "OP-TEE", "esp-idf/xtensa-hal"}
    FAIL = re.compile(r"licence-check: FAIL ([^\s@]+)@(\S+) (\S.*) (shipped|build-test) (\S+)")
    TOTALS = re.compile(r"licence-check: (\d+) dependencies, (\d+) off the list")

    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.mkdtemp()
        cls.addClassCleanup(shutil.rmtree, cls.dir)
        cls.run_ = cls.make()
        cls.lines = cls.output(cls.run_)
        cls.failed = [m.groups() for m in map(cls.FAIL.fullmatch, cls.lines) if m]

    @classmethod
    def make(cls, *args):
        return subprocess.run(
            ["make", "--no-print-directory", "-C", REPO, "licence-check", f"BUILD_DIR={cls.dir}",
             "SOURCE_COMMIT=0000000", *args],
            capture_output=True, text=True, check=False)

    @staticmethod
    def output(run):
        """The check's own lines: make and the tools it runs print others."""
        return [line for line in run.stdout.splitlines() if line.startswith("licence-check: ")]

    def assert_status(self, run, status):
        """make reports the recipe's exit status, and itself exits 2 for any failure."""
        said = re.findall(r"licence-check\] Error (\d+)", run.stderr)
        self.assertEqual((run.returncode, said), (2, [str(status)]) if status else (0, []),
                         run.stdout[-2000:] + run.stderr[-2000:])

    def test_no_dependency_reads_unknown(self):
        self.assert_status(self.run_, 1)
        self.assertEqual({name for name, _, licence, _, _ in self.failed if licence == "unknown"},
                         self.UNREAD)

    def test_the_real_tree_fails_on_exactly_the_dependencies_off_the_list(self):
        self.assert_status(self.run_, 1)
        off, artifacts = [], set()
        for directory, _, names in os.walk(self.dir):
            for name in names:
                artifact = name.removesuffix(".cdx.json")
                # sbom-go also writes what a module ships, a subset of its .test file.
                if artifact != name and (artifact == "components" or artifact.endswith(".test")):
                    artifacts.add(artifact)
                    off += [(c.name, c.version, c.licence, "shipped" if c.shipped else "build-test", artifact)
                            for c in licence_check.read_bom(os.path.join(directory, name))
                            if not set(c.licence.split(" AND ")) <= set(SIX)]
        self.assertEqual(artifacts, {"components", "sdk-go.test", "xkms.test",
                                     "test-integration-esp32.test"})
        self.assertCountEqual(self.failed, off)
        self.assertIn(("ed25519-donna", "public domain", "shipped", "components"),
                      [(name, *rest) for name, _, *rest in self.failed])

    def test_it_passes_when_those_are_listed(self):
        # No line covers a licence nobody has read, so those alone still fail.
        with open(ALLOWLIST, encoding="utf-8") as f:
            entries = [f.read()]
        for name, _, licence, scope, artifact in self.failed:
            entries.append(f"exception {name} | {licence} | {artifact} | ruling | reason"
                           if scope == "shipped" else f"build-test {name} {licence}")
        path = os.path.join(self.dir, "allowlist")
        with open(path, "w", encoding="utf-8") as f:
            f.write("\n".join(entries) + "\n")
        run = self.make("-o", "sbom-go", f"LICENCE_ALLOWLIST={path}")
        self.assert_status(run, 1 if self.UNREAD else 0)
        self.assertEqual({m[1] for m in map(self.FAIL.fullmatch, self.output(run)) if m}, self.UNREAD)

    def test_output_lines_have_the_documented_form(self):
        *failures, totals = self.lines
        self.assertEqual([line for line in failures if not self.FAIL.fullmatch(line)], [])
        count, off = map(int, self.TOTALS.fullmatch(totals).groups())
        self.assertEqual(off, len({(name, version) for name, version, *_ in self.failed}))
        self.assertGreater(count, off)

    def test_a_missing_input_is_status_2(self):
        for broken in ("LICENCE_ALLOWLIST=" + os.path.join(self.dir, "absent"), "DPKG_QUERY=false",
                       "CYCLONEDX=false"):
            with self.subTest(broken):
                run = self.make("-o", "sbom-go", broken)
                self.assert_status(run, 2)
                self.assertEqual(self.output(run), [])


if __name__ == "__main__":
    unittest.main()
