#!/usr/bin/env python3
"""Tests for scripts/efuse_summary.py (#618 slice 7a).

The fixtures are written by hand in the shapes esptool v4 (`espefuse.py`) and
v5 (`espefuse`) print `summary` in. Every value is made up: the MAC is a
locally administered 02:00:… address, the keys are zero, and no chip id,
serial or port is a real one.
"""

import contextlib
import hashlib
import importlib.util
import io
import os
import tempfile
import unittest

_spec = importlib.util.spec_from_file_location(
    "efuse_summary", os.path.join(os.path.dirname(os.path.abspath(__file__)), "efuse_summary.py"))
efuse_summary = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(efuse_summary)

# esptool v4 on an esp32c3: a value can sit on the line after its field.
V4_C3 = """\
espefuse.py v4.7.0
Connecting....
Detecting chip type... ESP32-C3

=== Run "summary" command ===
EFUSE_NAME (Block) Description  = [Meaningful Value] [Readable/Writeable] (Hex Value)
----------------------------------------------------------------------------------------
Config fuses:
WR_DIS (BLOCK0)                                    Disable programming of individual eFuses           = 0 R/W (0x00000000)
RD_DIS (BLOCK0)                                    Disable reading from BlOCK4-10                     = 0 R/W (0b0000000)

Identity fuses:
MAC (BLOCK1)                                       MAC address
   = 02:00:00:00:00:01 (OK) R/W
OPTIONAL_UNIQUE_ID (BLOCK2)                        Optional unique 128-bit ID
   = 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 R/W

Security fuses:
SECURE_BOOT_EN (BLOCK0)                            Represents whether secure boot is enabled or disab = False R/W (0b0)
                                                   led
SECURE_VERSION (BLOCK0)                            Secure version (used by ESP-IDF anti-rollback feat = 0 R/W (0x0000)
                                                   ure)
BLOCK_KEY0 (BLOCK4)
  Purpose: USER
               Key0 or user data
   = 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 R/W
"""

# esptool v5 on an esp32p4: a different banner, the same table.
V5_P4 = """\
espefuse v5.6.0
Connecting....
Connected to ESP32-P4 on PORT:
Chip type:          ESP32-P4 (revision v3.2)
Features:           High-Performance MCU
Crystal frequency:  40MHz
MAC:                02:00:00:00:00:02

=== Run "summary" command ===
EFUSE_NAME (Block) Description  = [Meaningful Value] [Readable/Writeable] (Hex Value)
----------------------------------------------------------------------------------------
Config fuses:
WR_DIS (BLOCK0)                                    Disable programming of individual eFuses           = 0 R/W (0x00000000)
KEY_PURPOSE_0 (BLOCK0)                             Represents the purpose of Key0                     = USER R/W (0x0)

Identity fuses:
MAC (BLOCK1)                                       MAC address
   = 02:00:00:00:00:02 (OK) R/W

Security fuses:
SPI_BOOT_CRYPT_CNT (BLOCK0)                        Enables flash encryption when 1 or 3 bits are set  = Disable R/W (0b000)
SECURE_VERSION (BLOCK0)                            Represents the version used by ESP-IDF anti-rollba = 0 R/W (0x0000)
                                                   ck feature
BLOCK_KEY0 (BLOCK4)                                Key0 or user data
   = 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 R/W
"""

# esptool v4 on a classic ESP32: the key blocks are fields named BLOCK1, BLOCK2
# and BLOCK3. Each block holds a different made-up pattern so a leak is seen.
V4_ESP32 = """\
espefuse.py v4.7.0
Connecting....
Detecting chip type... ESP32

=== Run "summary" command ===
EFUSE_NAME (Block) Description  = [Meaningful Value] [Readable/Writeable] (Hex Value)
----------------------------------------------------------------------------------------
Config fuses:
WR_DIS (BLOCK0)                                    Efuse write disable mask                           = 0 R/W (0x0000)
RD_DIS (BLOCK0)                                    Disable reading from BlOCK1-3                      = 0 R/W (0x0)

Flash Encryption fuses:
FLASH_CRYPT_CNT (BLOCK0)                           Flash encryption is enabled if this field has an o = 0 R/W (0b0000000)
                                                   dd number of bits set

Security fuses:
BLOCK1 (BLOCK1)                                    Flash encryption key
   = 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 11 R/W
BLOCK2 (BLOCK2)                                    Security boot key
   = 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 22 R/W
BLOCK3 (BLOCK3)                                    Variable Block 3
   = 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 33 R/W
"""

