# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The version-3 claims set's build (#1555, review #1644): ALIAS_UCCS_V3=1 gets
# its own output directory; the tag-id and version header is rewritten only on
# a change and recompiles what includes it; images that differ in their build
# identity get different tag-ids; a failing generator or measurement fails the
# build; make firmware writes the reference with the image, and images that
# cannot carry version 3 (v1, TF-M, ESP-IDF) are refused. Builds the
# ATmega2560 in a temporary build directory, so it needs make and avr-gcc.

import glob
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ref_coswid  # noqa: E402

_REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_MAKE = shutil.which("make")
_AVR = shutil.which("avr-gcc")
_BOARD = "BOARD=atmega2560"


def _env():
    env = dict(os.environ)
    for name in ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "APP_DIR", "ALIAS_UCCS_V3",
                 "VERSION", "FWHASH", "ETH"):
        env.pop(name, None)
    return env


@unittest.skipUnless(_MAKE and _AVR, "make and avr-gcc are needed")
class AliasV3BuildTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.build = tmp.name

    def _make(self, *args, ok=True):
        p = subprocess.run(
            [_MAKE, "-s", "--no-print-directory", "-C", _REPO,
             "BUILD_DIR=" + self.build] + list(args),
            env=_env(), capture_output=True, text=True, timeout=900)
        if ok:
            self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        return p

    def _v3_dirs(self):
        return sorted(glob.glob(os.path.join(self.build, "atmega2560", "*-v3")))

    def _header(self, d):
        return os.path.join(d, "alias-v3", "alias_v3_id.h")

    def test_v3_builds_its_own_dir_and_pair_and_rebuilds_on_version(self):
        self._make("firmware", _BOARD)
        v1 = glob.glob(os.path.join(self.build, "atmega2560", "*", "trusted-firmware.hex"))
        self.assertEqual(1, len(v1))
        self.assertFalse(os.path.exists(v1[0][:-4] + ".coswid"),
                         "a version-1 image got a reference CoSWID")

        self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1")
        (d,) = self._v3_dirs()
        self.assertNotEqual(os.path.dirname(v1[0]), d, "v1 and v3 share an output directory")
        hexfile = os.path.join(d, "trusted-firmware.hex")
        with open(os.path.join(d, "trusted-firmware.coswid"), "rb") as f:
            ref = f.read()
        tag_id, version = ref_coswid.read_id_header(self._header(d))
        self.assertNotEqual(bytes(16), tag_id)
        self.assertEqual("0.4.0-alpha", version)
        meas = subprocess.run(
            [sys.executable, "-B", os.path.join(_REPO, "scripts", "fwhash.py"),
             "--base", "0", "--size", "262144", hexfile],
            capture_output=True, text=True, check=True).stdout.split()
        self.assertEqual(ref_coswid.reference(tag_id, version, [("fw", bytes.fromhex(meas[0]))]),
                         ref, "the reference is not the image's tag-id, version and measurement")

        obj = os.path.join(d, "src", "caps", "alias_tmpl_v3.o")
        hdr_m, obj_m = os.stat(self._header(d)).st_mtime_ns, os.stat(obj).st_mtime_ns
        self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1")
        self.assertEqual(hdr_m, os.stat(self._header(d)).st_mtime_ns,
                         "an unchanged build rewrote the header")
        self.assertEqual(obj_m, os.stat(obj).st_mtime_ns, "an unchanged build recompiled")

        self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1", "VERSION=0.4.1-test")
        self.assertEqual("0.4.1-test", ref_coswid.read_id_header(self._header(d))[1])
        self.assertNotEqual(obj_m, os.stat(obj).st_mtime_ns,
                            "a VERSION change kept the old version's object")
        with open(os.path.join(d, "trusted-firmware.coswid"), "rb") as f:
            self.assertIn(b"0.4.1-test", f.read())

    def test_a_failing_measurement_publishes_nothing(self):
        self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1")
        (d,) = self._v3_dirs()
        ref = os.path.join(d, "trusted-firmware.coswid")
        os.remove(ref)
        p = self._make(ref, _BOARD, "ALIAS_UCCS_V3=1",
                       "FWHASH=sh -c 'echo " + "ab" * 32 + " 100; exit 1' fwhash", ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertFalse(os.path.exists(ref), "a failed measurement's digest was published")

    def test_build_identity_separates_tag_ids(self):
        # The Ethernet and serial-only ATmega2560 images share board, tier,
        # application and version, and must not share a tag-id.
        ids = []
        for eth in ("ETH=1", "ETH=0"):
            before = set(self._v3_dirs())
            self._make(_BOARD, "ALIAS_UCCS_V3=1", eth, "alias-v3-id")
            (d,) = set(self._v3_dirs()) - before
            ids.append(ref_coswid.read_id_header(self._header(d))[0])
        self.assertNotEqual(ids[0], ids[1])

    def test_a_failing_generator_fails_the_build(self):
        p = self._make(_BOARD, "ALIAS_UCCS_V3=1", 'VERSION=bad"version', "alias-v3-id",
                       ok=False)
        self.assertNotEqual(0, p.returncode)
        for d in self._v3_dirs():
            self.assertFalse(os.path.exists(self._header(d)))

    def test_a_longer_version_widens_the_heads_and_builds(self):
        # 60 characters: the claims set stays under 256 bytes, the extensions
        # [3] and SEQUENCE OF pass 255 and take the 82 form; the template
        # compiles (its asserts hold each head to its length) and the
        # reference carries the version.
        version = "0.5.1-rc.1+build.20261217." + "x" * 34
        self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1", "VERSION=" + version)
        (d,) = self._v3_dirs()
        with open(self._header(d), encoding="ascii") as f:
            text = f.read()
        self.assertIn("#define TFW_ALIAS_V3_FW_F_EXTS_TAG 2", text)
        self.assertIn("#define TFW_ALIAS_V3_FW_F_EVID_EXT 1", text)
        with open(os.path.join(d, "trusted-firmware.coswid"), "rb") as f:
            self.assertIn(version.encode(), f.read())

    def test_a_version_the_template_cannot_carry_is_refused(self):
        # 85 characters take the one-layer claims set past 255 bytes; 26 put
        # the software root's [3] in another form than the element's.
        for version in ("v" * 85, "v" * 26):
            p = self._make(_BOARD, "ALIAS_UCCS_V3=1", "VERSION=" + version, "alias-v3-id",
                           ok=False)
            self.assertNotEqual(0, p.returncode, version)
            for d in self._v3_dirs():
                self.assertFalse(os.path.exists(self._header(d)))

    def test_images_that_cannot_carry_v3_are_refused(self):
        p = self._make("coswid-ref", _BOARD, ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertIn("ALIAS_UCCS_V3=1", p.stdout + p.stderr)
        psa = os.path.join(self.build, "tfm-include")
        os.makedirs(os.path.join(psa, "psa"))
        open(os.path.join(psa, "psa", "client.h"), "w").close()
        for args, why in ((("BOARD=mps2-an505", "TFM_NS=1", "TFM_NS_INCLUDE=" + psa, "TFM_NS_CODE_START=0x00100000",
                            "TFM_NS_CODE_SIZE=0x00080000", "TFM_NS_DATA_START=0x28100000",
                            "TFM_NS_DATA_SIZE=0x00040000"), "secure DICE partition"),
                          (("BOARD=esp32-qemu",), "ESP-IDF"),
                          (("BOARD=atmega2560", "CRYPTO=soft"), "no alias certificate builder")):
            with self.subTest(args=args):
                p = self._make("-n", "firmware", "ALIAS_UCCS_V3=1", *args, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn(why, p.stderr)


if __name__ == "__main__":
    unittest.main()
