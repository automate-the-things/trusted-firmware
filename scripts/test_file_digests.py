# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""scripts/file_digests.py: the files a tool's words name, response files
split as binutils splits them (review #1659 round 13)."""

import hashlib
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import file_digests  # noqa: E402


class BuildargvTest(unittest.TestCase):
    def test_quotes_and_backslashes(self):
        self.assertEqual(["a b", "c d", "e f", "g'h", 'i"j', "", "k"],
                         file_digests.buildargv(
                             "'a b' \"c d\" e\\ f \"g'h\" 'i\"j' '' \\k\n"))

    def test_a_backslash_escapes_inside_quotes(self):
        self.assertEqual(['a"b', "c\\d"], file_digests.buildargv('"a\\"b" \'c\\\\d\''))

    def test_white_space_separates(self):
        self.assertEqual(["x", "y", "z"], file_digests.buildargv("  x\ty\n\nz  "))


class DigestsTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.d = tmp.name

    def _file(self, name, body):
        p = os.path.join(self.d, name)
        with open(p, "w") as f:
            f.write(body)
        return p

    def test_a_quoted_name_in_a_response_file_is_one_file(self):
        data = self._file("a payload.bin", "one")
        resp = self._file("r.rsp", "--add-section '.x=%s'\n" % data)
        got = file_digests.digests(["@" + resp])
        self.assertIn((hashlib.sha256(b"one").hexdigest(), data), got)

    def test_a_nested_response_file_and_an_assignment(self):
        data = self._file("p.bin", "two")
        inner = self._file("inner.rsp", "--update-section=.y=%s" % data)
        outer = self._file("outer.rsp", '"@%s"' % inner)
        paths = [p for _, p in file_digests.digests(["@" + outer])]
        self.assertIn(inner, paths)
        self.assertIn(data, paths)

    def test_response_files_nested_too_deep_fail(self):
        loop = os.path.join(self.d, "loop.rsp")
        self._file("loop.rsp", "@" + loop)
        with self.assertRaises(ValueError):
            file_digests.digests(["@" + loop])
        self.assertEqual(1, file_digests.main(["@" + loop]))

    def test_a_payload_name_holding_an_equals_sign(self):
        # Review #1659 round 14: objcopy splits NAME=FILE at the first "=",
        # so FILE may hold one; the file it reads is digested in each form.
        data = self._file("a=b.bin", "three")
        want = (hashlib.sha256(b"three").hexdigest(), data)
        for words in (["--add-section=.x=" + data], ["--add-section", ".x=" + data],
                      ["--update-section=.x=" + data], ["--add-sec", ".x=" + data]):
            with self.subTest(words=words):
                self.assertEqual([want], file_digests.digests(words))

    def test_only_a_file_an_option_reads_is_an_input(self):
        # Review #1659 round 14: the program, a launcher, an operand, an
        # option's non-file value and a file objcopy writes (--dump-section)
        # are no input, even where the word names an existing file.
        prog = self._file("objcopy", "#!/bin/sh\n")
        out = self._file("out.bin", "old output")
        ihex = self._file("ihex", "a file named like a value")
        sym = self._file("sym", "a file named like a symbol")
        words = ["env", prog, "-O", ihex, "--dump-section", ".x=" + out,
                 "--dump-section=.y=" + out, "--strip-symbol", sym, "--weaken", sym,
                 "--pad-to", "0x10", "--", "--strip-symbols=" + sym]
        self.assertEqual([], file_digests.digests(words))
        self.assertEqual([(hashlib.sha256(b"a file named like a symbol").hexdigest(), sym)],
                         file_digests.digests(["--strip-symbols", sym]))

    def test_a_file_an_option_names_that_cannot_be_read_fails(self):
        missing = os.path.join(self.d, "missing.bin")
        for words in (["--add-section", ".x=" + missing], ["--keep-symbols=" + missing],
                      ["--add-section", ".x"], ["--strip-symbols"]):
            with self.subTest(words=words):
                self.assertEqual(1, file_digests.main(words))


if __name__ == "__main__":
    unittest.main()
