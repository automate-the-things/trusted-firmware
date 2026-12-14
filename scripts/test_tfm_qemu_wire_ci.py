# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for scripts/tfm-qemu-wire-ci.sh (make scripts-test).

The tfm-secure job's wire step runs the script in the toolchain image without
copying the work tree back, so a failure must print its own logs (#1614). A
stub make on PATH plays tfm-ns-image and integration-test-tfm-wire, each
writing a log and failing or passing as the test says. No TF-M, no QEMU.
"""

import os
import shutil
import stat
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "tfm-qemu-wire-ci.sh")

STUB_MAKE = """#!/bin/sh
case "$1" in
tfm-ns-image)
	echo "ns-image: the link said no"
	exit "${STUB_NS_RC:-0}"
	;;
integration-test-tfm-wire)
	mkdir -p "$STUB_AN521/tfw-ns"
	echo "qemu: guest error at 0x10100000" > "$STUB_AN521/tfw-ns/wire-tfm.qemu.log"
	exit "${STUB_WIRE_RC:-0}"
	;;
esac
exit 3
"""


class TestTfmQemuWireCi(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.bin = os.path.join(self.dir, "bin")
        os.mkdir(self.bin)
        make = os.path.join(self.bin, "make")
        with open(make, "w") as f:
            f.write(STUB_MAKE)
        os.chmod(make, stat.S_IRWXU)
        self.work = os.path.join(self.dir, "work")
        self.an521 = os.path.join(self.work, "an521")

    def tearDown(self):
        shutil.rmtree(self.dir)

    def run_script(self, ns_rc=0, wire_rc=0):
        env = dict(os.environ, PATH=self.bin + os.pathsep + os.environ["PATH"],
                   STUB_AN521=self.an521, STUB_NS_RC=str(ns_rc),
                   STUB_WIRE_RC=str(wire_rc))
        return subprocess.run([SCRIPT, self.work], env=env, capture_output=True,
                              text=True, timeout=30)

    def test_a_failed_image_build_prints_its_log(self):
        got = self.run_script(ns_rc=2)
        self.assertEqual(got.returncode, 1, got.stderr)
        self.assertIn("ns-image: the link said no", got.stdout)
        self.assertIn("::group::" + self.an521 + "/logs/tfw-ns-image.log", got.stdout)
        self.assertIn("make tfm-ns-image failed", got.stderr)
        self.assertNotIn("wire-tfm.qemu.log", got.stdout)

    def test_a_failed_wire_run_prints_the_qemu_log(self):
        got = self.run_script(wire_rc=1)
        self.assertEqual(got.returncode, 1, got.stderr)
        self.assertIn("qemu: guest error at 0x10100000", got.stdout)
        self.assertIn("the wire suite failed", got.stderr)

    def test_a_green_run_prints_no_log(self):
        got = self.run_script()
        self.assertEqual(got.returncode, 0, got.stderr)
        self.assertNotIn("::group::", got.stdout)
        with open(os.path.join(self.an521, "logs", "tfw-ns-image.log")) as f:
            self.assertIn("the link said no", f.read())


if __name__ == "__main__":
    unittest.main()