FIXTURES = {"v4": V4_C3, "v5": V5_P4}


def write(d, name, text):
    path = os.path.join(d, name)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)
    return path


class Parse(unittest.TestCase):
    def test_both_shapes_parse_into_their_fields(self):
        s = efuse_summary.parse(V4_C3)
        self.assertEqual(s.chip, "esp32c3")
        self.assertEqual(list(s.fields), ["WR_DIS", "RD_DIS", "MAC", "OPTIONAL_UNIQUE_ID",
                                          "SECURE_BOOT_EN", "SECURE_VERSION", "BLOCK_KEY0"])
        self.assertEqual(s.fields["SECURE_VERSION"],
                         efuse_summary.Field("SECURE_VERSION", "0", "R/W", "0x0000"))
        self.assertEqual(s.fields["MAC"].value, "02:00:00:00:00:01 (OK)")
        s = efuse_summary.parse(V5_P4)
        self.assertEqual(s.chip, "esp32p4")
        self.assertEqual(s.fields["KEY_PURPOSE_0"].value, "USER")
        self.assertEqual(s.fields["SPI_BOOT_CRYPT_CNT"],
                         efuse_summary.Field("SPI_BOOT_CRYPT_CNT", "Disable", "R/W", "0b000"))
        self.assertEqual(s.fields["BLOCK_KEY0"].hex, None)

    def test_a_read_protected_value_keeps_its_protection(self):
        text = V5_P4.replace("00 00 00 00 R/W\n", "?? ?? ?? ?? -/-\n")
        self.assertEqual(efuse_summary.parse(text).fields["BLOCK_KEY0"].protection, "-/-")

    def test_a_truncated_summary_fails_and_never_parses_as_empty(self):
        cut_mid_line = V4_C3[:V4_C3.index("(0x0000)")]
        cut_before_value = V4_C3[:V4_C3.index("   = 00 00")]
        cut_after_header = V4_C3[:V4_C3.index("Config fuses:")]
        banner_only = V5_P4[:V5_P4.index("=== Run")]
        for name, text in (("mid line", cut_mid_line), ("before value", cut_before_value),
                           ("after header", cut_after_header), ("banner only", banner_only),
                           ("empty", "")):
            with self.subTest(name), self.assertRaises(efuse_summary.SummaryError):
                efuse_summary.parse(text)

    def test_a_field_named_twice_is_refused(self):
        line = "WR_DIS (BLOCK0)                                    Disable programming of individual eFuses           = 0 R/W (0x00000000)\n"
        with self.assertRaises(efuse_summary.SummaryError):
            efuse_summary.parse(V5_P4 + line)


