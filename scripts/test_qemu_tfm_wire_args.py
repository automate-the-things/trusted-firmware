# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for test/integration/cortex-m/qemu_tfm_wire_test.sh (make scripts-test).

mk/arch/cortex-m-targets.mk's integration-test-tfm-wire passes BL2's ELF, the
secure image and our signed non-secure image at its slot (#608 slice 9e). A
stub QEMU records its arguments and exits 1, so a run the script accepts gets
as far as the boot and fails there, naming it; what it refuses ends earlier.
The rows and the DeviceID key are printed before the boot. No QEMU.
"""

import os
import shutil
import stat
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
SCRIPT = os.path.join(REPO, "test", "integration", "cortex-m", "qemu_tfm_wire_test.sh")
USAGE = ("usage: qemu_tfm_wire_test.sh <bl2.axf> <tfm_s_signed.bin>[@ADDR] "
         "<tfw_ns_signed.bin>@ADDR\n")
POINT = bytes(range(1, 65))
CRI = bytes(range(0x80, 0xa0))


class TestTfmWireArgs(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        for name in ("bl2.axf", "tfm_s_signed.bin", "tfw_ns_signed.bin"):
            with open(self.path(name), "wb") as f:
                f.write(b"\0")
        self.argv = self.path("argv")
        self.qemu = self.path("qemu")
        with open(self.qemu, "w") as f:
            f.write(f'#!/bin/sh\nprintf "%s\\n" "$@" > "{self.argv}"\nexit 1\n')
        os.chmod(self.qemu, stat.S_IRWXU)
        self.write_header(b"\x04" + POINT)

    def tearDown(self):
        shutil.rmtree(self.dir)

    def path(self, name):
        return os.path.join(self.dir, name)

    def write_header(self, key, cri=CRI):
        body = ", ".join(f"0x{b:02x}" for b in key)
        digest = ", ".join(f"0x{b:02x}" for b in cri)
        with open(self.path("expected.h"), "w") as f:
            f.write("/* Generated */\n#ifndef X\n#define X\n"
                    f"#define TFW_DICE_SMOKE_DEVICEID_PUB {{ {body} }}\n"
                    f"#define TFW_DICE_SMOKE_CRI_DIGEST {{ {digest} }}\n#endif\n")

    def run_script(self, *args):
        env = dict(os.environ, QEMU=self.qemu, MAKE="false",
                   TFM_WIRE_EXPECTED=self.path("expected.h"))
        return subprocess.run([SCRIPT, *args], env=env, capture_output=True,
                              text=True, timeout=30)

    def images(self, s="tfm_s_signed.bin", ns="tfw_ns_signed.bin@0x10100000"):
        return (self.path("bl2.axf"), self.path(s), self.path(ns))

    def test_the_boot_loads_bl2_and_both_images_at_their_slots(self):
        got = self.run_script(*self.images())
        self.assertEqual(got.returncode, 1, got.stderr)
        self.assertIn("qemu_tfm_wire_test: mps2-an505 tfm: "
                      f"{self.qemu} -M mps2-an521 did not start", got.stderr)
        with open(self.argv) as f:
            argv = f.read().split("\n")
        self.assertEqual(argv[argv.index("-M") + 1], "mps2-an521")
        self.assertEqual(argv[argv.index("-kernel") + 1], self.path("bl2.axf"))
        self.assertEqual(argv[argv.index("-serial") + 1], "pty")
        self.assertIn(f"loader,file={self.path('tfm_s_signed.bin')},addr=0x10080000", argv)
        self.assertIn(f"loader,file={self.path('tfw_ns_signed.bin')},addr=0x10100000", argv)

    def test_the_secure_image_takes_an_address_too(self):
        self.run_script(*self.images(s="tfm_s_signed.bin@0x10090000"))
        with open(self.argv) as f:
            self.assertIn(f"loader,file={self.path('tfm_s_signed.bin')},addr=0x10090000",
                          f.read())

    def test_it_runs_the_identity_rows_and_leaves_the_others_out(self):
        out = self.run_script(*self.images()).stdout
        rows = next(l for l in out.splitlines() if " runs " in l)
        for name in ("Caps", "AttestEvidenceFrame", "AttestCertSignatureVerifiesUnderTheDeviceIDKey",
                     "AttestCSRSignatureIsOverTheNonce", "AttestCSRSignatureVerifiesOverTheKnownDigest",
                     "EvidenceAndCertificateShareOneKey"):
            self.assertIn(f"|{name}|" if name != "Caps" else "(Caps|", rows)
        for name in ("SoftwareTierStillCannotIssueACertificate", "AttestCSRReportsADeviceThatCannotIssueOne",
                     "EEPROM", "Ping",
                     "AttestCertWithoutAnApplicationCarriesTheFirmwareMeasurement"):
            self.assertNotIn(name, rows)

    def test_deviceid_is_the_header_point_without_its_prefix(self):
        for key in (b"\x04" + POINT, POINT):
            with self.subTest(prefixed=len(key) == 65):
                self.write_header(key)
                out = self.run_script(*self.images()).stdout
                self.assertIn(f"qemu_tfm_wire_test: DEVICEID {POINT.hex()} ", out)

    def test_a_header_without_a_point_is_refused_before_the_boot(self):
        self.write_header(POINT[:32])
        got = self.run_script(*self.images())
        self.assertEqual(got.returncode, 1)
        self.assertIn("64-byte", got.stderr)
        self.assertFalse(os.path.exists(self.argv))

    def test_cri_digest_is_the_header_digest_as_hex(self):
        out = self.run_script(*self.images()).stdout
        self.assertIn(f"qemu_tfm_wire_test: CRI_DIGEST {CRI.hex()} ", out)

    def test_a_header_without_a_cri_digest_is_refused_before_the_boot(self):
        self.write_header(b"\x04" + POINT, cri=CRI[:16])
        got = self.run_script(*self.images())
        self.assertEqual(got.returncode, 1)
        self.assertIn("CertificationRequestInfo digest", got.stderr)
        self.assertFalse(os.path.exists(self.argv))

    def test_a_missing_image_is_refused_before_the_boot(self):
        got = self.run_script(*self.images(s="nope.bin"))
        self.assertEqual(got.returncode, 1)
        self.assertIn("no image", got.stderr)
        self.assertFalse(os.path.exists(self.argv))

    def test_a_path_with_a_space_is_one_loader_argument(self):
        sub = self.path("with space")
        os.mkdir(sub)
        shutil.copy(self.path("tfw_ns_signed.bin"), sub)
        self.run_script(*self.images(ns="with space/tfw_ns_signed.bin@0x10100000"))
        with open(self.argv) as f:
            argv = f.read().split("\n")
        self.assertIn(f"loader,file={sub}/tfw_ns_signed.bin,addr=0x10100000", argv)

    def test_a_path_with_a_comma_is_refused_before_the_boot(self):
        sub = self.path("a,b")
        os.mkdir(sub)
        shutil.copy(self.path("tfw_ns_signed.bin"), sub)
        got = self.run_script(*self.images(ns="a,b/tfw_ns_signed.bin@0x10100000"))
        self.assertEqual(got.returncode, 1)
        self.assertIn("holds a comma", got.stderr)
        self.assertFalse(os.path.exists(self.argv))

    def test_an_address_that_is_not_all_hex_is_refused_before_the_boot(self):
        got = self.run_script(*self.images(ns="tfw_ns_signed.bin@0x1010zz"))
        self.assertEqual(got.returncode, 1)
        self.assertIn("is not 0x-hex", got.stderr)
        self.assertFalse(os.path.exists(self.argv))

    def test_bad_arguments_end_at_the_usage_line(self):
        bl2, s, ns = self.images()
        for args in ((), (bl2, s), (bl2, s, self.path("tfw_ns_signed.bin")), (bl2, s, ns, ns)):
            with self.subTest(args=len(args)):
                got = self.run_script(*args)
                self.assertEqual(got.returncode, 2, got.stderr)
                self.assertEqual(got.stderr, USAGE)


if __name__ == "__main__":
    unittest.main()
