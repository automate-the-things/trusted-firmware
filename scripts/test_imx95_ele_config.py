# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for what CRYPTO=ele builds on frdm-imx95-m7 (make scripts-test; #1440).

The enclave tier has no public key to give yet, no provisioning backend and no
tamper-response engine. These tests read what make decides for the row, and
preprocess the command table with the flags it gives, without building an
image. The board and file names are literals, as the caller types them.
"""

import os
import subprocess
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)

BOARD = "BOARD=frdm-imx95-m7"
CERT = {"src/caps/alias.c", "src/caps/csr.c"}
CERT_COMMANDS = {"ATTEST_CERT", "ATTEST_CSR"}
ENGINE = "src/core/hsm_engine.c"

# The command names and the CAPS bitmap, as the image's own headers give them.
# The board's header goes in as the image's does, so a flag it turns off and a
# flag make turns on meet here as they do in a firmware object.
TABLE = """
#include "tfw/config.h"
#define TFW_CMD_ENTRY(id, NAME, handler, lo, hi) command NAME
#include "commands.def"
"""
BITMAP = """
#include "tfw/config.h"
_Static_assert((TFW_FEATURE_BITMAP &
                ((1uL << TFW_CAPBIT_ALIAS_CERT) | (1uL << TFW_CAPBIT_ATTEST_CSR))) == 0u,
               "CAPS names a certificate command");
_Static_assert((TFW_FEATURE_BITMAP & (1uL << TFW_CAPBIT_ATTEST)) != 0u, "CAPS has no ATTEST");
"""


def make(*args):
    """Run make in the repository, quietly; return (rc, stdout + stderr)."""
    p = subprocess.run(
        ["make", "-s", "--no-print-directory", *args],
        cwd=REPO, capture_output=True, text=True, check=False)
    return p.returncode, p.stdout + p.stderr


class Ele(unittest.TestCase):
    def read(self, *args):
        """The words make prints; the configuration must be accepted."""
        rc, out = make(*args)
        self.assertEqual(rc, 0, out)
        return out.split()

    def refused(self, *args):
        """make's own error; the configuration must be refused as it is read."""
        rc, out = make(*args)
        self.assertNotEqual(rc, 0, out)
        self.assertIn("***", out)
        return out

    def compile(self, source, *flags):
        """Run the host compiler over `source` with the ele row's flags."""
        defs = self.read("feature-defs", BOARD, "CRYPTO=ele")
        p = subprocess.run(
            [os.environ.get("CC", "cc"), "-std=c11", "-Werror", *flags, "-Iinclude", "-Isrc/core",
             "-Iboards/frdm-imx95-m7", '-DTFW_BOARD_HEADER="board_profile.h"', *defs,
             "-xc", "-"],
            cwd=REPO, input=source, capture_output=True, text=True, check=False)
        self.assertEqual(p.returncode, 0, p.stderr)
        return p.stdout

    def test_no_certificate_source_is_linked(self):
        srcs = set(self.read("firmware-srcs", BOARD, "CRYPTO=ele"))
        self.assertIn("src/crypto/ele/provider.c", srcs)
        self.assertEqual(srcs & CERT, set())

    def test_no_certificate_command_is_in_the_table(self):
        lines = self.compile(TABLE, "-E", "-P").splitlines()
        names = {ln.split()[1] for ln in lines if ln.startswith("command ")}
        self.assertIn("ATTEST", names)
        self.assertEqual(names & CERT_COMMANDS, set())

    def test_no_certificate_bit_is_in_caps(self):
        self.compile(BITMAP, "-fsyntax-only")

    def test_the_other_architecture_tiers_keep_the_certificate(self):
        for board, tier in (("stm32h573i-dk", "stm32h5"), ("frdm-mcxn947", "enclave"),
                            ("esp32p4-poe", "hmac-p256")):
            with self.subTest(board=board, tier=tier):
                srcs = set(self.read("firmware-srcs", "BOARD=" + board, "CRYPTO=" + tier))
                self.assertEqual(srcs & CERT, CERT)

    def test_there_is_no_provisioning_backend(self):
        self.assertEqual(self.read("provision-backend", BOARD, "CRYPTO=ele"), ["none"])
        self.assertEqual(self.read("provision-backend", BOARD, "CRYPTO=soft"), ["yes"])

    def test_a_provisioning_image_is_refused(self):
        out = self.refused("firmware-srcs", BOARD, "CRYPTO=ele", "PROVISION=1")
        self.assertIn("PROVISION=1 has no backend on CRYPTO=ele", out)

    def test_the_tamper_response_engine_is_refused(self):
        out = self.refused("firmware-srcs", BOARD, "CRYPTO=ele", "HSM=1")
        self.assertIn("HSM=1 needs CRYPTO=soft", out)

    def test_the_soft_tier_keeps_the_tamper_response_engine(self):
        # CRYPTO unset is soft too: make reads the profile before its default.
        for tier in (["CRYPTO=soft"], []):
            with self.subTest(tier=tier):
                self.assertIn(ENGINE, self.read("firmware-srcs", BOARD, "HSM=1", *tier))


if __name__ == "__main__":
    unittest.main()