class Diff(unittest.TestCase):
    def test_identical_summaries_diff_clean(self):
        for shape, text in FIXTURES.items():
            with self.subTest(shape):
                self.assertEqual(efuse_summary.diff(efuse_summary.parse(text),
                                                    efuse_summary.parse(text)), [])

    def test_a_banner_only_change_diffs_clean(self):
        after = (V5_P4.replace("Connecting....", "Connecting..")
                 .replace("v5.6.0", "v5.7.0").replace("on PORT:", "on OTHER-PORT:"))
        self.assertNotEqual(after, V5_P4)
        self.assertEqual(efuse_summary.diff(efuse_summary.parse(V5_P4),
                                            efuse_summary.parse(after)), [])

    def test_a_changed_secure_version_is_reported_by_name(self):
        after = V4_C3.replace("= 0 R/W (0x0000)", "= 1 R/W (0x0001)")
        lines = efuse_summary.diff(efuse_summary.parse(V4_C3), efuse_summary.parse(after))
        self.assertEqual(lines, ["SECURE_VERSION: 0 R/W (0x0000) -> 1 R/W (0x0001)"])

    def test_a_changed_mac_is_reported_by_name_without_its_value(self):
        after = V4_C3.replace("02:00:00:00:00:01", "02:00:00:00:00:09")
        lines = efuse_summary.diff(efuse_summary.parse(V4_C3), efuse_summary.parse(after))
        self.assertEqual(lines, ["MAC: changed (value not printed)"])
        self.assertNotIn("02:00", "\n".join(lines))

    def test_no_sensitive_value_is_ever_printed(self):
        after = (V4_C3.replace("02:00:00:00:00:01", "02:00:00:00:00:09")
                 .replace("00 00 00 00 R/W\n", "ab ab ab ab -/-\n"))
        lines = "\n".join(efuse_summary.diff(efuse_summary.parse(V4_C3),
                                             efuse_summary.parse(after)))
        for name in ("MAC", "OPTIONAL_UNIQUE_ID", "BLOCK_KEY0"):
            self.assertIn(name + ": changed (value not printed)", lines)
        for value in ("02:00", "00 00", "ab ab", "-/-"):
            self.assertNotIn(value, lines)

    def test_a_field_on_one_side_only_is_reported(self):
        after = V5_P4.replace("KEY_PURPOSE_0 (BLOCK0)", "KEY_PURPOSE_1 (BLOCK0)")
        lines = efuse_summary.diff(efuse_summary.parse(V5_P4), efuse_summary.parse(after))
        self.assertEqual(lines, ["KEY_PURPOSE_0: only in the first", "KEY_PURPOSE_1: only in the second"])

    def test_a_changed_protection_is_reported(self):
        after = V5_P4.replace("= USER R/W (0x0)", "= USER R/- (0x0)")
        lines = efuse_summary.diff(efuse_summary.parse(V5_P4), efuse_summary.parse(after))
        self.assertEqual(lines, ["KEY_PURPOSE_0: USER R/W (0x0) -> USER R/- (0x0)"])


class ClassicKeyBlocks(unittest.TestCase):
    """The classic ESP32 names its key blocks BLOCK1/2/3 (#1482)."""

    KEYS = ("11 11", "22 22", "33 33")

    def test_the_classic_key_blocks_are_sensitive_by_whole_name(self):
        for name in ("BLOCK1", "BLOCK2", "BLOCK3"):
            self.assertTrue(efuse_summary.sensitive(name), name)
        for name in ("BLOCK0", "BLOCK4", "BLOCK10", "BLOCK1_X", "XBLOCK1", "RD_DIS", "FLASH_CRYPT_CNT"):
            self.assertFalse(efuse_summary.sensitive(name), name)

    def test_parse_never_prints_a_classic_key_block(self):
        with tempfile.TemporaryDirectory() as d:
            rc, out, _ = CommandLine.run_main(self, "parse", write(d, "esp32.txt", V4_ESP32))
        self.assertEqual(rc, 0)
        for name in ("BLOCK1", "BLOCK2", "BLOCK3"):
            self.assertIn(f"{name} = (value not printed) R/W\n", out)
        for value in self.KEYS:
            self.assertNotIn(value, out)
        # The BLOCK0 fields are not secrets and are still shown.
        self.assertIn("WR_DIS = 0 R/W (0x0000)\n", out)
        self.assertIn("FLASH_CRYPT_CNT = 0 R/W (0b0000000)\n", out)

    def test_a_changed_classic_key_block_is_diffed_by_name_only(self):
        after = (V4_ESP32.replace("11 11 R/W", "aa aa -/-").replace("22 22 R/W", "bb bb -/-")
                 .replace("33 33 R/W", "cc cc -/-")
                 .replace("= 0 R/W (0b0000000)", "= 1 R/W (0b0000001)"))
        lines = efuse_summary.diff(efuse_summary.parse(V4_ESP32), efuse_summary.parse(after))
        self.assertEqual(lines, ["FLASH_CRYPT_CNT: 0 R/W (0b0000000) -> 1 R/W (0b0000001)",
                                 "BLOCK1: changed (value not printed)",
                                 "BLOCK2: changed (value not printed)",
                                 "BLOCK3: changed (value not printed)"])
        text = "\n".join(lines)
        for value in self.KEYS + ("aa aa", "bb bb", "cc cc", "-/-"):
            self.assertNotIn(value, text)


