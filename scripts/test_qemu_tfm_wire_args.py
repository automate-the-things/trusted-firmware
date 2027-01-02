# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for test/integration/cortex-m/qemu_tfm_wire_test.sh (make scripts-test).

mk/arch/cortex-m-targets.mk's integration-test-tfm-wire passes BL2's ELF, the
secure image and our signed non-secure image at its slot (#608 slice 9e). A
stub QEMU records its arguments and exits 1, so a run the script accepts gets
as far as the boot and fails there, naming it; what it refuses ends earlier.
The rows and the values read from the header are printed before the boot. One
test goes past the boot, to read what make hw-test runs: its stubs stand in
for QEMU, the QMP exchange and go. No QEMU.
"""

import hashlib
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
SCRIPT = os.path.join(REPO, "test", "integration", "cortex-m", "qemu_tfm_wire_test.sh")
USAGE = ("usage: qemu_tfm_wire_test.sh <bl2.axf> <tfm_s_signed.bin>[@ADDR] "
         "<tfw_ns_signed.bin>@ADDR [v3]\n")
GO_TEST = os.path.join(REPO, "sdk", "go", "cmd", "tfwctl", "device_layers_qemu_test.go")
POINT = bytes(range(1, 65))
CRI = bytes(range(0x80, 0xa0))
APP_REFERENCE = bytes(range(0xc0, 0xe0))
# The evidence frame's head: version, challenge, UEID, then the firmware hash.
HEAD = b"\x01" + b"\xa0" * 16 + b"\xb0" * 16 + APP_REFERENCE

sys.path.insert(0, HERE)
from test_tfm_image_hash import signed_image  # noqa: E402 (found beside this file)


class TestTfmWireArgs(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        for name in ("bl2.axf", "tfm_s_signed.bin", "tfw_ns_signed.bin"):
            with open(self.path(name), "wb") as f:
                f.write(b"\0")
        self.argv = self.path("argv")
        self.qemu = self.path("qemu")
        self.write_stub("qemu", f'printf "%s\\n" "$@" > "{self.argv}"\nexit 1\n')
        self.write_header(b"\x04" + POINT)

    def tearDown(self):
        shutil.rmtree(self.dir)

    def path(self, name):
        return os.path.join(self.dir, name)

    def write_stub(self, name, body):
        with open(self.path(name), "w") as f:
            f.write("#!/bin/sh\n" + body)
        os.chmod(self.path(name), stat.S_IRWXU)

    def write_header(self, key, cri=CRI, head=HEAD):
        def macro(name, value):
            return f"#define TFW_DICE_SMOKE_{name} {{ {', '.join(f'0x{b:02x}' for b in value)} }}\n"
        with open(self.path("expected.h"), "w") as f:
            f.write("/* Generated */\n#ifndef X\n#define X\n" + macro("DEVICEID_PUB", key)
                    + "#define TFW_DICE_SMOKE_ATTEST_HEAD_LEN 65u\n" + macro("ATTEST_HEAD", head)
                    + macro("CRI_DIGEST", cri) + "#endif\n")

    def run_script(self, *args, **env):
        env = {**os.environ, "QEMU": self.qemu, "MAKE": "false",
               "TFM_WIRE_EXPECTED": self.path("expected.h"), **env}
        return subprocess.run([SCRIPT, *args], env=env, cwd=REPO, capture_output=True,
                              text=True, timeout=60)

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

    def write_run_stubs(self):
        # The stub QEMU leaves a live process behind its pidfile, as
        # -daemonize does, and python3 answers for qmp_pty.py with a path that
        # exists. make hw-test is the real one; go records each run.
        self.write_stub("qemu", 'while [ "$1" != -pidfile ]; do shift; done\n'
                                'tail -f /dev/null > /dev/null 2>&1 &\necho $! > "$2"\n')
        self.write_stub("python3", 'case "$*" in *qmp_pty.py*) echo /dev/null ;; '
                                   f'*) exec "{sys.executable}" "$@" ;; esac\n')
        self.write_stub("go", 'echo "$TFW_HW_BOARD $TFW_HW_DEVICEID $TFW_HW_APP_REFERENCE $*" '
                              f'>> "{self.path("runs")}"\n'
                              f'echo "$TFW_QEMU_LAYERS" >> "{self.path("layers")}"\n')

    def run_to_the_end(self, *args, **env):
        self.write_run_stubs()
        got = self.run_script(*args, MAKE="make", GO=self.path("go"),
                              PATH=self.dir + os.pathsep + os.environ["PATH"], **env)
        self.assertEqual(got.returncode, 0, got.stderr)
        return got

    def test_hw_test_enrols_the_image_after_the_wire_suite(self):
        got = self.run_to_the_end(*self.images())
        self.assertIn("qemu_tfm_wire_test: enrols with ^TestTFMWire$/^enrol$\n", got.stdout)
        with open(self.path("runs")) as f:
            suite, enrol = [l for l in f.read().splitlines() if " test " in l]
        # Both runs get the header's DeviceID key: the enrolment has no wire
        # answer to read it from.
        given = f"mps2-an505 {POINT.hex()} {APP_REFERENCE.hex()} test "
        self.assertTrue(suite.startswith(given), suite)
        self.assertIn("./cmd/tfwctl", suite)
        self.assertTrue(enrol.startswith(given), enrol)
        self.assertIn(" -run ^TestTFMWire$/^enrol$ ", enrol)
        self.assertTrue(enrol.endswith(" ./e2e/"), enrol)

    def write_secure_image(self, **kw):
        image = signed_image(b"secure image", **kw)
        with open(self.path("tfm_s_signed.bin"), "wb") as f:
            f.write(image)
        return f"fw={APP_REFERENCE.hex()} s={hashlib.sha256(image[:0x40 + 12]).hexdigest()}"

    def test_version_3s_round_expects_both_images_hashes(self):
        layers = self.write_secure_image()
        # make integration-test-tfm-wire's own flags reach the nested makes.
        for env in ({}, {"MAKEFLAGS": " -- ALIAS_UCCS_V3=1 BOARD=mps2-an505"}):
            with self.subTest(env=env):
                for name in ("runs", "layers"):
                    if os.path.exists(self.path(name)):
                        os.remove(self.path(name))
                got = self.run_to_the_end(*self.images(s="tfm_s_signed.bin@0x10080000"), "v3", **env)
                self.assertIn(f"qemu_tfm_wire_test: LAYERS {layers}\n", got.stdout)
                self.assertNotIn("enrols with", got.stdout)
                with open(self.path("runs")) as f:
                    runs = f.read().splitlines()
                with open(self.path("layers")) as f:
                    given = f.read().splitlines()
                tests = [(r, l) for r, l in zip(runs, given) if " test " in r]
                self.assertEqual(len(tests), 2, runs)
                (suite, _), (both, want) = tests
                self.assertTrue(suite.startswith(f"mps2-an505 {POINT.hex()} "), suite)
                self.assertIn(" -run ^TestFirmware(AttestCertSignatureVerifiesUnderTheDeviceIDKey"
                              "|AttestCSRSignatureVerifiesOverTheKnownDigest)$ ", suite)
                self.assertEqual(want, layers)
                name = re.search(r" -tags \S*qemu\S* .*-run \^(\w+)\$ ./cmd/tfwctl$", both)
                self.assertIsNotNone(name, both)
                with open(GO_TEST, encoding="utf-8") as f:
                    self.assertIn(f"func {name.group(1)}(t *testing.T)", f.read())

    def test_version_3s_round_refuses_a_secure_image_without_its_own_hash(self):
        self.write_secure_image(hashes=[b"\0" * 32])
        got = self.run_script(*self.images(), "v3")
        self.assertEqual(got.returncode, 1)
        self.assertIn("carries no hash of its own for the layer s", got.stderr)
        self.assertFalse(os.path.exists(self.argv))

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

    def test_the_application_reference_is_the_frame_heads_firmware_hash(self):
        out = self.run_script(*self.images()).stdout
        self.assertIn(f"qemu_tfm_wire_test: APP_REFERENCE {APP_REFERENCE.hex()} ", out)

    def test_a_header_without_a_whole_frame_head_is_refused_before_the_boot(self):
        self.write_header(b"\x04" + POINT, head=HEAD[:33])
        got = self.run_script(*self.images())
        self.assertEqual(got.returncode, 1)
        self.assertIn("65-byte evidence frame head", got.stderr)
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
        for args in ((), (bl2, s), (bl2, s, self.path("tfw_ns_signed.bin")), (bl2, s, ns, ns),
                     (bl2, s, ns, "v3", "v3"), (bl2, s, ns, "")):
            with self.subTest(args=args):
                got = self.run_script(*args)
                self.assertEqual(got.returncode, 2, got.stderr)
                self.assertEqual(got.stderr, USAGE)


if __name__ == "__main__":
    unittest.main()
