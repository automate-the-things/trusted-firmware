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
import tempfile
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

# The $(MAKE) of a check: it logs each question, gives this board's rows as the
# whole matrix, with one more that make accepts only with the row's own
# variable, and lets make answer the rest. ANSWER=failed or ANSWER=empty breaks
# provision-backend for the soft tier.
SUB_MAKE = """#!/bin/sh
echo "$*" >> "$LOG"
case "$*" in
*firmware-matrix-list*)
    echo "frdm-imx95-m7 soft"
    echo "frdm-imx95-m7 ele"
    echo "frdm-imx95-m7 soft HSM=1"
    echo "mps2-an505 optiga I2C=1"
    exit 0 ;;
*provision-backend*CRYPTO=soft*)
    case "$ANSWER" in
    failed) echo yes; exit 2 ;;
    empty) exit 0 ;;
    esac ;;
esac
exec env -u MAKEFLAGS -u MFLAGS make "$@"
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


class BakeCheck(unittest.TestCase):
    """platform-bake-no-link-check over this board's rows."""

    def check(self, answer=""):
        """Run the check; return (rc, output, the firmware-srcs questions)."""
        with tempfile.TemporaryDirectory() as d:
            sub, log = os.path.join(d, "make"), os.path.join(d, "log")
            with open(sub, "w", encoding="utf-8") as f:
                f.write(SUB_MAKE)
            os.chmod(sub, 0o755)
            p = subprocess.run(
                ["make", "-s", "--no-print-directory", "platform-bake-no-link-check", "MAKE=" + sub],
                cwd=REPO, env={**os.environ, "LOG": log, "ANSWER": answer},
                capture_output=True, text=True, check=False)
            with open(log, encoding="utf-8") as f:
                asked = [ln.split("firmware-srcs ", 1)[1].strip() for ln in f if "firmware-srcs " in ln]
        return p.returncode, p.stdout + p.stderr, asked

    def test_it_passes_with_a_tier_that_has_no_backend(self):
        rc, out, asked = self.check()
        self.assertEqual(rc, 0, out)
        ele = [q for q in asked if "CRYPTO=ele" in q]
        self.assertIn(BOARD + " CRYPTO=ele PROVISION=0 ETH=0", ele)
        self.assertEqual([q for q in ele if "PROVISION=1" in q], [])

    def test_it_lists_the_provisioning_image_of_a_tier_with_a_backend(self):
        _, out, asked = self.check()
        for provision in ("PROVISION=0", "PROVISION=1"):
            self.assertIn(f"{BOARD} CRYPTO=soft {provision} ETH=0", asked, out)

    def test_it_fails_when_the_backend_query_fails(self):
        rc, out, _ = self.check("failed")
        self.assertNotEqual(rc, 0, out)
        self.assertIn("provision-backend gave no answer for frdm-imx95-m7 soft", out)

    def test_it_fails_when_the_backend_query_prints_nothing(self):
        rc, out, _ = self.check("empty")
        self.assertNotEqual(rc, 0, out)
        self.assertIn("provision-backend gave no answer for frdm-imx95-m7 soft", out)


if __name__ == "__main__":
    unittest.main()
