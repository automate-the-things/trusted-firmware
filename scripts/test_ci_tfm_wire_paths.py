#!/usr/bin/env python3
"""The TF-M job's TFM_PATHS filter selects the QEMU wire run's inputs (#1614).

The preflight step greps the changed files against TFM_PATHS; a PR that
touches only an input the filter misses leaves the tfm output false and the
QEMU wire suite does not run. scripts/tfm-qemu-wire-ci.sh builds tfwctl
(sdk/go/cmd/tfwctl/ through mk/go.mk), the firmware dispatch (mk/firmware.mk)
and drives test/integration/cortex-m/qemu_tfm_wire_test.sh, which runs
test/integration/cortex-m/qmp_pty.py. The target then runs
scripts/tfm-wire-layers.sh, which runs test/tfm/change_secure_byte.py.

    W1  TFM_PATHS selects each wire-run input
    W2  every literal file TFM_PATHS names exists

    python3 scripts/test_ci_tfm_wire_paths.py
"""

import os
import re
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
CI = os.path.join(REPO, ".github", "workflows", "ci.yml")

WIRE_INPUTS = (
    "mk/firmware.mk",
    "mk/go.mk",
    "sdk/go/cmd/tfwctl/main.go",
    "test/integration/cortex-m/qmp_pty.py",
    "test/integration/cortex-m/qemu_tfm_wire_test.sh",
    "scripts/tfm-qemu-wire-ci.sh",
    "scripts/tfm-wire-layers.sh",
    "test/tfm/change_secure_byte.py",
    "scripts/test_qemu_tfm_wire_args.py",
)


def tfm_paths():
    with open(CI, encoding="utf-8") as f:
        text = f.read()
    m = re.search(r"(?m)^\s+TFM_PATHS: '(.*)'$", text)
    if m is None:
        raise AssertionError("ci.yml has no TFM_PATHS line")
    # A single-quoted YAML scalar: '' is a literal quote, backslashes are literal.
    return m.group(1).replace("''", "'")


class TfmWirePaths(unittest.TestCase):
    def test_w1_selects_wire_inputs(self):
        rx = re.compile(tfm_paths())
        for path in WIRE_INPUTS:
            with self.subTest(path=path):
                self.assertIsNotNone(rx.search(path), path + " not in TFM_PATHS")

    def test_w2_named_files_exist(self):
        rx = tfm_paths()
        # The outer group alone comes off: the last alternative keeps its own $.
        checked = 0
        for alt in re.sub(r"\)\$?$", "", rx.removeprefix("^(")).split("|"):
            if not re.fullmatch(r"[\w/.\\-]+\\\.[a-z]+\$", alt):
                continue  # a prefix or a grouped alternative
            path = alt.rstrip("$").replace("\\", "")
            checked += 1
            with self.subTest(path=path):
                self.assertTrue(os.path.exists(os.path.join(REPO, path)), path)
        self.assertGreater(checked, 0, "TFM_PATHS names no literal file: " + rx)


if __name__ == "__main__":
    unittest.main()
