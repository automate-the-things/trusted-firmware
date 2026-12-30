# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for test/integration/cortex-m/qemu_wire_test.sh's arguments (make scripts-test).

mk/arch/cortex-m-targets.mk's cortex-m-qemu-wire-run passes the row as the
fourth argument: none for the base row, or store, ab, spi, i2c, tone, onewire,
pulse, pwm or v3. Each run here names `false` as QEMU, so a row the script accepts
gets as far as its first boot and fails there, naming that boot; a row it
refuses ends at the usage line with exit status 2. No QEMU.

The rows each boot runs are read off the same script with stand-ins for QEMU,
make and the pty lookup: make writes down the HW_TEST_RUN it is given.
"""

import os
import re
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
SCRIPT = os.path.join(REPO, "test", "integration", "cortex-m", "qemu_wire_test.sh")
USAGE = "usage: qemu_wire_test.sh <dir> <machine> <board> [store|ab|spi|i2c|tone|onewire|pulse|pwm|v3]\n"

# Each row the recipe passes but pwm, and the first boot the script starts for it.
ROWS = (
    ((), "provisioned"),
    (("store",), "staging"),
    (("ab",), "ab-Info"),
    (("spi",), "spi"),
    (("i2c",), "i2c"),
    (("tone",), "tone"),
    (("onewire",), "onewire"),
    (("pulse",), "pulse"),
    (("v3",), "v3-record"),
)


class TestRows(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        with open(os.path.join(self.dir, "addrs.env"), "w") as f:
            f.write("BOOT_AT=0x10000000\nAPP_AT=0x10010000\n"
                    "PLATFORM_AT=0x10080000\nDEVICEID=00\n")

    def tearDown(self):
        for name in os.listdir(self.dir):
            os.remove(os.path.join(self.dir, name))
        os.rmdir(self.dir)

    def run_script(self, *args):
        env = dict(os.environ, QEMU="false", MAKE="false")
        return subprocess.run([SCRIPT, *args], env=env, capture_output=True,
                              text=True, timeout=30)

    def test_every_row_the_recipe_passes_reaches_its_first_boot(self):
        for row, first in ROWS:
            with self.subTest(row=row):
                got = self.run_script(self.dir, "mps2-an505", "mps2-an505", *row)
                self.assertEqual(got.returncode, 1, got.stderr)
                self.assertNotIn("usage:", got.stderr)
                self.assertIn(f"qemu_wire_test: mps2-an505 {first}: false -M mps2-an505 "
                              "did not start", got.stderr)

    def test_a_row_it_does_not_know_is_refused_with_the_usage_line(self):
        for args in (("bogus",), ("base",), ("spi", "i2c"), ()):
            with self.subTest(args=args):
                lead = (self.dir, "mps2-an505") + (("mps2-an505",) if args else ())
                got = self.run_script(*lead, *args)
                self.assertEqual(got.returncode, 2, got.stderr)
                self.assertEqual(got.stderr, USAGE)


# QEMU: a process that lives until the script stops it, its pid in -pidfile.
QEMU_STUB = """#!/bin/sh
while [ $# -gt 0 ]; do
    if [ "$1" = -pidfile ]; then pidfile=$2; fi
    shift
done
sleep 60 > /dev/null 2>&1 &
echo $! > "${pidfile:?}"
"""
# make: the rows of each hw-test, one line per boot, and beside them the test
# of each cortex-m-qemu-cycle.
MAKE_STUB = """#!/bin/sh
for arg in "$@"; do
    case $arg in
    HW_TEST_RUN=*) echo "${arg#HW_TEST_RUN=}" >> "${ROWS_LOG:?}" ;;
    CYCLE_TEST=*) echo "${arg#CYCLE_TEST=}" >> "${CYCLES_LOG:?}" ;;
    esac
done
"""
# qmp_pty.py's answer: a path that exists.
PYTHON_STUB = "#!/bin/sh\necho /dev/null\n"


class TestRowsOfEachBoot(unittest.TestCase):
    """Issue #283: the mps2-an505's image issues a certificate and a CSR."""

    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)
        with open(os.path.join(self.dir, "addrs.env"), "w") as f:
            f.write("BOOT_AT=0x10000000\nAPP_AT=0x10010000\n"
                    "PLATFORM_AT=0x10080000\nDEVICEID=00\n")
        self.bin = os.path.join(self.dir, "bin")
        os.mkdir(self.bin)
        for name, text in (("qemu", QEMU_STUB), ("make", MAKE_STUB), ("python3", PYTHON_STUB)):
            path = os.path.join(self.bin, name)
            with open(path, "w") as f:
                f.write(text)
            os.chmod(path, 0o755)

    def boots(self, board, *row):
        """The set of rows of each wire boot, in order."""
        log = os.path.join(self.dir, "rows")
        with open(log, "w"):
            pass
        env = dict(os.environ, QEMU=os.path.join(self.bin, "qemu"),
                   MAKE=os.path.join(self.bin, "make"), ROWS_LOG=log,
                   CYCLES_LOG=os.path.join(self.dir, "cycles"),
                   PATH=self.bin + os.pathsep + os.environ["PATH"])
        got = subprocess.run([SCRIPT, self.dir, board, board, *row], env=env,
                             capture_output=True, text=True, timeout=60)
        self.assertEqual(got.returncode, 0, got.stderr)
        with open(log) as f:
            patterns = f.read().splitlines()
        boots = []
        for pattern in patterns:
            match = re.fullmatch(r"\^TestFirmware\(([\w|]+)\)\$", pattern)
            self.assertIsNotNone(match, pattern)
            boots.append(set(match.group(1).split("|")))
        return boots

    NO_ISSUE = {"SoftwareTierStillCannotIssueACertificate", "AttestCSRReportsADeviceThatCannotIssueOne"}
    ISSUES = {"AliasCarriesTheRecordDigest", "AttestCertSignatureVerifiesUnderTheDeviceIDKey",
              "AttestCSRPrintsTheSignatureAsHex"}

    def test_the_an505_finds_the_record_in_its_certificate(self):
        provisioned, blank = self.boots("mps2-an505")
        self.assertLessEqual(self.ISSUES, provisioned)
        self.assertFalse(provisioned & (self.NO_ISSUE | {"RefusesAttestCSRItsCapsLacks"}))
        self.assertEqual(blank, self.NO_ISSUE | {"AttestRefusedUnprovisioned"})

    def test_the_an500_issues_neither_and_refuses_both(self):
        provisioned, blank = self.boots("mps2-an500")
        self.assertLessEqual(self.NO_ISSUE | {"RefusesAttestCSRItsCapsLacks"}, provisioned)
        self.assertFalse(provisioned & self.ISSUES)
        self.assertEqual(blank, {"AttestRefusedUnprovisioned"})

    def test_the_version_3_row_compares_the_record_digest_and_names_the_layers(self):
        self.assertEqual(self.boots("mps2-an505", "v3"), [{"AliasCarriesTheRecordDigest"}])
        with open(os.path.join(self.dir, "cycles")) as f:
            self.assertEqual(f.read().split(), ["TestQEMUVersion3NamesTheRunningFirmware"])

    def test_the_store_row_expects_a_csr_refusal_only_where_caps_lacks_it(self):
        for board, refused in (("mps2-an505", False), ("mps2-an500", True)):
            with self.subTest(board=board):
                staging, = self.boots(board, "store")
                self.assertEqual("RefusesAttestCSRItsCapsLacks" in staging, refused)


if __name__ == "__main__":
    unittest.main()
