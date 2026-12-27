# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""scripts/file_digests.py: the files a tool's words name, response files
split as binutils splits them (review #1659 round 13)."""

import hashlib
import os
import re
import shutil
import string
import subprocess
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

    def test_a_launchers_option_terminator_ends_no_objcopy_option(self):
        # Review #1682: "env -- objcopy --add-section ..." runs objcopy with
        # every word after its name, so the launcher's "--" and the
        # launcher's own options are none of objcopy's.
        prog = self._file("avr-objcopy", "#!/bin/sh\n")
        data = self._file("p.bin", "four")
        want = [(hashlib.sha256(b"four").hexdigest(), data)]
        flags = ["-O", "ihex", "--add-section", ".x=" + data]
        for launcher in (["env", "--"], ["env", "--", "A=b"], ["env", "-u", "HOME", "--"],
                         ["env", "-uFOO"], ["env", "--unset", "HOME", "--", "A=/x/objcopy"],
                         ["env", "--", "env", "--"], ["nice", "-n", "5", "--"], ["ccache"]):
            with self.subTest(launcher=launcher):
                self.assertEqual(want, file_digests.digests(launcher + [prog] + flags))
        # A wrapper of another name behind env, then objcopy's own "--".
        tool = self._file("tool", "#!/bin/sh\n")
        self.assertEqual(want, file_digests.digests(["env", "--", tool] + flags))
        self.assertEqual([], file_digests.digests(["env", "--", prog, "--"] + flags))

    def test_no_word_behind_a_wrapper_is_passed_over(self):
        # Review #1705: a wrapper of another name passes its words on, so a
        # word named objcopy there may be an option's argument and the option
        # before it a real one; a "--" there may be the wrapper's own.
        prog = self._file("objcopy", "names\n")
        tool = self._file("wrap", "#!/bin/sh\n")
        data = self._file("p.bin", "six")
        want = (hashlib.sha256(b"six").hexdigest(), data)
        names = (hashlib.sha256(b"names\n").hexdigest(), prog)
        resp = self._file("r.rsp", "--add-section .x=%s" % data)
        for words in ([tool, "--add-section", ".x=" + data, "-j", "objcopy"],
                      [tool, "--add-section=.x=" + data, "--rename-section", prog],
                      [tool, "@" + resp, "-j", "objcopy"],
                      ["nice", "--", tool, "--add-section", ".x=" + data],
                      ["env", "--", tool, "--add-section", ".x=" + data, "-j", prog]):
            with self.subTest(words=words):
                self.assertEqual(1, file_digests.digests(words).count(want))
        self.assertEqual([names], file_digests.digests([tool, "--strip-symbols", prog]))
        # Behind objcopy by name nothing is guessed: "-j" takes the word.
        self.assertEqual([], file_digests.digests(
            ["env", prog, "-j", "--add-section=.x=" + data]))

    def test_an_options_argument_is_never_an_option(self):
        # Review #1682: objcopy takes the word after an option that wants an
        # argument as that argument, whatever it looks like; the option after
        # it is still read.
        data = self._file("p.bin", "five")
        missing = "--strip-symbols=" + os.path.join(self.d, "missing")
        want = [(hashlib.sha256(b"five").hexdigest(), data)]
        for words in (["--prefix-symbols", missing], ["--redefine-sym", missing],
                      ["--prefix-sy", missing], ["--dump-section", missing],
                      ["--strip-symbol", missing], ["-N", missing], ["-pN", missing],
                      ["-R", "--"], ["--only-section", "--"], ["-j", "--add-section"],
                      ["-Oihex"], ["-i", "--"], ["--interleave"], ["-pS"], ["--weaken"]):
            with self.subTest(words=words):
                self.assertEqual(want, file_digests.digests(
                    ["objcopy"] + words + ["--add-section", ".x=" + data]))
        # An attached argument takes no further word.
        for words in (["--prefix-symbols=x"], ["-Nx"]):
            with self.subTest(words=words):
                self.assertEqual(want, file_digests.digests(
                    ["objcopy"] + words + ["--add-section=.x=" + data]))

    def test_the_option_tables_are_objcopys(self):
        # Which options want an argument is asked of the installed objcopy,
        # each option given alone; one this objcopy does not know is passed.
        tool = shutil.which("avr-objcopy") or shutil.which("objcopy")
        if tool is None:
            self.skipTest("no objcopy")

        def wants(word):
            err = subprocess.run([tool, word], capture_output=True, text=True, check=False,
                                 env=dict(os.environ, LC_ALL="C")).stderr
            if "unrecognized option" in err or "invalid option" in err:
                return None
            return "requires an argument" in err

        takes = file_digests.SECTION_FILE_OPTS + file_digests.FILE_OPTS + file_digests.ARG_OPTS
        for opts, want in ((takes, True), (file_digests.NO_ARG_OPTS, False)):
            for opt in opts:
                with self.subTest(opt=opt):
                    self.assertIn(wants("--" + opt), (want, None))
        self.assertEqual(sorted(file_digests.SHORT_ARG_OPTS),
                         sorted(c for c in string.ascii_letters if wants("-" + c)))
        listed = subprocess.run([tool, "--help"], capture_output=True, text=True, check=True).stdout
        self.assertEqual(set(), set(re.findall(r" --([a-z][\w-]+)", listed))
                         - set(takes) - set(file_digests.NO_ARG_OPTS))

    def test_a_file_an_option_names_that_cannot_be_read_fails(self):
        missing = os.path.join(self.d, "missing.bin")
        for words in (["--add-section", ".x=" + missing], ["--keep-symbols=" + missing],
                      ["--add-section", ".x"], ["--strip-symbols"]):
            with self.subTest(words=words):
                self.assertEqual(1, file_digests.main(words))


if __name__ == "__main__":
    unittest.main()
