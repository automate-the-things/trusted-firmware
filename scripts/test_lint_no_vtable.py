# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""make lint-no-vtable on what one planted line cannot show (make scripts-test).

`make lint-grep-selftest` plants the one-line cases. These hold a declaration
split across lines, code that must not hide a later finding, and a tree the
gate cannot judge, which must fail and never pass as clean.
"""
import os
import subprocess
import tempfile
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


class LintNoVtableTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = tmp.name
        for d in ("src/core", "boot", "boards", "include/tfw"):
            os.makedirs(os.path.join(self.root, d))
        self.write("include/tfw/hal.h", "uint8_t tfw_hal_gpio_read(uint8_t pin);\n")
        self.write("boot/boot_hal.h", "void tfw_boot_flash_read(uint32_t addr);\n")

    def write(self, rel, text):
        with open(os.path.join(self.root, rel), "w") as f:
            f.write(text)

    def lint(self):
        r = subprocess.run(["make", "--no-print-directory", "-C", REPO, "lint-no-vtable",
                            "LINT_GREP_ROOT=" + self.root],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
        return r.returncode, r.stdout

    def refused(self, want):
        rc, out = self.lint()
        self.assertNotEqual(0, rc, out)
        self.assertIn(want, out)

    def test_a_tree_of_plain_functions_passes(self):
        rc, out = self.lint()
        self.assertEqual(0, rc, out)

    def test_a_member_split_across_lines_is_refused_at_its_name(self):
        self.write("src/core/plant.c", "struct ops {\n  uint8_t (*\n  /* pin */ gpio_read\n  )\n  (uint8_t);\n};\n")
        self.refused("src/core/plant.c:3: hal-pointer")

    def test_a_table_is_refused_at_each_address(self):
        self.write("src/core/plant.c", "static const fn_t t[] = {\n  tfw_hal_gpio_read,\n  tfw_boot_flash_read\n};\n")
        self.refused("src/core/plant.c:2: hal-address")
        self.refused("src/core/plant.c:3: hal-address")

    def test_a_table_built_inside_a_call_is_refused(self):
        self.write("src/core/plant.c", "void f(void) {\n  g(&(struct ops){ tfw_hal_gpio_read });\n}\n")
        self.refused("src/core/plant.c:2: hal-address")

    def test_unbalanced_parentheses_do_not_hide_what_follows(self):
        self.write("src/core/plant.c", "int a = OPEN (;\nfn_t f = tfw_hal_gpio_read;\n")
        self.refused("src/core/plant.c:2: hal-address")

    def test_comments_strings_and_preprocessor_lines_are_not_code(self):
        self.write("src/core/ok.c", "/* f = tfw_hal_gpio_read; */\nconst char *s = \"tfw_hal_gpio_read\";\n"
                                    "#define READ \\\n  tfw_hal_gpio_read\n")
        rc, out = self.lint()
        self.assertEqual(0, rc, out)

    def test_a_missing_contract_is_not_a_clean_tree(self):
        os.remove(os.path.join(self.root, "include/tfw/hal.h"))
        self.refused("lint-no-vtable: the scan could not read the tree")

    def test_a_contract_that_declares_no_function_is_not_a_clean_tree(self):
        self.write("include/tfw/hal.h", "\n")
        self.write("boot/boot_hal.h", "\n")
        self.refused("lint-no-vtable: the scan could not read the tree")

    def test_a_root_that_does_not_exist_is_not_a_clean_tree(self):
        self.root = os.path.join(self.root, "none")
        rc, out = self.lint()
        self.assertNotEqual(0, rc, out)


if __name__ == "__main__":
    unittest.main()
