# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Runs the CI template's v1.86 suite (handbook testdata/ci-v186-tests.py,
adapted for this repository: scripts/testdata/ci-v186-tests.py) against
.github/workflows/ci.yml and .github/ci-template-data.json.

The suite arrives with the v1.86 port. Until then this test prints one line
naming the missing file and passes; once .github/ci-template-data.json says
ci-template v1.86 or later, a missing suite fails. It never skips. The suite
needs PyYAML, which the toolchain image installs (docker/packages.txt,
python3-yaml); it runs as a child process, so this file stays stdlib only.

Stdlib only; `make scripts-test` discovers it.
"""
import json
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
SUITE = ROOT / "scripts" / "testdata" / "ci-v186-tests.py"
DATA = ROOT / ".github" / "ci-template-data.json"


def template_version(path=DATA):
    """(major, minor) of the "version" in ci-template-data.json, None if absent."""
    try:
        with open(path, encoding="utf-8") as fh:
            version = json.load(fh).get("version", "")
    except FileNotFoundError:
        return None
    m = re.search(r"\bv(\d+)\.(\d+)", version)
    if m is None:
        raise AssertionError(f"{path}: no vMAJOR.MINOR in version {version!r}")
    return int(m.group(1)), int(m.group(2))


def suite_required(version):
    """The v1.86 suite must be present once the template data says v1.86+."""
    return version is not None and version >= (1, 86)


def passed(stdout):
    """The suite's last line is `<n> failure(s)`; n must be 0, not 10."""
    lines = [l for l in stdout.splitlines() if l.strip()]
    return bool(lines) and lines[-1].strip() == "0 failure(s)"


class CiV186Tests(unittest.TestCase):
    def test_v186_suite(self):
        version = template_version()
        if not SUITE.exists():
            print(f"ci-v186: {SUITE.relative_to(ROOT)} missing (template data: "
                  f"{'absent' if version is None else 'v%d.%d' % version})")
            self.assertFalse(suite_required(version),
                             f"{DATA.relative_to(ROOT)} says v1.86+ but {SUITE.relative_to(ROOT)} is missing")
            return
        r = subprocess.run([sys.executable, "-I", str(SUITE)], capture_output=True, text=True, timeout=600, cwd=ROOT)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertTrue(passed(r.stdout), r.stdout)


class Gating(unittest.TestCase):
    def test_version_gate(self):
        self.assertFalse(suite_required(None))
        self.assertFalse(suite_required((1, 85)))
        self.assertTrue(suite_required((1, 86)))
        self.assertTrue(suite_required((1, 87)))
        self.assertTrue(suite_required((2, 0)))

    def test_template_version_parse(self):
        with tempfile.TemporaryDirectory() as d:
            p = pathlib.Path(d) / "data.json"
            self.assertIsNone(template_version(p))
            for text, want in (("ci-template v1.86.0", (1, 86)), ("ci-template v1.85.3", (1, 85))):
                p.write_text(json.dumps({"version": text}))
                self.assertEqual(template_version(p), want)
            p.write_text(json.dumps({"version": "unknown"}))
            with self.assertRaises(AssertionError):
                template_version(p)

    def test_failure_count(self):
        self.assertTrue(passed("ok a\n\n0 failure(s)\n"))
        self.assertFalse(passed("FAIL a\n\n10 failure(s)\n"))
        self.assertFalse(passed("FAIL a\n\n1 failure(s)\n"))
        self.assertFalse(passed(""))


if __name__ == "__main__":
    unittest.main()
