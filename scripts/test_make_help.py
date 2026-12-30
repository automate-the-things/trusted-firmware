#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# make help prints the whole text of every "## target: text" line (#608): a
# text with a ": " of its own was cut there, and tfm-flash's lost its refusals.
import re
import subprocess
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
LINE = re.compile(r"^## ([A-Za-z0-9_.-]*): (.*)$", re.M)


def make(*args):
    r = subprocess.run(["make", "-s", "--no-print-directory", *args], cwd=REPO, capture_output=True, text=True,
                       timeout=120, check=False)
    if r.returncode != 0:
        raise AssertionError(r.stderr)
    return r.stdout


class MakeHelp(unittest.TestCase):
    def test_no_text_is_shortened(self):
        printed = set()
        for line in make("help").splitlines():
            m = re.fullmatch(r"  \x1b\[36m(\S+) *\x1b\[0m (.*)", line)
            self.assertIsNotNone(m, line)
            printed.add(m.groups())
        files = make("--eval", "tfw-print-files: ; @echo $(MAKEFILE_LIST)", "tfw-print-files").split()
        written = {m for f in files for m in LINE.findall((REPO / f).read_text())}
        # The case itself: at least one text has a ": " in it.
        self.assertTrue([text for _, text in written if ": " in text])
        self.assertEqual(sorted(written - printed), [])


if __name__ == "__main__":
    unittest.main()
