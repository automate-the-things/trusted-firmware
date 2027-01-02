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

    def test_comments_strings_and_other_directives_are_not_code(self):
        self.write("src/core/ok.c", "/* f = tfw_hal_gpio_read; */\nconst char *s = \"tfw_hal_gpio_read\";\n"
                                    "#define NAME \"tfw_hal_gpio_read\" /* tfw_hal_gpio_read */\n"
                                    "#undef tfw_hal_gpio_read\n#pragma weak \\\n  tfw_hal_gpio_read\n")
        rc, out = self.lint()
        self.assertEqual(0, rc, out)

    def test_a_parenthesised_name_is_refused(self):
        for line in ("fn_t f = (tfw_hal_gpio_read);", "fn_t f = ((tfw_hal_gpio_read));",
                     "fn_t t[] = { (tfw_hal_gpio_read) };", "fn_t t[] = { 0, (tfw_hal_gpio_read) };",
                     "fn_t f = (a ? 0 : tfw_hal_gpio_read);",
                     "x = (a ? b : tfw_hal_gpio_read)(p);",
                     "fn_t f = ((struct ops){ 1 }.a ? 0 : tfw_hal_gpio_read);",
                     "void f(void) { g(&(struct ops){ (tfw_hal_gpio_read) }); }",
                     "struct ops o = { .read = &(tfw_hal_gpio_read) };", "fn_t f = &((tfw_hal_gpio_read));",
                     "fn_t f = (&(tfw_hal_gpio_read));", "fn_t f = (fn_t)&(tfw_hal_gpio_read);",
                     "fn_t f(void) { return &(tfw_hal_gpio_read); }",
                     "fn_t f(void) { return (tfw_hal_gpio_read); }",
                     "fn_t f(void) { return ((tfw_hal_gpio_read)); }"):
            with self.subTest(line=line):
                self.write("src/core/plant.c", "\n" + line + "\n")
                self.refused("src/core/plant.c:2: hal-address")

    def test_a_parenthesised_name_after_a_cast_is_refused(self):
        for line in ("fn_t f = (fn_t)(tfw_hal_gpio_read);", "fn_t f = (const fn_t)((tfw_hal_gpio_read));",
                     "void *f = (void *)(tfw_hal_gpio_read);", "void *f = (void *const)(tfw_hal_gpio_read);",
                     "void *f = (void *)(fn_t)(tfw_hal_gpio_read);",
                     "fn_t f = (uint8_t (*)(uint8_t))(tfw_hal_gpio_read);",
                     "fn_t t[] = { (fn_t)(tfw_hal_gpio_read) };", "fn_t f = (fn_t)(*tfw_hal_gpio_read);",
                     "fn_t f(void) { return (fn_t)(tfw_hal_gpio_read); }",
                     "#define READ (fn_t)(tfw_hal_gpio_read)"):
            with self.subTest(line=line):
                self.write("src/core/plant.c", "\n" + line + "\n")
                self.refused("src/core/plant.c:2: hal-address")

    def test_a_dereferenced_name_that_is_not_a_call_is_refused(self):
        """After a comma, (*name)(x) may be a declarator: it is not taken for a call."""
        for line in ("fn_t f = (*tfw_hal_gpio_read);", "fn_t f = ((*tfw_hal_gpio_read));", "fn_t f = (**tfw_hal_gpio_read);",
                     "fn_t f = &(*tfw_hal_gpio_read);", "x = (a * tfw_hal_gpio_read)(p);",
                     "fn_t f = *tfw_hal_gpio_read;", "int a, (*tfw_hal_gpio_read)(uint8_t);",
                     "int a, ((*tfw_hal_gpio_read)(uint8_t));", "#define READ (*tfw_hal_gpio_read)(uint8_t)"):
            with self.subTest(line=line):
                self.write("src/core/plant.c", "\n" + line + "\n")
                self.refused("src/core/plant.c:2: hal-address")

    def test_a_parenthesised_call_or_argument_passes(self):
        for line in ("x = (tfw_hal_gpio_read(p));", "x = (tfw_hal_gpio_read)(p);",
                     "x = ((tfw_hal_gpio_read))(p);", "x = (1 + tfw_hal_gpio_read(p));",
                     "status = (*tfw_hal_gpio_read)(pin, out);", "x = (**tfw_hal_gpio_read)(p);",
                     "x = ((*tfw_hal_gpio_read)(p));", "x = ((*tfw_hal_gpio_read))(p);",
                     "x = mask & (tfw_hal_gpio_read(p));", "x = mask & (any(tfw_hal_gpio_read));",
                     "x = (mask) & (tfw_hal_gpio_read(p));", "x = t[0] & (0 != tfw_hal_gpio_read);",
                     "x = a && (0 != tfw_hal_gpio_read);", "any(&(tfw_hal_gpio_read), 1);",
                     "(tfw_hal_gpio_read)(p);", "any((tfw_hal_gpio_read), 1);", "any((1), tfw_hal_gpio_read);",
                     "any(1, (tfw_hal_gpio_read));", "x = (any(1, (tfw_hal_gpio_read)));",
                     "return (tfw_hal_gpio_read(p));", "return (tfw_hal_gpio_read)(p);",
                     "return ((*tfw_hal_gpio_read))(p);", "return (any(tfw_hal_gpio_read, 1));",
                     "(void)(tfw_hal_gpio_read(p));", "(void)(tfw_hal_gpio_read)(p);",
                     "x = (uint16_t)(1 + tfw_hal_gpio_read(p));", "x = (uint8_t)(*tfw_hal_gpio_read)(p);",
                     "any((fn_t)(tfw_hal_gpio_read), 1);", "if (a) (tfw_hal_gpio_read)(p);",
                     "(*any)(tfw_hal_gpio_read);", "(s->any)(tfw_hal_gpio_read);",
                     "x = (a * b) + any(tfw_hal_gpio_read);"):
            with self.subTest(line=line):
                self.write("src/core/ok.c", "void f(void) { " + line + " }\n")
                rc, out = self.lint()
                self.assertEqual(0, rc, out)

    def test_a_name_in_a_macro_body_is_refused_at_its_line(self):
        for body in ("tfw_hal_gpio_read", "(tfw_hal_gpio_read)", "{ .read = tfw_hal_gpio_read }",
                     "f = (tfw_hal_gpio_read)"):
            for head in ("READ", "READ(p)", "READ(a, b)"):
                with self.subTest(head=head, body=body):
                    self.write("src/core/plant.c", "#  define " + head + " \\\n  " + body + "\n")
                    self.refused("src/core/plant.c:2: hal-address")

    def test_a_function_pointer_in_a_macro_body_is_refused(self):
        self.write("src/core/plant.c", "#define OPS struct ops { uint8_t (*gpio_read)(uint8_t); }\n")
        self.refused("src/core/plant.c:1: hal-pointer")

    def test_a_macro_that_calls_or_passes_a_function_passes(self):
        for line in ("READ(p) tfw_hal_gpio_read(p)", "READ(p) (tfw_hal_gpio_read(p))",
                     "READ(p) do { x = tfw_hal_gpio_read(p); } while (0)", "READ any(tfw_hal_gpio_read, 1)",
                     "tfw_hal_gpio_read(p) 0"):
            with self.subTest(line=line):
                self.write("src/core/ok.c", "#define " + line + "\n")
                rc, out = self.lint()
                self.assertEqual(0, rc, out)

    def test_a_macro_does_not_change_how_the_code_around_it_reads(self):
        self.write("src/core/ok.c", "void f(void) { any(1,\n#define CLOSE ) } ) {\n  tfw_hal_gpio_read); }\n")
        rc, out = self.lint()
        self.assertEqual(0, rc, out)
        self.write("src/core/plant.c", "fn_t f =\n#define OPEN any(\n  tfw_hal_gpio_read;\n"
                                       "fn_t g = tfw_hal_gpio_read\n#define ARGS (1)\n;\n")
        self.refused("src/core/plant.c:3: hal-address")
        self.refused("src/core/plant.c:4: hal-address")
        self.write("src/core/plant.c", "void f(void) { any(1,\n#define READ tfw_hal_gpio_read\n  2); }\n")
        self.refused("src/core/plant.c:2: hal-address")

    def test_a_macro_does_not_end_the_braces_around_it(self):
        self.write("src/core/ok.c", "void f(void) { any({ 1;\n#define ELSE } } { {\n  }, tfw_hal_gpio_read); }\n")
        rc, out = self.lint()
        self.assertEqual(0, rc, out)

    def test_a_macro_body_declares_no_hal_function(self):
        self.write("include/tfw/hal.h", "#define READ(p) tfw_hal_gpio_read(p)\n")
        self.write("boot/boot_hal.h", "\n")
        self.refused("lint-no-vtable: the scan could not read the tree")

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
