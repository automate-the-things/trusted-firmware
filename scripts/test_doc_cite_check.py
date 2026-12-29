# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Tests for doc-cite-check.py (#1443, #1567): run by `make scripts-test`."""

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

BUS_TEST = ("static void test_an_spi_transfer_is_full_duplex(void)\n{\n}\n\n"
            "int main(void)\n{\n    UNITY_BEGIN();\n"
            "    RUN_TEST(test_an_spi_transfer_is_full_duplex);\n    return UNITY_END();\n}\n")
UNREGISTERED_BUS_TEST = ("static void test_an_spi_transfer_is_full_duplex(void)\n{\n}\n\n"
                         "int main(void)\n{\n    UNITY_BEGIN();\n    return UNITY_END();\n}\n")
HARNESS = ("static void test_downgrade_refuses(elf_firmware_t *boot,\n"
           "                                   elf_firmware_t *app)\n{\n}\n\n"
           "int main(int argc, char **argv)\n{\n%s    return 0;\n}\n")
EEPROM = ("static void test_a_second_write_keeps_the_rest_of_the_sector(void)\n{\n}\n\n"
          "int main(void)\n{\n    UNITY_BEGIN();\n%s    return UNITY_END();\n}\n")
EEPROM_RUN = "    RUN_TEST(test_a_second_write_keeps_the_rest_of_the_sector);\n"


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

    def cite(self, name, doc="docs/x/engineering.md", before=""):
        self.write(doc, "# x\n\n| row | proof |\n|---|---|\n| a | %s`%s` |\n" % (before, name))

    def run_check(self, ran=None, stderr=False):
        argv = ["--root", self.root]
        for rel in ran or ():
            argv += ["--ran", os.path.join(self.root, rel)]
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = dcc.main(argv)
        return rc, (err if stderr else out).getvalue()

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
        """Write binary's result file and return its path (relative)."""
        rel = "%s/%s.out" % (self.HOST, binary)
        self.write(rel, text)
        return rel

    def define_bus_test(self, text=BUS_TEST):
        self.write("test/unit/test_bus.c", text)
        self.cite("test_an_spi_transfer_is_full_duplex")

    # --- without --ran: a definition needs a runner or a harness main

    def test_a_registered_c_test_is_accepted_without_ran(self):
        self.define_bus_test()
        self.assertPasses()

    def test_an_unregistered_c_test_is_a_miss_without_ran(self):
        # The definition alone is not enough.
        self.define_bus_test(UNREGISTERED_BUS_TEST)
        out = self.assertMiss("test_an_spi_transfer_is_full_duplex")
        self.assertIn("no runner registers it", out)

    def test_a_registration_in_a_comment_does_not_count(self):
        self.define_bus_test(UNREGISTERED_BUS_TEST + "/* RUN_TEST(test_an_spi_transfer_is_full_duplex); */\n")
        self.assertMiss("test_an_spi_transfer_is_full_duplex")

    def test_a_static_test_registered_only_by_another_file_is_a_miss(self):
        self.define_bus_test(UNREGISTERED_BUS_TEST)
        self.write("test/unit/test_other.c", "int main(void) { RUN_TEST(test_an_spi_transfer_is_full_duplex); }\n")
        self.assertMiss("test_an_spi_transfer_is_full_duplex")

    def test_a_header_test_registered_by_a_runner_is_accepted(self):
        self.write("test/unit/cases.h", "static void test_a_shared_case(void)\n{\n}\n")
        self.write("test/unit/test_bus.c", '#include "cases.h"\nint main(void) { RUN_TEST(test_a_shared_case); }\n')
        self.cite("test_a_shared_case")
        self.assertPasses()

    def test_a_harness_main_that_calls_the_test_is_accepted(self):
        self.write("test/integration/simavr/boot_harness.c", HARNESS % "    test_downgrade_refuses(&boot, &app);\n")
        self.cite("test_downgrade_refuses")
        self.assertPasses()
        self.assertPasses(ran=[self.ran("test_bus", "test/unit/test_bus.c:7:test_something_else:PASS\n")])

    def test_a_harness_main_that_no_longer_calls_the_test_is_a_miss(self):
        # A definition outside the host sources is not enough either.
        self.write("test/integration/simavr/boot_harness.c", HARNESS % "")
        self.cite("test_downgrade_refuses")
        self.assertMiss("test_downgrade_refuses")
        self.assertMiss("test_downgrade_refuses",
                        ran=[self.ran("test_bus", "test/unit/test_bus.c:7:test_something_else:PASS\n")])

    def test_a_harness_without_main_is_a_miss(self):
        self.write("test/integration/simavr/boot_harness.c",
                   "static void test_downgrade_refuses(void)\n{\n}\n")
        self.cite("test_downgrade_refuses")
        self.assertMiss("test_downgrade_refuses")

    def test_a_forward_declaration_alone_is_a_miss(self):
        self.write("test/unit/test_bus.c", "void test_never_written(void);\n")
        self.cite("test_never_written")
        self.assertMiss("test_never_written")

    def test_c_text_in_a_python_file_is_not_a_c_test(self):
        self.write("scripts/fixture.py", 'C = "void test_only_in_python(void) {}"\n')
        self.cite("test_only_in_python")
        self.assertMiss("test_only_in_python")

    # --- with --ran: the listed result files of the current host-test

    def test_a_cited_c_test_that_passed_is_accepted(self):
        self.define_bus_test()
        out = self.ran("test_bus", "test/unit/test_bus.c:7:test_an_spi_transfer_is_full_duplex:PASS\n"
                                   "\n-----------------------\n1 Tests 0 Failures 0 Ignored\nOK\n")
        self.assertPasses(ran=[out])

    def test_a_result_line_with_an_absolute_path_is_read(self):
        self.define_bus_test()
        out = self.ran("test_bus", "%s/test/unit/test_bus.c:7:test_an_spi_transfer_is_full_duplex:PASS\r\n"
                       % self.root)
        self.assertPasses(ran=[out])

    def test_a_defined_test_absent_from_the_run_is_a_miss(self):
        self.define_bus_test()
        out = self.ran("test_bus", "test/unit/test_bus.c:9:test_another_test:PASS\n")
        msg = self.assertMiss("test_an_spi_transfer_is_full_duplex", ran=[out])
        self.assertIn("no host-test run of that file passed it", msg)

    def test_a_suite_that_ran_no_test_fails_the_check(self):
        # test_w5100 and test_w5500 both build test_w5x00.c. If both exit
        # before their registrations, no result names the source and no
        # binary matches its stem, so the RUN_TEST text would be the only
        # evidence.
        self.write("test/unit/test_w5x00.c", "static void test_a_socket_opens(void)\n{\n}\n"
                                             "int main(void) { RUN_TEST(test_a_socket_opens); }\n")
        self.cite("test_a_socket_opens")
        for text in ("", "\n-----------------------\n0 Tests 0 Failures 0 Ignored\nOK\n"):
            ran = [self.ran("test_w5100", text), self.ran("test_w5500", text)]
            rc, err = self.run_check(ran, stderr=True)
            self.assertEqual(1, rc)
            self.assertIn("test_w5100.out: no Unity result line", err)

    def test_an_ignored_test_is_a_miss(self):
        self.define_bus_test()
        out = self.ran("test_bus", "test/unit/test_bus.c:7:test_an_spi_transfer_is_full_duplex:IGNORE: later\n")
        self.assertMiss("test_an_spi_transfer_is_full_duplex", ran=[out])

    def test_a_header_test_passed_by_a_runner_that_includes_it_counts(self):
        self.write("test/unit/cases.h", "static void test_a_shared_case(void)\n{\n}\n")
        self.write("test/unit/test_bus.c", '#include "cases.h"\nint main(void) { RUN_TEST(test_a_shared_case); }\n')
        self.cite("test_a_shared_case")
        self.assertPasses(ran=[self.ran("test_bus", "test/unit/test_bus.c:2:test_a_shared_case:PASS\n")])
        self.assertMiss("test_a_shared_case",
                        ran=[self.ran("test_bus", "test/unit/test_bus.c:2:test_other_case:PASS\n")])

    def test_a_nested_suite_listed_by_make_is_read(self):
        # A suite outside the top-level test directory counts as well.
        self.write("boot/test/test_boot_rp2350_uart.c",
                   "static void test_init_releases_uart0(void)\n{\n}\n"
                   "int main(void) { RUN_TEST(test_init_releases_uart0); }\n")
        self.cite("test_init_releases_uart0")
        top = self.ran("test_bus", "test/unit/test_bus.c:7:test_something_else:PASS\n")
        self.assertPasses(ran=[top, self.ran("boot/test_boot_rp2350_uart",
                                              "boot/test/test_boot_rp2350_uart.c:4:test_init_releases_uart0:PASS\n")])
        nested = self.ran("boot/test_boot_rp2350_uart", "boot/test/test_boot_rp2350_uart.c:4:test_another:PASS\n")
        out = self.assertMiss("test_init_releases_uart0", ran=[top, nested])
        self.assertIn("no host-test run of that file passed it", out)

    def test_a_pass_of_another_boards_same_named_test_does_not_count(self):
        # A PASS belongs to its source path, not to the test's name alone.
        self.write("test/unit/test_mcxn94x_eeprom.c", EEPROM % "")
        self.write("test/unit/test_rp2350_eeprom.c", EEPROM % EEPROM_RUN)
        self.cite("test_a_second_write_keeps_the_rest_of_the_sector", before="`test/unit/test_mcxn94x_eeprom.c`: ")
        rp = self.ran("test_rp2350_eeprom",
                      "test/unit/test_rp2350_eeprom.c:9:test_a_second_write_keeps_the_rest_of_the_sector:PASS\n")
        mcxn = self.ran("test_mcxn94x_eeprom", "test/unit/test_mcxn94x_eeprom.c:3:test_other:PASS\n")
        out = self.assertMiss("test_a_second_write_keeps_the_rest_of_the_sector", ran=[rp, mcxn])
        self.assertIn("test_mcxn94x_eeprom.c defines it", out)
        self.write("test/unit/test_mcxn94x_eeprom.c", EEPROM % EEPROM_RUN)
        mcxn = self.ran("test_mcxn94x_eeprom",
                        "test/unit/test_mcxn94x_eeprom.c:9:test_a_second_write_keeps_the_rest_of_the_sector:PASS\n")
        self.assertPasses(ran=[rp, mcxn])

    def test_a_citation_naming_no_file_needs_every_definition_to_run(self):
        self.write("test/unit/test_mcxn94x_eeprom.c", EEPROM % "")
        self.write("test/unit/test_rp2350_eeprom.c", EEPROM % EEPROM_RUN)
        self.cite("test_a_second_write_keeps_the_rest_of_the_sector")
        self.assertMiss("test_a_second_write_keeps_the_rest_of_the_sector")

    # --- the cited file, and what its main runs

    MCXN_CITE = "`test/unit/test_mcxn94x_eeprom.c`: "

    def test_a_cited_boards_removed_test_is_not_redirected_to_another_board(self):
        # With the MCXN947 definition gone, the citation must not fall
        # back to the RP2350 one and its PASS.
        self.write("test/unit/test_mcxn94x_eeprom.c", "int main(void) { UNITY_BEGIN(); return UNITY_END(); }\n")
        self.write("test/unit/test_rp2350_eeprom.c", EEPROM % EEPROM_RUN)
        self.cite("test_a_second_write_keeps_the_rest_of_the_sector", before=self.MCXN_CITE)
        out = self.assertMiss("test_a_second_write_keeps_the_rest_of_the_sector")
        self.assertIn("names test/unit/test_mcxn94x_eeprom.c, which does not define it", out)
        rp = self.ran("test_rp2350_eeprom",
                      "test/unit/test_rp2350_eeprom.c:9:test_a_second_write_keeps_the_rest_of_the_sector:PASS\n")
        mcxn = self.ran("test_mcxn94x_eeprom", "test/unit/test_mcxn94x_eeprom.c:1:test_other:PASS\n")
        self.assertMiss("test_a_second_write_keeps_the_rest_of_the_sector", ran=[rp, mcxn])

    def test_a_cited_runner_covers_the_file_it_includes(self):
        self.write("test/unit/boot/cases.h", "static void test_a_shared_case(void)\n{\n}\n")
        self.write("test/unit/boot/test_boot_image.c",
                   '#include "cases.h"\nint main(void) { RUN_TEST(test_a_shared_case); }\n')
        self.cite("test_a_shared_case", before="`test_boot_image.c` includes ")
        self.assertPasses()

    def test_a_file_in_another_clause_is_not_the_citations_file(self):
        self.define_bus_test()
        self.write("test/unit/test_hsm_payload.c", "static void test_a_payload(void)\n{\n}\n"
                                                   "int main(void) { RUN_TEST(test_a_payload); }\n")
        self.cite("test_an_spi_transfer_is_full_duplex", before="`test/unit/test_hsm_payload.c`; through the bus, ")
        self.assertPasses()

    def test_a_registration_no_main_reaches_is_a_miss(self):
        # A RUN_TEST counts only in a function main reaches.
        unused = ("static void test_an_spi_transfer_is_full_duplex(void)\n{\n}\n"
                  "static void run_bus_cases(void)\n{\n    RUN_TEST(test_an_spi_transfer_is_full_duplex);\n}\n"
                  "int main(void)\n{\n    UNITY_BEGIN();\n%s    return UNITY_END();\n}\n")
        self.define_bus_test(unused % "")
        self.assertMiss("test_an_spi_transfer_is_full_duplex")
        self.define_bus_test(unused % "    run_bus_cases();\n")
        self.assertPasses()

    def test_a_registration_under_if_0_is_a_miss(self):
        self.define_bus_test(BUS_TEST.replace("    RUN_TEST(", "#if 0\n    RUN_TEST(").replace(
            "duplex);\n", "duplex);\n#endif\n"))
        self.assertMiss("test_an_spi_transfer_is_full_duplex")
        self.define_bus_test(BUS_TEST.replace("    RUN_TEST(", "#if 1\n#else\n#endif\n    RUN_TEST("))
        self.assertPasses()

    def test_a_board_sweep_helper_another_files_main_calls_counts(self):
        self.write("test/unit/sweep/cases.c", "static void test_a_board_boots(void)\n{\n}\n"
                                              "void sweep_cases(void)\n{\n    RUN_TEST(test_a_board_boots);\n}\n")
        self.write("test/unit/sweep/main.c", "void sweep_cases(void);\nint main(void) { sweep_cases(); return 0; }\n")
        self.cite("test_a_board_boots")
        self.assertPasses()
        self.write("test/unit/sweep/main.c", "int main(void) { return 0; }\n")
        self.assertMiss("test_a_board_boots")

    def test_a_call_inside_a_string_literal_is_not_a_call(self):
        # A diagnostic's text is no call.
        self.write("test/integration/simavr/boot_harness.c",
                   HARNESS % '    fprintf(stderr, "test_downgrade_refuses(boot, app) failed\\n");\n')
        self.cite("test_downgrade_refuses")
        self.assertMiss("test_downgrade_refuses")

    def test_a_brace_inside_a_string_literal_does_not_end_main(self):
        self.write("test/integration/simavr/boot_harness.c",
                   HARNESS % '    puts("}");\n    test_downgrade_refuses(&boot, &app);\n')
        self.cite("test_downgrade_refuses")
        self.assertPasses()

    def boards_cases(self, cite):
        for board in ("a", "b"):
            self.write("boards/%s/cases.h" % board, "static void test_a_shared_case(void)\n{\n}\n")
        self.write("boards/a/test_cases.c", '#include "cases.h"\nint main(void) { RUN_TEST(test_a_shared_case); }\n')
        self.write("boards/b/test_cases_b.c", '#include "cases.h"\nint main(void) { return 0; }\n')
        self.cite("test_a_shared_case", before="`%s`: " % cite)

    def test_a_header_test_needs_a_runner_that_includes_that_header(self):
        # A runner that includes a same-named header is not that runner.
        self.boards_cases("boards/b/cases.h")
        self.assertMiss("test_a_shared_case")
        ran = [self.ran("test_cases", "boards/a/test_cases.c:2:test_a_shared_case:PASS\n"),
               self.ran("test_cases_b", "boards/b/test_cases_b.c:2:test_other:PASS\n")]
        self.assertMiss("test_a_shared_case", ran=ran)
        self.boards_cases("boards/a/cases.h")
        self.assertPasses()
        self.assertPasses(ran=ran)

    def test_a_header_test_registered_by_a_file_that_does_not_include_it_is_a_miss(self):
        self.write("test/unit/cases.h", "static void test_a_shared_case(void)\n{\n}\n")
        self.write("test/unit/test_bus.c", "int main(void) { RUN_TEST(test_a_shared_case); }\n")
        self.cite("test_a_shared_case")
        self.assertMiss("test_a_shared_case")

    # --- lists, helpers, split suites, headers and result files

    def test_every_test_of_a_list_keeps_the_lists_file(self):
        # In `file.c`: `a`, `b` the file is the second test's too, so `b`
        # must not fall back to another board's definition.
        self.write("boot/mcxn/test/test_mcxn_flash.c",
                   "static void test_a_write_programs_one_sector(void)\n{\n}\n"
                   "int main(void) { RUN_TEST(test_a_write_programs_one_sector); }\n")
        self.write("boot/rp2350/test/test_rp2350_flash.c",
                   "static void test_the_rom_interface_is_pinned(void)\n{\n}\n"
                   "int main(void) { RUN_TEST(test_the_rom_interface_is_pinned); }\n")
        self.cite("test_the_rom_interface_is_pinned",
                  before="`boot/mcxn/test/test_mcxn_flash.c`: `test_a_write_programs_one_sector`, ")
        out = self.assertMiss("test_the_rom_interface_is_pinned")
        self.assertIn("names boot/mcxn/test/test_mcxn_flash.c, which does not define it", out)

    def test_a_cited_file_that_no_longer_exists_is_a_miss(self):
        # A deleted suite stays in the citation, which must not take the
        # RP2350 definition and its PASS.
        self.write("test/unit/test_rp2350_eeprom.c", EEPROM % EEPROM_RUN)
        self.cite("test_a_second_write_keeps_the_rest_of_the_sector", before=self.MCXN_CITE)
        out = self.assertMiss("test_a_second_write_keeps_the_rest_of_the_sector")
        self.assertIn("names test/unit/test_mcxn94x_eeprom.c, which does not exist", out)
        rp = self.ran("test_rp2350_eeprom",
                      "test/unit/test_rp2350_eeprom.c:9:test_a_second_write_keeps_the_rest_of_the_sector:PASS\n")
        self.assertMiss("test_a_second_write_keeps_the_rest_of_the_sector", ran=[rp])

    def test_a_helper_whose_address_is_taken_but_never_called_is_a_miss(self):
        # A name in main's body is followed only where main calls it.
        helper = ("static void test_an_spi_transfer_is_full_duplex(void)\n{\n}\n"
                  "static void run_bus_cases(void)\n{\n    RUN_TEST(test_an_spi_transfer_is_full_duplex);\n}\n"
                  "int main(void)\n{\n    void (*cases)(void) = run_bus_cases;\n%s    return 0;\n}\n")
        self.define_bus_test(helper % "    (void)cases;\n")
        self.assertMiss("test_an_spi_transfer_is_full_duplex")
        self.define_bus_test(helper % "    cases = 0;\n    if (!cases)\n        run_bus_cases();\n")
        self.assertPasses()

    def test_a_split_suite_needs_a_pass_of_its_test_from_its_main(self):
        # Unity names main.c and the binary is test_bus, but cases.c is a
        # host source all the same: its IGNORE must not pass on registration.
        self.write("test/unit/bus/cases.c", "static void test_a_bus_case(void)\n{\n}\n"
                                            "void run_cases(void)\n{\n    RUN_TEST(test_a_bus_case);\n}\n")
        self.write("test/unit/bus/main.c", "void run_cases(void);\n"
                                           "int main(void) { UNITY_BEGIN(); run_cases(); return UNITY_END(); }\n")
        self.cite("test_a_bus_case")
        ignored = self.ran("test_bus", "test/unit/bus/main.c:2:test_a_bus_case:IGNORE\n"
                                       "test/unit/bus/main.c:2:test_another_case:PASS\n")
        out = self.assertMiss("test_a_bus_case", ran=[ignored])
        self.assertIn("no host-test run of that file passed it", out)
        self.assertPasses(ran=[self.ran("test_bus", "test/unit/bus/main.c:2:test_a_bus_case:PASS\n")])

    def test_an_include_two_boards_tie_for_is_no_evidence(self):
        # `cases.h` could be either board's header, so it is neither's.
        for board in ("a", "b"):
            self.write("boards/%s/cases.h" % board, "static void test_a_shared_case(void)\n{\n}\n")
        self.write("test/shared/test_cases.c", '#include "cases.h"\nint main(void) { RUN_TEST(test_a_shared_case); }\n')
        self.cite("test_a_shared_case", before="`boards/b/cases.h`: ")
        self.assertMiss("test_a_shared_case")
        self.assertMiss("test_a_shared_case",
                        ran=[self.ran("test_cases", "test/shared/test_cases.c:2:test_a_shared_case:PASS\n")])

    def test_a_static_namesakes_registration_does_not_run_an_external_test(self):
        # test_two.c's RUN_TEST runs its own static, not test_one.c's test.
        self.write("test/unit/test_one.c", "void test_a_common_name(void)\n{\n}\n")
        self.write("test/unit/test_two.c", "static void test_a_common_name(void)\n{\n}\n"
                                           "int main(void) { RUN_TEST(test_a_common_name); }\n")
        self.cite("test_a_common_name", before="`test/unit/test_one.c`: ")
        self.assertMiss("test_a_common_name")
        self.write("test/unit/test_two.c", "void test_a_common_name(void);\n"
                                           "int main(void) { RUN_TEST(test_a_common_name); }\n")
        self.assertPasses()

    def test_unity_results_with_names_outside_the_citation_pattern_are_read(self):
        # A suite of emit_alias_cert-style names has run its tests too.
        self.define_bus_test()
        bus = self.ran("test_bus", "test/unit/test_bus.c:7:test_an_spi_transfer_is_full_duplex:PASS\n")
        certs = self.ran("test_certs", "test/unit/test_certs.c:3:emit_alias_cert:PASS\n"
                                       "test/unit/test_certs.c:9:test_a_board_refuses_0x0E0:PASS (0 ms)\n")
        self.assertPasses(ran=[bus, certs])

    def test_a_registration_with_a_line_argument_is_accepted(self):
        # RUN_TEST may take the line number as a second argument.
        self.define_bus_test(BUS_TEST.replace("full_duplex);", "full_duplex, 12);"))
        self.assertPasses()

    def test_a_registration_without_a_definition_is_a_miss(self):
        # The RUN_TEST text names a test that no source defines.
        self.write("test/unit/test_bus.c", "int main(void) { RUN_TEST(test_never_written); }\n")
        self.cite("test_never_written")
        self.assertMiss("test_never_written")

    def test_a_stale_unlisted_result_file_is_not_read(self):
        # A retired binary's PASS is no evidence.
        self.define_bus_test()
        self.ran("test_bus", "test/unit/test_bus.c:7:test_an_spi_transfer_is_full_duplex:PASS\n")
        listed = self.ran("test_crc", "test/unit/test_crc.c:7:test_crc_works:PASS\n")
        rc, out = self.run_check(ran=[listed])
        # test_bus is no listed binary, so its registration is the evidence.
        self.assertEqual(0, rc, out)
        self.define_bus_test(UNREGISTERED_BUS_TEST)
        self.assertMiss("test_an_spi_transfer_is_full_duplex", ran=[listed])

    def test_a_missing_listed_result_file_fails(self):
        # A missing result must not leave the C sources exempt.
        self.define_bus_test()
        rc, _ = self.run_check(ran=["build/host/test_bus.out"])
        self.assertEqual(1, rc)
        os.makedirs(os.path.join(self.root, self.HOST, "dir.out"))
        rc, _ = self.run_check(ran=["build/host/dir.out"])
        self.assertEqual(1, rc)

    # --- other names

    def test_a_python_test_is_not_read_from_the_run(self):
        self.write("scripts/test_x.py", "class T:\n    def test_duplicate_id_fails(self):\n        pass\n")
        self.cite("test_duplicate_id_fails")
        self.assertPasses(ran=[self.ran("test_bus", "test/unit/test_bus.c:7:test_something_else:PASS\n")])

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

    def test_a_make_recipe_word_is_accepted(self):
        self.write("mk/host.mk", "vectors: build/host/x\n\t@./run test_vectors_recipe\n")
        self.cite("test_vectors_recipe")
        self.assertPasses()

    def test_a_binary_path_a_make_variable_lists_is_accepted(self):
        self.write("mk/host.mk", "EXTRA_BINS := $(HOST_DIR)/test_tz_regions_board \\\n    $(HOST_DIR)/other\n")
        self.cite("test_tz_regions_board")
        self.assertPasses()

    def test_a_make_comment_or_assignment_is_not_a_target(self):
        # Not every word of a makefile resolves a name.
        self.write("mk/boot.mk", "# test_signed_image_boots runs under simavr\nX := test_only_assigned\n")
        self.cite("test_signed_image_boots")
        self.assertMiss("test_signed_image_boots")
        self.cite("test_only_assigned")
        self.assertMiss("test_only_assigned")

    def test_a_make_word_does_not_exempt_a_c_test_from_running(self):
        # A word in a makefile does not stand in for the C test's run.
        self.define_bus_test(UNREGISTERED_BUS_TEST)
        self.write("mk/host.mk", "bus: build/host/test_bus\n\t@echo test_an_spi_transfer_is_full_duplex\n")
        self.assertMiss("test_an_spi_transfer_is_full_duplex")

    def test_a_planted_miss_names_the_file_line_and_name(self):
        self.write("test/unit/test_bus.c", "static void test_an_spi_transfer_returns_the_bytes_clocked_in(void)\n{\n}\n")
        self.cite("test_an_spi_transfer_is_full_duplex")
        self.assertMiss("test_an_spi_transfer_is_full_duplex")

    def test_a_name_in_a_comment_is_not_a_definition(self):
        self.write("test/unit/test_boot.c", "/* void test_another_cdi(void) { } */\n")
        self.cite("test_another_cdi")
        self.assertMiss("test_another_cdi")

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


    # --- what the build lists, includes and compiles

    HOST_MK = "$(HOST_DIR)/test_mcxn94x_eeprom: test/unit/test_mcxn94x_eeprom.c | $(HOST_DIR)\n"

    def test_a_host_suite_dropped_from_host_test_is_a_miss(self):
        # With the binary gone from the list and so from the results, the
        # registration alone must not pass.
        self.write("test/unit/test_mcxn94x_eeprom.c", EEPROM % EEPROM_RUN)
        self.write("mk/host.mk", self.HOST_MK)
        self.cite("test_a_second_write_keeps_the_rest_of_the_sector", before=self.MCXN_CITE)
        self.assertPasses()
        other = [self.ran("test_bus", "test/unit/test_bus.c:7:test_something_else:PASS\n")]
        out = self.assertMiss("test_a_second_write_keeps_the_rest_of_the_sector", ran=other)
        self.assertIn("no host-test run of that file passed it", out)
        mcxn = self.ran("test_mcxn94x_eeprom",
                        "test/unit/test_mcxn94x_eeprom.c:9:test_a_second_write_keeps_the_rest_of_the_sector:PASS\n")
        self.assertPasses(ran=other + [mcxn])
        # A runner another target builds keeps the registration fallback.
        self.write("mk/host.mk", "$(BOOT_TEST_DIR)/test_mcxn94x_eeprom: test/unit/test_mcxn94x_eeprom.c\n")
        self.assertPasses(ran=other)

    def test_a_named_header_that_lost_its_last_test_is_a_miss(self):
        # The emptied header holds no test, and a namesake in another
        # board's header must not satisfy the citation.
        self.boards_cases("boards/b/cases.h")
        self.write("boards/b/test_cases_b.c", '#include "cases.h"\nint main(void) { return 0; }\n')
        self.write("boards/b/cases.h", "/* no test left */\n")
        out = self.assertMiss("test_a_shared_case")
        self.assertIn("names boards/b/cases.h, which does not define it", out)
        self.assertMiss("test_a_shared_case",
                        ran=[self.ran("test_cases", "boards/a/test_cases.c:2:test_a_shared_case:PASS\n")])

    def test_a_nearer_header_is_not_the_one_the_build_includes(self):
        # The longest common directory would pick board A's header for a
        # runner whose -I may name board B's.
        for board in ("a", "b"):
            self.write("boards/%s/include/cases.h" % board, "static void test_a_shared_case(void)\n{\n}\n")
        self.write("boards/a/tests/test_cases.c", '#include "cases.h"\nint main(void) { RUN_TEST(test_a_shared_case); }\n')
        self.cite("test_a_shared_case", before="`boards/a/include/cases.h`: ")
        self.assertMiss("test_a_shared_case")
        self.assertMiss("test_a_shared_case",
                        ran=[self.ran("test_cases", "boards/a/tests/test_cases.c:2:test_a_shared_case:PASS\n")])

    def test_a_harness_call_under_a_constant_false_condition_is_a_miss(self):
        # `#if 0` is not the only spelling of a false condition.
        other = [self.ran("test_bus", "test/unit/test_bus.c:7:test_something_else:PASS\n")]
        self.cite("test_downgrade_refuses")
        for cond in ("(0)", "!1", "0 && 1", "( 0 )", "0x0", "1 - 1", "0UL"):
            self.write("test/integration/simavr/boot_harness.c",
                       HARNESS % ("#if %s\n    test_downgrade_refuses(&boot, &app);\n#endif\n" % cond))
            self.assertMiss("test_downgrade_refuses")
            self.assertMiss("test_downgrade_refuses", ran=other)
        for cond in ("(1)", "!0", "0 || 1", "HAVE_SIMAVR", "defined(X)"):
            self.write("test/integration/simavr/boot_harness.c",
                       HARNESS % ("#if %s\n    test_downgrade_refuses(&boot, &app);\n#endif\n" % cond))
            self.assertPasses()
        self.write("test/integration/simavr/boot_harness.c",
                   HARNESS % ("#if (1)\n#else\n    test_downgrade_refuses(&boot, &app);\n#endif\n"))
        self.assertMiss("test_downgrade_refuses")

    WRAP = ("#define RUN_CASE(f) RUN_TEST(f)\n"
            "static void test_an_spi_transfer_is_full_duplex(void)\n{\n}\n\n"
            "int main(void)\n{\n    UNITY_BEGIN();\n    %s(test_an_spi_transfer_is_full_duplex);\n"
            "    return UNITY_END();\n}\n")

    def test_a_registration_through_a_wrapping_macro_is_accepted(self):
        # RUN_CASE(test_x) runs test_x, but neither RUN_TEST(
        # nor test_x( appears in main.
        self.define_bus_test(self.WRAP % "RUN_CASE")
        self.assertPasses()
        out = self.ran("test_bus", "test/unit/test_bus.c:9:test_an_spi_transfer_is_full_duplex:PASS\n")
        self.assertPasses(ran=[out])
        # A macro wrapping the wrapper, defined in an included header.
        self.write("test/unit/wrap.h", "#define CASE(n, f) \\\n    RUN_CASE(f)\n")
        self.define_bus_test('#include "wrap.h"\n' + (self.WRAP % "CASE").replace(
            "CASE(test_an", "CASE(1, test_an"))
        self.assertPasses(ran=[out])
        # A macro that does not register its argument proves nothing.
        self.define_bus_test(self.WRAP.replace("RUN_TEST(f)", "(void)f") % "RUN_CASE")
        self.assertMiss("test_an_spi_transfer_is_full_duplex")
        self.assertMiss("test_an_spi_transfer_is_full_duplex", ran=[out])


class TestRealTree(unittest.TestCase):
    def test_every_test_the_docs_cite_exists_and_is_registered(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
            rc = dcc.main(["--root", ROOT])
        self.assertEqual(0, rc, out.getvalue())


if __name__ == "__main__":
    unittest.main()
