# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""The cases of scripts/spec-roadmap-check.py: the SPEC/ROADMAP agreement, by
running scripts/testdata/spec-roadmap-check-tests.py, and the docs/ folders,
each in a scratch checkout, so a checker that always prints PASS fails
`make scripts-test`.

Stdlib only; `make scripts-test` discovers it.
"""
import pathlib
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent


class SpecRoadmapCheckTests(unittest.TestCase):
    def test_spec_roadmap_check_cases(self):
        suite = ROOT / "scripts" / "testdata" / "spec-roadmap-check-tests.py"
        r = subprocess.run([sys.executable, "-I", str(suite)], capture_output=True, text=True, timeout=600, cwd=ROOT)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("ALL PASS", r.stdout)


SPEC = """# SPEC

docs/loose/ is named here, outside the table.

## Features

| Feature | Status | Requirements | Detail |
|---|---|---|---|
| Store | shipped | R1 | docs/store/, [#1](../../issues/1) |

## Requirements

| Folder |
|---|
| docs/loose/ |
"""
README = "| [`store/`](store/architecture.md) | the store |\n"
ROADMAP = "# ROADMAP\n\n## Complete\n\n- **Store** \u2014 done.\n"


class DocsFolderTests(unittest.TestCase):
    def run_check(self, folders, readme=README, spec=SPEC):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            for f in folders:
                (root / "docs" / f).mkdir(parents=True)
            (root / "docs" / "SPEC.md").write_text(spec, encoding="utf-8")
            (root / "ROADMAP.md").write_text(ROADMAP, encoding="utf-8")
            if readme is not None:
                (root / "docs" / "README.md").write_text(readme, encoding="utf-8")
            r = subprocess.run([sys.executable, "-I", str(ROOT / "scripts" / "spec-roadmap-check.py"), tmp],
                               capture_output=True, text=True, timeout=60)
            return r.returncode, r.stdout + r.stderr

    def refused(self, want, *args, **kw):
        rc, out = self.run_check(*args, **kw)
        self.assertEqual(1, rc, out)
        self.assertEqual(["::error::docs folders (docs-match-main): " + want],
                         [l for l in out.splitlines() if l.startswith("::error::")])

    def test_a_folder_that_is_linked_and_in_a_row_passes(self):
        rc, out = self.run_check(["store"])
        self.assertEqual(0, rc, out)

    def test_a_folder_the_readme_does_not_link_is_refused(self):
        # Naming it is not a link, and neither is a link to a longer name.
        self.refused("docs/store/ is not linked from docs/README.md", ["store"],
                     readme="`store/` and [the other](key-store/architecture.md)\n")

    def test_a_feature_folder_in_no_row_is_refused(self):
        # SPEC names docs/loose/ outside the Features table, which is no row.
        self.refused("docs/loose/ is in no row of docs/SPEC.md", ["store", "loose"],
                     readme=README + "[loose](loose/architecture.md)\n")

    def test_a_cross_cutting_folder_needs_the_link_and_no_row(self):
        rc, out = self.run_check(["store", "security"], readme=README + "[s](security/threat-model.md)\n")
        self.assertEqual(0, rc, out)
        self.refused("docs/security/ is not linked from docs/README.md", ["store", "security"])

    def test_folders_with_no_readme_are_refused(self):
        self.refused("missing docs/README.md", ["store"], readme=None)

    def test_each_cross_cutting_folder_exists_and_has_its_reason(self):
        folders = runpy.run_path(str(ROOT / "scripts" / "spec-roadmap-check.py"))["CROSS_CUTTING"]
        for folder, reason in folders.items():
            self.assertTrue((ROOT / "docs" / folder).is_dir(), folder)
            self.assertTrue(reason.strip(), folder)

    def test_this_repository_passes(self):
        r = subprocess.run([sys.executable, "-I", str(ROOT / "scripts" / "spec-roadmap-check.py"), str(ROOT)],
                           capture_output=True, text=True, timeout=60)
        self.assertEqual(0, r.returncode, r.stdout + r.stderr)


if __name__ == "__main__":
    unittest.main()
