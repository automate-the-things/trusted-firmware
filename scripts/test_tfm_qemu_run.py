# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Tests of scripts/tfm-qemu-run.sh, the DICE smoke run on QEMU mps2-an521
(row #608, slice 9a): a stub qemu-system-arm records its arguments and prints
what the test asks of it."""

import os
import subprocess
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "tfm-qemu-run.sh")

# The stub: --version prints a version; a run records its arguments, prints
# $STUB_OUT and then sleeps $STUB_SLEEP seconds (QEMU does not exit on its
# own once the image halts).
STUB = """#!/bin/sh
if [ "$1" = --version ]; then echo "QEMU emulator version 8.2.2"; exit 0; fi
echo "$@" >"$STUB_ARGS"
printf '%b' "$STUB_OUT"
sleep "$STUB_SLEEP"
exit "${STUB_RC:-0}"
"""


class TfmQemuRun(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        self.qemu = os.path.join(self.dir, "qemu-system-arm")
        with open(self.qemu, "w") as f:
            f.write(STUB)
        os.chmod(self.qemu, 0o755)
        self.bl2 = os.path.join(self.dir, "bl2.axf")
        self.img = os.path.join(self.dir, "tfm_s_ns_signed.bin")
        for p in (self.bl2, self.img):
            with open(p, "w") as f:
                f.write("x")
        self.args = os.path.join(self.dir, "args")
        self.log = os.path.join(self.dir, "uart.log")

    def tearDown(self):
        self.tmp.cleanup()

    def run_it(self, out, sleep="30", timeout="5", images=None, rc="0", log=True,
               tmpdir=None):
        env = dict(os.environ, QEMU=self.qemu, STUB_OUT=out, STUB_SLEEP=sleep,
                   STUB_ARGS=self.args, STUB_RC=rc, TFM_QEMU_TIMEOUT=timeout)
        if log:
            env["TFM_QEMU_LOG"] = self.log
        else:
            env.pop("TFM_QEMU_LOG", None)
        if tmpdir:
            env["TMPDIR"] = tmpdir
        start = time.monotonic()
        r = subprocess.run(
            ["bash", SCRIPT, *(images or (self.bl2, self.img))],
            capture_output=True, text=True, env=env, check=False, timeout=60,
        )
        return r, time.monotonic() - start

    def test_pass_line_passes_without_waiting_for_the_timeout(self):
        r, took = self.run_it("[INF] Starting bootloader\\ntfw-dice-smoke: PASS\\n",
                              timeout="20")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("tfw-dice-smoke: PASS", r.stdout)
        self.assertLess(took, 15)
        with open(self.args) as f:
            args = f.read()
        self.assertIn("-M mps2-an521", args)
        self.assertIn(f"-kernel {self.bl2}", args)
        self.assertIn(f"loader,file={self.img},addr=0x10080000", args)
        self.assertIn("QEMU emulator version 8.2.2", r.stderr)

    def test_fail_line_fails_and_prints_the_log(self):
        r, _ = self.run_it("booting\\ntfw-dice-smoke: FAIL attest\\n")
        self.assertEqual(r.returncode, 1)
        self.assertIn("reported tfw-dice-smoke: FAIL attest", r.stderr)
        self.assertIn("last lines of", r.stderr)
        self.assertIn("booting", r.stderr)

    def test_no_line_times_out(self):
        r, took = self.run_it("[ERR] Unable to find bootable image\\n", timeout="1")
        self.assertEqual(r.returncode, 1)
        self.assertIn("no tfw-dice-smoke line in 1s", r.stderr)
        self.assertIn("Unable to find bootable image", r.stderr)
        self.assertLess(took, 20)

    def test_qemu_exiting_without_a_line_fails(self):
        r, _ = self.run_it("qemu: fatal: Lockup\\n", sleep="0", rc="1")
        self.assertEqual(r.returncode, 1)
        self.assertIn("exited without a tfw-dice-smoke line", r.stderr)
        self.assertIn("Lockup", r.stderr)

    def test_pass_printed_as_qemu_exits_passes(self):
        r, _ = self.run_it("tfw-dice-smoke: PASS\\n", sleep="0")
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_missing_image_fails(self):
        r, _ = self.run_it("", images=(self.bl2, os.path.join(self.dir, "none.bin")))
        self.assertEqual(r.returncode, 1)
        self.assertIn("no image", r.stderr)
        self.assertFalse(os.path.exists(self.args))

    def test_each_image_loads_at_its_address(self):
        ns = os.path.join(self.dir, "tfw_dice_smoke_signed.bin")
        with open(ns, "w") as f:
            f.write("x")
        r, _ = self.run_it("tfw-dice-smoke: PASS\\n",
                           images=(self.bl2, self.img + "@0x10080000", ns + "@0x10100000"))
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(self.args) as f:
            args = f.read()
        self.assertIn(f"loader,file={self.img},addr=0x10080000", args)
        self.assertIn(f"loader,file={ns},addr=0x10100000", args)

    def test_bad_load_address_fails(self):
        r, _ = self.run_it("", images=(self.bl2, self.img + "@slot0"))
        self.assertEqual(r.returncode, 1)
        self.assertIn("is not 0x-hex", r.stderr)
        self.assertFalse(os.path.exists(self.args))

    def test_load_address_with_trailing_text_fails(self):
        for addr in ("0x1,file=/x", "0x", "0x10080000 ", "0x1g"):
            with self.subTest(addr=addr):
                r, _ = self.run_it("", images=(self.bl2, self.img + "@" + addr))
                self.assertEqual(r.returncode, 1)
                self.assertIn("is not 0x-hex", r.stderr)
                self.assertFalse(os.path.exists(self.args))

    def test_image_path_with_a_comma_fails(self):
        img = os.path.join(self.dir, "a,file=b.bin")
        with open(img, "w") as f:
            f.write("x")
        r, _ = self.run_it("", images=(self.bl2, img + "@0x10080000"))
        self.assertEqual(r.returncode, 1)
        self.assertIn("holds a comma", r.stderr)
        self.assertFalse(os.path.exists(self.args))

    def test_temporary_log_is_removed(self):
        for out, rc in (("tfw-dice-smoke: PASS\\n", 0),
                        ("tfw-dice-smoke: FAIL attest\\n", 1)):
            with self.subTest(out=out):
                tmpdir = os.path.join(self.dir, "tmp-" + str(rc))
                os.mkdir(tmpdir)
                r, _ = self.run_it(out, log=False, tmpdir=tmpdir)
                self.assertEqual(r.returncode, rc, r.stderr)
                self.assertEqual(os.listdir(tmpdir), [])

    def test_named_log_is_kept(self):
        r, _ = self.run_it("tfw-dice-smoke: PASS\\n")
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(self.log) as f:
            self.assertIn("tfw-dice-smoke: PASS", f.read())

    def test_missing_argument_fails(self):
        r = subprocess.run(["bash", SCRIPT, self.bl2], capture_output=True,
                           text=True, check=False)
        self.assertEqual(r.returncode, 1)
        self.assertIn("usage", r.stderr)


if __name__ == "__main__":
    unittest.main()
