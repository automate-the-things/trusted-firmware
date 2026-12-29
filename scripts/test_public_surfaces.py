"""Tests of scripts/public_surfaces_check.py, and the check run on this tree."""

import contextlib
import io
import os
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import public_surfaces_check as psc  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

HEADER = "| Surface | Defined in | Version source = current value | Guard today |\n|---|---|---|---|\n"


def required_rows():
    return "".join("| %s | x | none | none yet |\n" % s for s in psc.REQUIRED)


class Tree:
    """A scratch tree with the page and the files a test names."""

    def __init__(self, table, files):
        self.root = tempfile.mkdtemp()
        for path, content in files.items():
            full = os.path.join(self.root, path)
            os.makedirs(os.path.dirname(full), exist_ok=True)
            with open(full, "w", encoding="utf-8") as f:
                f.write(content)
        page = os.path.join(self.root, psc.PAGE)
        os.makedirs(os.path.dirname(page), exist_ok=True)
        with open(page, "w", encoding="utf-8") as f:
            f.write("# Public surfaces\n\n" + HEADER + required_rows() + table + "\nafter\n")

    def __enter__(self):
        return self.root

    def __exit__(self, *exc):
        shutil.rmtree(self.root)


class TheTreeAgrees(unittest.TestCase):
    def test_this_tree_agrees_with_its_page(self):
        self.assertEqual(psc.check(ROOT), [])

    def test_a_changed_version_in_this_tree_fails(self):
        # A copy of the real page and the headers it names, with one value moved.
        with open(os.path.join(ROOT, psc.PAGE), encoding="utf-8") as f:
            page = f.read()
        rows = psc.rows(page)
        sources = [s for r in rows for s in psc.SOURCE.findall(r[2])]
        self.assertTrue(sources)
        with tempfile.TemporaryDirectory() as tmp:
            named = {p for r in rows for c in r for p in psc.PATH.findall(c)}
            named |= {s[0] for s in sources}
            for path in named:
                src = os.path.join(ROOT, path)
                dst = os.path.join(tmp, path)
                if os.path.isdir(src):
                    os.makedirs(dst, exist_ok=True)
                else:
                    os.makedirs(os.path.dirname(dst), exist_ok=True)
                    shutil.copyfile(src, dst)
            os.makedirs(os.path.dirname(os.path.join(tmp, psc.PAGE)), exist_ok=True)
            with open(os.path.join(tmp, psc.PAGE), "w", encoding="utf-8") as f:
                f.write(page)
            self.assertEqual(psc.check(tmp), [])
            proto = os.path.join(tmp, "include/tfw/protocol.h")
            with open(proto, encoding="utf-8") as f:
                text = f.read()
            with open(proto, "w", encoding="utf-8") as f:
                f.write(text.replace("#define TFW_PROTO_VERSION_MAJOR 2u", "#define TFW_PROTO_VERSION_MAJOR 3u"))
            errors = psc.check(tmp)
            self.assertTrue(errors)
            self.assertTrue(all("TFW_PROTO_VERSION_MAJOR is 3" in e for e in errors), errors)

    def test_deleting_any_one_row_of_the_page_fails(self):
        with open(os.path.join(ROOT, psc.PAGE), encoding="utf-8") as f:
            page = f.read()
        lines = page.splitlines(keepends=True)
        surfaces = [r[0] for r in psc.rows(page)]
        self.assertEqual(sorted(surfaces), sorted(psc.REQUIRED))
        for surface in surfaces:
            with self.subTest(surface=surface):
                kept = [ln for ln in lines if not ln.startswith("| %s |" % surface)]
                self.assertEqual(len(kept), len(lines) - 1)
                with tempfile.TemporaryDirectory() as tmp:
                    os.makedirs(os.path.dirname(os.path.join(tmp, psc.PAGE)))
                    with open(os.path.join(tmp, psc.PAGE), "w", encoding="utf-8") as f:
                        f.write("".join(kept))
                    errors = psc.check(tmp)
                self.assertIn("no row for the surface %r" % surface, errors)

    def test_the_page_without_the_xkms_adapter_row_fails(self):
        surface = "xkms adapter exported API"
        with open(os.path.join(ROOT, psc.PAGE), encoding="utf-8") as f:
            lines = f.readlines()
        kept = [ln for ln in lines if not ln.startswith("| %s |" % surface)]
        self.assertEqual(len(kept), len(lines) - 1)
        with tempfile.TemporaryDirectory() as tmp:
            page = os.path.join(tmp, psc.PAGE)
            os.makedirs(os.path.dirname(page))
            with open(page, "w", encoding="utf-8") as f:
                f.writelines(kept)
            errors = psc.check(tmp)
        self.assertIn("no row for the surface %r" % surface, errors)

    def test_main_reports_and_exits_zero(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(psc.main(["x", ROOT]), 0)
        self.assertIn("agrees with the code", out.getvalue())


class TheCheck(unittest.TestCase):
    def test_c_define_with_suffix_matches(self):
        table = "| A | `a.h` | `a.h:A_VER = 2` | none yet |\n"
        with Tree(table, {"a.h": "#define A_VER  2u\n"}) as root:
            self.assertEqual(psc.check(root), [])

    def test_c_define_hex_matches_decimal(self):
        table = "| A | `a.h` | `a.h:A_VER = 16` | none yet |\n"
        with Tree(table, {"a.h": "#define A_VER 0x10uL\n"}) as root:
            self.assertEqual(psc.check(root), [])

    def test_changed_c_value_fails(self):
        table = "| A | `a.h` | `a.h:A_VER = 2` | none yet |\n"
        with Tree(table, {"a.h": "#define A_VER 3u\n"}) as root:
            errors = psc.check(root)
        self.assertEqual(len(errors), 1)
        self.assertIn("A_VER is 3, the table says '2'", errors[0])

    def test_go_constants_match(self):
        go = "const (\n\tV1 uint8 = 2\n\tv2     = 1 // why\n)\nconst S = \"x\"\n"
        table = "| G | `g.go` | `g.go:V1 = 2`, `g.go:v2 = 1`, `g.go:S = x` | none yet |\n"
        with Tree(table, {"g.go": go}) as root:
            self.assertEqual(psc.check(root), [])

    def test_changed_go_value_fails(self):
        table = "| G | `g.go` | `g.go:V1 = 2` | none yet |\n"
        with Tree(table, {"g.go": "const V1 uint8 = 4\n"}) as root:
            self.assertEqual(len(psc.check(root)), 1)

    def test_missing_symbol_fails(self):
        table = "| A | `a.h` | `a.h:GONE = 1` | none yet |\n"
        with Tree(table, {"a.h": "#define OTHER 1u\n"}) as root:
            errors = psc.check(root)
        self.assertEqual(errors, ["A: a.h defines no GONE"])

    def test_whole_file_version(self):
        table = "| V | x | `VERSION = 1.2.3` | none yet |\n"
        with Tree(table, {"VERSION": "1.2.3\n"}) as root:
            self.assertEqual(psc.check(root), [])
        with Tree(table, {"VERSION": "1.2.4\n"}) as root:
            self.assertEqual(len(psc.check(root)), 1)

    def test_missing_path_fails(self):
        table = "| A | `no/such.h` | none | `no/such_test.go` |\n"
        with Tree(table, {}) as root:
            errors = psc.check(root)
        self.assertEqual(len(errors), 2)

    def test_row_without_source_or_none_fails(self):
        table = "| A | x | a version somewhere | none yet |\n"
        with Tree(table, {}) as root:
            errors = psc.check(root)
        self.assertEqual(errors, ["A: names no version source and does not say none"])

    def test_missing_required_surface_fails(self):
        with Tree("", {}) as root:
            page = os.path.join(root, psc.PAGE)
            with open(page, encoding="utf-8") as f:
                text = f.read()
            with open(page, "w", encoding="utf-8") as f:
                f.write(text.replace("| Image trailer |", "| Something else |"))
            errors = psc.check(root)
        self.assertEqual(errors, ["no row for the surface 'Image trailer'"])

    def test_a_prefix_or_a_second_row_does_not_stand_for_a_surface(self):
        with Tree("| Image trailer |x | none | none yet |\n", {}) as root:
            self.assertEqual(psc.check(root), ["2 rows for the surface 'Image trailer', want one"])
        with Tree("", {}) as root:
            page = os.path.join(root, psc.PAGE)
            with open(page, encoding="utf-8") as f:
                text = f.read()
            with open(page, "w", encoding="utf-8") as f:
                f.write(text.replace("| Image trailer |", "| Image trailer v2 |"))
            self.assertEqual(psc.check(root), ["no row for the surface 'Image trailer'"])

    def test_wrong_cell_count_fails(self):
        with Tree("| A | x | none |\n", {}) as root:
            self.assertEqual(psc.check(root), ["row 'A': 3 cells, want 4"])

    def test_unknown_file_kind_raises(self):
        table = "| A | x | `a.txt:X = 1` | none yet |\n"
        with Tree(table, {"a.txt": "X 1\n"}) as root:
            with self.assertRaises(psc.CheckError):
                psc.check(root)

    def test_no_page_and_no_table(self):
        with tempfile.TemporaryDirectory() as root:
            with self.assertRaises(psc.CheckError):
                psc.check(root)
            os.makedirs(os.path.dirname(os.path.join(root, psc.PAGE)))
            with open(os.path.join(root, psc.PAGE), "w", encoding="utf-8") as f:
                f.write("# nothing\n")
            with self.assertRaises(psc.CheckError):
                psc.check(root)
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(psc.main(["x", root]), 1)

    def test_main_reports_failures(self):
        table = "| A | `a.h` | `a.h:A_VER = 2` | none yet |\n"
        with Tree(table, {"a.h": "#define A_VER 3u\n"}) as root:
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(psc.main(["x", root]), 1)
        self.assertIn("1 failure(s)", out.getvalue())


if __name__ == "__main__":
    unittest.main()
