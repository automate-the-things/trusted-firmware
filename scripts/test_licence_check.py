#!/usr/bin/env python3
"""Tests for licence_check.py: the real docs/licence-allowlist, alone and with
entries added, against CycloneDX files the tests write."""

import contextlib
import io
import json
import os
import shutil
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


if __name__ == "__main__":
    unittest.main()