class Floor(unittest.TestCase):
    def test_the_secure_version_is_the_floor_on_the_c3_and_the_p4(self):
        for shape, text in FIXTURES.items():
            with self.subTest(shape):
                self.assertEqual(efuse_summary.floor(efuse_summary.parse(text)), "0")
        after = V5_P4.replace("= 0 R/W (0x0000)", "= 3 R/W (0x0003)")
        self.assertEqual(efuse_summary.floor(efuse_summary.parse(after)), "3")

    def test_an_unknown_chip_floor_is_unknown(self):
        other = V4_C3.replace("ESP32-C3", "ESP32-H2")
        self.assertEqual(efuse_summary.floor(efuse_summary.parse(other)), "unknown")
        unnamed = V4_C3.replace("Detecting chip type... ESP32-C3\n", "")
        self.assertEqual(efuse_summary.floor(efuse_summary.parse(unnamed)), "unknown")
        self.assertEqual(efuse_summary.floor(efuse_summary.parse(unnamed), "esp32c3"), "0")

    def test_a_known_chip_without_the_field_is_refused(self):
        lines = V5_P4.splitlines(keepends=True)
        i = next(n for n, line in enumerate(lines) if line.startswith("SECURE_VERSION"))
        with self.assertRaises(efuse_summary.SummaryError):
            efuse_summary.floor(efuse_summary.parse("".join(lines[:i] + lines[i + 2:])))


class CommandLine(unittest.TestCase):
    def test_floor_prints_the_value_or_unknown(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(self.run_main("floor", write(d, "p4.txt", V5_P4)), (0, "0\n", ""))
            other = write(d, "h2.txt", V5_P4.replace("ESP32-P4", "ESP32-H2"))
            rc, out, err = self.run_main("floor", other)
            self.assertEqual((rc, out), (1, "unknown\n"))
            self.assertIn("esp32h2", err)
            self.assertEqual(self.run_main("floor", "--chip", "esp32p4", other), (0, "0\n", ""))

    def test_hash_prints_the_sha256_of_the_file_as_written(self):
        with tempfile.TemporaryDirectory() as d:
            path = write(d, "s.txt", V4_C3)
            rc, out, _ = self.run_main("hash", path)
            self.assertEqual((rc, out),
                             (0, f"{hashlib.sha256(V4_C3.encode()).hexdigest()}  {path}\n"))
            rc, out, _ = self.run_main("hash", write(d, "cut.txt", V4_C3[:-1]))
            self.assertEqual((rc, out), (2, ""))

    def run_main(self, *argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = efuse_summary.main(list(argv))
        return rc, out.getvalue(), err.getvalue()

    def test_diff_exits_0_when_clean_and_1_when_a_field_differs(self):
        with tempfile.TemporaryDirectory() as d:
            a = write(d, "before.txt", V4_C3)
            b = write(d, "after.txt", V4_C3.replace("Connecting....", "Connecting."))
            self.assertEqual(self.run_main("diff", a, b), (0, "", ""))
            c = write(d, "changed.txt", V4_C3.replace("02:00:00:00:00:01", "02:00:00:00:00:09"))
            rc, out, _ = self.run_main("diff", a, c)
            self.assertEqual((rc, out), (1, "MAC: changed (value not printed)\n"))

    def test_parse_prints_fields_without_sensitive_values(self):
        with tempfile.TemporaryDirectory() as d:
            rc, out, _ = self.run_main("parse", write(d, "s.txt", V4_C3))
        self.assertEqual(rc, 0)
        self.assertIn("SECURE_VERSION = 0 R/W (0x0000)\n", out)
        self.assertIn("MAC = (value not printed) R/W\n", out)
        self.assertNotIn("02:00", out)

    def test_a_truncated_or_missing_file_exits_2_and_says_why(self):
        with tempfile.TemporaryDirectory() as d:
            a = write(d, "a.txt", V4_C3)
            cut = write(d, "cut.txt", V4_C3[:V4_C3.index("   = 00 00")])
            rc, out, err = self.run_main("diff", a, cut)
            self.assertEqual((rc, out), (2, ""))
            self.assertIn("cut.txt", err)
            rc, _, err = self.run_main("parse", os.path.join(d, "missing.txt"))
            self.assertEqual(rc, 2)
            self.assertIn("missing.txt", err)


if __name__ == "__main__":
    unittest.main()
