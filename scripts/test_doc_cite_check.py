# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Tests for doc-cite-check.py (#1443): run by `make scripts-test`."""

import contextlib
import importlib.util
import io
import os
import shutil
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

spec = importlib.util.spec_from_file_location("doc_cite_check", os.path.join(HERE, "doc-cite-check.py"))
dcc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dcc)


class TestFixtureTree(unittest.TestCase):
    """A small tree, not a git work tree, so the check walks every file."""

    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="doc-cite-check-")
        self.addCleanup(shutil.rmtree, self.root)

    def write(self, rel, text):
        path = os.path.join(self.root, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)

    def cite(self, name, doc="docs/x/engineering.md"):
        self.write(doc, "# x\n\n| row | proof |\n|---|---|\n| a | `%s` |\n" % name)

    def run_check(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
            rc = dcc.main(["--root", self.root])
        return rc, out.getvalue()

    def assertPasses(self):
        rc, out = self.run_check()
        self.assertEqual(0, rc, out)

    def test_a_c_test_function_is_accepted(self):
        self.write("test/unit/test_bus.c",
                   "static void test_an_spi_transfer_is_full_duplex(void)\n{\n}\n\n"
                   "int main(void)\n{\n    UNITY_BEGIN();\n"
                   "    RUN_TEST(test_an_spi_transfer_is_full_duplex);\n    return UNITY_END();\n}\n")
        self.cite("test_an_spi_transfer_is_full_duplex")
        self.assertPasses()

    def test_a_c_test_registered_with_a_line_argument_is_accepted(self):
        self.write("test/unit/test_bus.c",
                   "static void test_a_frame_is_acked(void)\n{\n}\n\n"
                   "int main(void)\n{\n    RUN_TEST( test_a_frame_is_acked , 12 );\n}\n")
        self.cite("test_a_frame_is_acked")
        self.assertPasses()

    def test_a_c_test_a_harness_main_calls_is_accepted(self):
        self.write("test/integration/simavr/boot_harness.c",
                   "static void test_downgrade_refuses(elf_firmware_t *boot,\n"
                   "                                   elf_firmware_t *app)\n{\n}\n\n"
                   "int main(void)\n{\n    test_downgrade_refuses(&boot, &app);\n}\n")
        self.cite("test_downgrade_refuses")
        self.assertPasses()

    def test_a_c_test_no_runner_registers_is_a_miss(self):
        self.write("test/unit/test_bus.c",
                   "static void test_an_spi_transfer_is_full_duplex(void);\n\n"
                   "static void test_an_spi_transfer_is_full_duplex(void)\n{\n}\n\n"
                   "int main(void)\n{\n    UNITY_BEGIN();\n    return UNITY_END();\n}\n")
        self.cite("test_an_spi_transfer_is_full_duplex")
        rc, out = self.run_check()
        self.assertEqual(1, rc)
        self.assertIn("docs/x/engineering.md:5: test_an_spi_transfer_is_full_duplex", out)

    def test_a_c_registration_without_a_definition_is_a_miss(self):
        self.write("test/unit/runner.c",
                   "void test_never_written(void);\n\n"
                   "int main(void)\n{\n    RUN_TEST(test_never_written);\n}\n")
        self.cite("test_never_written")
        rc, _ = self.run_check()
        self.assertEqual(1, rc)

    def assertMiss(self, name):
        rc, out = self.run_check()
        self.assertEqual(1, rc, out)
        self.assertIn("docs/x/engineering.md:5: %s" % name, out)

    def test_c_text_in_a_python_file_is_not_a_c_test(self):
        self.write("scripts/fixture.py",
                   'C = """\nvoid test_x(void) {\n}\nint main(void) {\n    RUN_TEST(test_x);\n}\n"""\n')
        self.cite("test_x")
        self.assertMiss("test_x")

    def test_a_commented_out_registration_is_a_miss(self):
        self.write("test/unit/test_bus.c",
                   "static void test_x(void)\n{\n}\n\n"
                   "int main(void)\n{\n    // RUN_TEST(test_x);\n    /* RUN_TEST(test_x); */\n"
                   "    puts(\"RUN_TEST(test_x);\");\n}\n")
        self.cite("test_x")
        self.assertMiss("test_x")

    def test_a_forward_declaration_alone_is_a_miss(self):
        self.write("test/unit/test_bus.c",
                   "static void test_x(void);\n\nint main(void)\n{\n    RUN_TEST(test_x);\n}\n")
        self.cite("test_x")
        self.assertMiss("test_x")

    def test_a_call_outside_main_is_a_miss(self):
        self.write("test/integration/simavr/boot_harness.c",
                   "static void test_x(void)\n{\n}\n\n"
                   "static void unused(void)\n{\n    test_x();\n}\n\n"
                   "int main(void)\n{\n    return 0;\n}\n")
        self.cite("test_x")
        self.assertMiss("test_x")

    def test_a_call_in_a_one_line_main_is_accepted(self):
        self.write("test/integration/simavr/boot_harness.c",
                   "static void test_x(void) { }\nint main(void) { test_x(); }\n")
        self.cite("test_x")
        self.assertPasses()

    def test_a_registration_in_a_helper_no_main_calls_is_a_miss(self):
        self.write("test/unit/test_bus.c",
                   "static void test_x(void)\n{\n}\n\n"
                   "static void run_all(void)\n{\n    RUN_TEST(test_x);\n}\n\n"
                   "int main(void)\n{\n    return 0;\n}\n")
        self.cite("test_x")
        self.assertMiss("test_x")

    def test_a_registration_in_a_helper_main_calls_is_accepted(self):
        self.write("test/unit/test_bus.c",
                   "static void test_x(void)\n{\n}\n\n"
                   "static void run_bus(void)\n{\n    RUN_TEST(test_x);\n}\n\n"
                   "static void run_all(void)\n{\n    if (1) {\n        run_bus();\n    }\n}\n\n"
                   "int main(void)\n{\n    run_all();\n    return 0;\n}\n")
        self.cite("test_x")
        self.assertPasses()

    def test_a_registration_under_if_0_is_a_miss(self):
        self.write("test/unit/test_bus.c",
                   "static void test_x(void)\n{\n}\n\n"
                   "int main(void)\n{\n#if 0\n    RUN_TEST(test_x);\n#endif\n    return 0;\n}\n")
        self.cite("test_x")
        self.assertMiss("test_x")

    def test_the_else_arm_of_an_if_1_is_a_miss(self):
        self.write("test/unit/test_bus.c",
                   "static void test_x(void)\n{\n}\n\n"
                   "int main(void)\n{\n# if (1)\n    return 0;\n#elif DEBUG\n    RUN_TEST(test_x);\n"
                   "#else\n    RUN_TEST(test_x);\n#endif\n}\n")
        self.cite("test_x")
        self.assertMiss("test_x")

    def test_the_else_arm_of_a_nested_if_0_is_accepted(self):
        self.write("test/unit/test_bus.c",
                   "static void test_x(void)\n{\n}\n\n"
                   "int main(void)\n{\n#if 0\n#ifdef X\n    RUN_TEST(test_x);\n#else\n    RUN_TEST(test_x);\n"
                   "#endif\n#else\n    RUN_TEST(test_x);\n#endif\n}\n")
        self.cite("test_x")
        self.assertPasses()

    def test_a_definition_under_if_0_is_a_miss(self):
        self.write("test/unit/test_bus.c",
                   "#if 0\nstatic void test_x(void)\n{\n}\n#endif\n\n"
                   "int main(void)\n{\n    RUN_TEST(test_x);\n}\n")
        self.cite("test_x")
        self.assertMiss("test_x")

    def test_either_ifdef_arm_main_may_register(self):
        self.write("test/unit/test_bus.c",
                   "static void test_x(void)\n{\n}\n\n"
                   "#ifdef ENCLAVE\nint main(void)\n{\n    return 0;\n}\n#else\n"
                   "int main(void)\n{\n    RUN_TEST(test_x);\n}\n#endif\n")
        self.cite("test_x")
        self.assertPasses()

    def test_a_static_test_registered_from_another_file_is_a_miss(self):
        self.write("test/unit/test_bus.c", "static void test_x(void)\n{\n}\n")
        self.write("test/unit/runner.c",
                   "void test_x(void);\n\nint main(void)\n{\n    RUN_TEST(test_x);\n}\n")
        self.cite("test_x")
        self.assertMiss("test_x")

    def test_a_static_helper_called_from_another_file_is_a_miss(self):
        self.write("test/unit/test_bus.c",
                   "void test_x(void)\n{\n}\n\nstatic void run_bus(void)\n{\n    RUN_TEST(test_x);\n}\n")
        self.write("test/unit/runner.c",
                   "void run_bus(void);\n\nint main(void)\n{\n    run_bus();\n}\n")
        self.cite("test_x")
        self.assertMiss("test_x")

    def test_an_external_test_registered_from_another_file_is_accepted(self):
        self.write("test/unit/test_bus.c", "void test_x(void)\n{\n}\n")
        self.write("test/unit/runner.c",
                   "void test_x(void);\n\nint main(void)\n{\n    RUN_TEST(test_x);\n}\n")
        self.cite("test_x")
        self.assertPasses()

    def test_a_block_scope_declaration_is_not_a_call(self):
        self.write("test/integration/simavr/boot_harness.c",
                   "static void test_x(void)\n{\n}\n\nint main(void)\n{\n    void test_x(void);\n    return 0;\n}\n")
        self.cite("test_x")
        self.assertMiss("test_x")

    def test_a_call_in_a_controlled_statement_is_accepted(self):
        layouts = (
            "    if (enabled) test_x();\n",
            "    if (enabled)\n        test_x();\n",
            "    if (!enabled) return 1; else test_x();\n",
            "    switch (n) { case 1: test_x(); break; }\n",
            "    enabled ? test_x() : (void)0;\n",
            "    (void)0, test_x();\n",
        )
        for body in layouts:
            with self.subTest(body=body):
                self.write("test/integration/simavr/boot_harness.c",
                           "static void test_x(void)\n{\n}\n\nint main(void)\n{\n" + body + "}\n")
                self.cite("test_x")
                self.assertPasses()

    def test_a_go_test_function_is_accepted(self):
        self.write("sdk/go/x_test.go", "package x\n\nfunc TestTheThingWorks(t *testing.T) {}\n")
        self.cite("TestTheThingWorks")
        self.assertPasses()

    def test_a_go_suite_method_is_accepted(self):
        self.write("sdk/go/x_test.go", "package x\n\nfunc (s *suite) TestTheMethodWorks(t *testing.T) {}\n")
        self.cite("TestTheMethodWorks")
        self.assertPasses()

    def test_a_go_exported_fixture_is_accepted(self):
        self.write("sdk/go/tfwsim/tfwsim.go", "package tfwsim\n\nvar TestFWHash = [32]byte{}\n")
        self.cite("TestFWHash")
        self.assertPasses()

    def test_a_python_test_function_is_accepted(self):
        self.write("scripts/test_x.py", "class T:\n    def test_duplicate_id_fails(self):\n        pass\n")
        self.cite("test_duplicate_id_fails")
        self.assertPasses()

    def test_a_python_test_class_is_accepted(self):
        self.write("scripts/test_x.py", "class TestRepository(unittest.TestCase):\n    pass\n")
        self.cite("TestRepository")
        self.assertPasses()

    def test_a_test_binary_named_by_its_source_is_accepted(self):
        self.write("test/unit/test_bus.c", "int main(void) { return 0; }\n")
        self.cite("test_bus")
        self.assertPasses()

    def test_a_make_target_is_accepted(self):
        self.write("mk/host.mk", "test_vectors_run: build/host/x\n\t@echo ok\n")
        self.cite("test_vectors_run")
        self.assertPasses()

    def test_a_planted_miss_names_the_file_line_and_name(self):
        self.write("test/unit/test_bus.c", "static void test_an_spi_transfer_returns_the_bytes_clocked_in(void)\n{\n}\n")
        self.cite("test_an_spi_transfer_is_full_duplex")
        rc, out = self.run_check()
        self.assertEqual(1, rc)
        self.assertIn("docs/x/engineering.md:5: test_an_spi_transfer_is_full_duplex", out)

    def test_a_name_in_a_comment_is_not_a_definition(self):
        self.write("test/unit/test_boot.c", "/* test_another_measurement_derives_another_cdi */\n")
        self.cite("test_another_measurement_derives_another_cdi")
        rc, _ = self.run_check()
        self.assertEqual(1, rc)

    def test_a_glob_family_is_out_of_scope(self):
        self.cite("TestDeviceAttestDICE*")
        self.assertPasses()

    def test_plans_and_reference_pages_are_not_read(self):
        self.cite("test_not_written_yet", doc="docs/plans/row-1.md")
        self.write("docs/reference/vendor.md", "`TestVendorThing`\n")
        self.assertPasses()

    def test_wrong_arguments_exit_two(self):
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(2, dcc.main(["--nope"]))


class TestRealTree(unittest.TestCase):
    def test_every_test_the_docs_cite_exists(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
            rc = dcc.main(["--root", ROOT])
        self.assertEqual(0, rc, out.getvalue())


if __name__ == "__main__":
    unittest.main()
