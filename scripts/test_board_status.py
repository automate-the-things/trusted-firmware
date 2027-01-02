# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""The status a board page or README.md gives a row of docs/SPEC.md is the
SPEC's.

A table is compared when its first two header cells are one of HEADERS. Its
first cell names the row, as `name` or as [name](link), and its second gives
the status. A row whose name is not a SPEC row is not compared.

Stdlib only; `make scripts-test` discovers it.
"""
import importlib.util
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
HEADERS = (["Row", "SPEC"], ["Feature", "Status"])


def load_checker():
    spec = importlib.util.spec_from_file_location("spec_roadmap_check", ROOT / "scripts" / "spec-roadmap-check.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


spec_features = load_checker().spec_features


def row_name(cell):
    m = re.fullmatch(r"`([^`]+)`|\[`?([^`\]]+)`?\]\([^)]*\)", cell)
    return (m.group(1) or m.group(2)) if m else cell


def status_rows(page):
    """(line number, row name, status) for each row of the page's status tables."""
    rows, in_table = [], False
    for number, line in enumerate(page.splitlines(), 1):
        if not line.startswith("|"):
            in_table = False
            continue
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if cells[:2] in HEADERS:
            in_table = True
        elif in_table and len(cells) > 1 and not re.fullmatch(r"[-: ]*", "".join(cells)):
            rows.append((number, row_name(cells[0]), cells[1]))
    return rows


def compare(features, page):
    """(the number of rows compared, one line per status that is not the SPEC's)."""
    rows = [r for r in status_rows(page) if r[1] in features]
    return len(rows), [f"line {number}: {name} is '{status}', docs/SPEC.md says '{features[name]}'"
                       for number, name, status in rows if status != features[name]]


def errors_in(features, pages):
    """The errors of the pages, a {name: text}: each status that is not the
    SPEC's, or that no page has a row to compare."""
    compared, errors = 0, []
    for name, text in pages.items():
        count, wrong = compare(features, text)
        compared += count
        errors += [f"{name} {e}" for e in wrong]
    return errors if compared else ["no status table found"]


class PagesTests(unittest.TestCase):
    def setUp(self):
        self.features = spec_features((ROOT / "docs" / "SPEC.md").read_text(encoding="utf-8"))
        self.assertTrue(self.features, "docs/SPEC.md has no feature table")

    def check(self, pages):
        errors = errors_in(self.features, {str(p.relative_to(ROOT)): p.read_text(encoding="utf-8") for p in pages})
        self.assertEqual([], errors, "\n".join(errors))

    def test_the_board_pages_give_the_status_of_the_spec(self):
        self.check(sorted((ROOT / "docs" / "boards").glob("*.md")))

    def test_the_readme_gives_the_status_of_the_spec(self):
        self.check([ROOT / "README.md"])


class CompareTests(unittest.TestCase):
    FEATURES = {"store": "shipped", "wire": "in progress"}
    BOARD = "| Row | SPEC | Status |\n|---|---|---|\n"

    def test_equal_statuses_pass(self):
        page = self.BOARD + "| `store` | shipped | not run |\n| `wire` | in progress | not run |\n"
        self.assertEqual((2, []), compare(self.FEATURES, page))

    def test_a_mismatch_is_named_with_its_line(self):
        page = "# Board\n\n" + self.BOARD + "| `store` | shipped | not run |\n| `wire` | shipped | not run |\n"
        self.assertEqual((2, ["line 6: wire is 'shipped', docs/SPEC.md says 'in progress'"]),
                         compare(self.FEATURES, page))

    def test_a_linked_name_is_compared(self):
        page = "| Feature | Status |\n|---|---|\n| [store](docs/store.md) | planned |\n"
        self.assertEqual((1, ["line 3: store is 'planned', docs/SPEC.md says 'shipped'"]),
                         compare(self.FEATURES, page))

    def test_a_row_not_in_the_spec_is_not_compared(self):
        page = self.BOARD + "| `other` | shipped | not run |\n| `store` | shipped | not run |\n"
        self.assertEqual((1, []), compare(self.FEATURES, page))

    def test_a_page_without_a_status_table_compares_nothing(self):
        for page in ("# Board\n\nNo table.\n", "| Name | SPEC |\n|---|---|\n| `store` | planned |\n"):
            with self.subTest(page=page):
                self.assertEqual((0, []), compare(self.FEATURES, page))

    def test_pages_without_one_status_table_are_an_error(self):
        plain, board = "# Board\n", self.BOARD + "| `store` | shipped | not run |\n"
        self.assertEqual(["no status table found"], errors_in(self.FEATURES, {"a.md": plain}))
        self.assertEqual(["no status table found"], errors_in(self.FEATURES, {}))
        self.assertEqual([], errors_in(self.FEATURES, {"a.md": plain, "b.md": board}))

    def test_a_table_after_the_status_table_is_not_compared(self):
        page = self.BOARD + "| `store` | shipped | not run |\n\n| Name | Value |\n|---|---|\n| `wire` | 4 |\n"
        self.assertEqual((1, []), compare(self.FEATURES, page))


if __name__ == "__main__":
    unittest.main()
