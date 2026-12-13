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

    def run_check(self, ran=None):
        argv = ["--root", self.root]
        if ran is not None:
            argv += ["--ran", os.path.join(self.root, ran)]
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
            rc = dcc.main(argv)
        return rc, out.getvalue()

    def assertPasses(self, ran=None):
        rc, out = self.run_check(ran)
        self.assertEqual(0, rc, out)

    def assertMiss(self, name, ran=None):
        rc, out = self.run_check(ran)
        self.assertEqual(1, rc, out)
        self.assertIn("docs/x/engineering.md:5: %s" % name, out)
        return out

    # The host-test outputs live under build/, which the walk skips.
    HOST = "build/host"

    def ran(self, binary, text):
        self.write("%s/%s.out" % (self.HOST, binary), text)

    def define_bus_test(self):
        self.write("test/unit/test_bus.c",
                   "static void test_an_spi_transfer_is_full_duplex(void)\n{\n}\n\n"
                   "int main(void)\n{\n    UNITY_BEGIN();\n"
                   "    RUN_TEST(test_an_spi_transfer_is_full_duplex);\n    return UNITY_END();\n}\n")
        self.cite("test_an_spi_transfer_is_full_duplex")

    def test_a_c_test_definition_is_accepted_without_ran(self):
        self.write("test/unit/test_bus.c", "static void test_an_spi_transfer_is_full_duplex(void)\n{\n}\n")
        self.cite("test_an_spi_transfer_is_full_duplex")
        self.assertPasses()

    def test_a_forward_declaration_alone_is_a_miss(self):
        self.write("test/unit/test_bus.c", "void test_never_written(void);\n")
        self.cite("test_never_written")
        self.assertMiss("test_never_written")

    def test_c_text_in_a_python_file_is_not_a_c_test(self):
        self.write("scripts/fixture.py", 'C = "void test_only_in_python(void) {}"\n')
        self.cite("test_only_in_python")
        self.assertMiss("test_only_in_python")

    def test_a_cited_c_test_that_passed_is_accepted(self):
        self.define_bus_test()
        self.ran("test_bus", "test/unit/test_bus.c:7:test_an_spi_transfer_is_full_duplex:PASS\n"
                             "\n-----------------------\n1 Tests 0 Failures 0 Ignored\nOK\n")
        self.assertPasses(ran=self.HOST)

    def test_a_result_line_with_an_absolute_path_is_read(self):
        self.define_bus_test()
        self.ran("test_bus", "%s/test/unit/test_bus.c:7:test_an_spi_transfer_is_full_duplex:PASS\r\n"
                 % self.root)
        self.assertPasses(ran=self.HOST)

    def test_a_defined_test_absent_from_the_run_is_a_miss(self):
        # main's check accepted this: the definition alone was enough.
        self.define_bus_test()
        self.ran("test_bus", "test/unit/test_bus.c:9:test_another_test:PASS\n")
        out = self.assertMiss("test_an_spi_transfer_is_full_duplex", ran=self.HOST)
        self.assertIn("no host-test run passed it", out)

    def test_a_binary_that_ran_no_test_still_marks_its_source(self):
        self.define_bus_test()
        self.ran("test_bus", "\n-----------------------\n0 Tests 0 Failures 0 Ignored\nOK\n")
        self.assertMiss("test_an_spi_transfer_is_full_duplex", ran=self.HOST)

    def test_an_ignored_test_is_a_miss(self):
        self.define_bus_test()
        self.ran("test_bus", "test/unit/test_bus.c:7:test_an_spi_transfer_is_full_duplex:IGNORE: later\n")
        self.assertMiss("test_an_spi_transfer_is_full_duplex", ran=self.HOST)

    def test_a_pass_printed_by_another_binary_counts(self):
        self.write("test/unit/cases.h", "static void test_a_shared_case(void)\n{\n}\n")
        self.cite("test_a_shared_case")
        self.ran("test_bus", "test/unit/test_bus.c:7:test_a_shared_case:PASS\n")
        self.assertPasses(ran=self.HOST)

    def test_a_test_of_another_harness_needs_only_its_definition(self):
        self.write("test/integration/simavr/boot_harness.c",
                   "static void test_downgrade_refuses(elf_firmware_t *boot,\n"
                   "                                   elf_firmware_t *app)\n{\n}\n")
        self.cite("test_downgrade_refuses")
        self.ran("test_bus", "test/unit/test_bus.c:7:test_something_else:PASS\n")
        self.assertPasses(ran=self.HOST)

    def test_a_python_test_is_not_read_from_the_run(self):
        self.write("scripts/test_x.py", "class T:\n    def test_duplicate_id_fails(self):\n        pass\n")
        self.cite("test_duplicate_id_fails")
        self.ran("test_bus", "")
        self.assertPasses(ran=self.HOST)

    def test_a_missing_ran_directory_exits_two(self):
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(2, dcc.main(["--root", self.root, "--ran", os.path.join(self.root, "nope")]))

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
