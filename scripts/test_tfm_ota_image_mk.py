# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""make tfm-ota-image, both runs, with stand-in tools (make scripts-test).

The recipe, scripts/tfm-ns-sign.sh, suit-emit and image-seal are the real ones.
Two things are stand-ins, so no TF-M, cross compiler or Python venv is needed:
MAKE, which the recipe runs for tfm-ns-bin and which writes an unsigned image,
and TFM_PYTHON, the interpreter tfm-ns-sign.sh runs the signing wrapper with,
which copies that image behind a header. Where a reference CoSWID is made
(ALIAS_UCCS_V3=1, version_3) the first also writes the image's id header, and
the second an image of MCUboot's shape. The board is one whose profile states
a SUIT class id and which has no tfw-boot row; TFM_OTA_SRCS is given here.
"""

import hashlib
import os
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import ref_coswid  # noqa: E402 (found beside this file)

ROOT = pathlib.Path(__file__).resolve().parent.parent
BOARD = "frdm-imx95-m7"
PAYLOAD = b"the unsigned non-secure image"
HEADER = b"signed:"
SPE = ("MCUBOOT_IMAGE_NUMBER 2", "MCUBOOT_IMAGE_VERSION_NS 0.0.0+0", "MCUBOOT_ALIGN_VAL 1",
       "BL2_HEADER_SIZE 0x400", "MCUBOOT_SECURITY_COUNTER_NS 1", "MCUBOOT_ENC_KEY_LEN 128",
       "MCUBOOT_S_IMAGE_MIN_VER 0.0.0+0")
FLAGS_BYTE = 7  # include/tfw/boot.h: TFW_BOOT_TR_IMAGE_FLAGS
TAG_NAME = "tfw:frdm-imx95-m7:none:none:1.2.3"
# The signer of an image of MCUboot's shape: header, body, IMAGE_TLV_SHA256.
SIGN = """import hashlib, struct, sys
body = open(sys.argv[-2], "rb").read()
data = struct.pack("<IIHHI", 0x96F3B83D, 0, 64, 0, len(body)).ljust(64, b"\\0") + body
tlvs = struct.pack("<HHHH", 0x6907, 40, 0x10, 32) + hashlib.sha256(data).digest()
open(sys.argv[-1], "wb").write(data + tlvs)
"""
SIGNED_HASH = hashlib.sha256(
    struct.pack("<IIHHI", 0x96F3B83D, 0, 64, 0, len(PAYLOAD)).ljust(64, b"\0") + PAYLOAD).digest()


class TfmOtaImage(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.built = tempfile.TemporaryDirectory(prefix="tfw-ota-tools-")

    @classmethod
    def tearDownClass(cls):
        cls.built.cleanup()

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="tfw-ota-image-")
        self.addCleanup(tmp.cleanup)
        self.dir = pathlib.Path(tmp.name)
        self.work = self.dir / "work"
        self.out = self.work / "tfw-ns"
        api = self.work / "build" / "api_ns"
        (api / "cmake").mkdir(parents=True)
        (api / "image_signing" / "scripts").mkdir(parents=True)
        (api / "cmake" / "spe_config.cmake").write_text(
            "".join(f'set({kv} CACHE STRING "")\n' for kv in SPE))
        self.builder("")
        self.signer("")
        self.sigs = []
        for name in ("SUIT_SIG", "IMAGE_SIG"):
            sig = self.dir / name
            sig.write_bytes(os.urandom(64))
            self.sigs.append(f"{name}={sig}")

    def script(self, name, body):
        path = self.dir / name
        path.write_text("#!/bin/bash\nset -e\n" + body)
        path.chmod(0o700)
        return path

    def builder(self, then):
        """The stand-in MAKE: it builds into TFM_NS_OUT, $out."""
        self.make = self.script("make", 'for a in "$@"; do case $a in\n'
                                'TFM_NS_OUT=*) out=${a#*=} ;; esac; done\n'
                                f': "${{out:={self.out}}}"\n'
                                f'mkdir -p "$out" && printf %s "{PAYLOAD.decode()}" >"$out/tfw_ns.bin"\n' + then)

    def version_3(self):
        """Tools whose build leaves the image's id header and whose signer
        writes an image the reference's reader takes."""
        header, sign = self.dir / "id.h", self.dir / "sign.py"
        header.write_text(ref_coswid.id_header(TAG_NAME, "1.2.3", False))
        self.builder(f'cp "{header}" "$out/tfw_ns_id.h"\n')
        sign.write_text(SIGN)
        self.python = self.script("python", f'exec "{sys.executable}" -I "{sign}" "$@"\n')
        subprocess.run([self.make], check=True)

    def reference(self, *layers):
        return ref_coswid.reference(ref_coswid.tag_id_for(TAG_NAME), "1.2.3", [("fw", SIGNED_HASH), *layers])

    def signer(self, then):
        """The stand-in signer: IN and OUT are its last two arguments."""
        self.python = self.script(
            "python", 'in=${*: -2:1} out=${*: -1}\n'
            f'{{ printf %s "{HEADER.decode()}"; cat "$in"; }} >"$out"\n' + then)

    def run_make(self, *args, version="7", flags="0x01", goal="tfm-ota-image", srcs="stand-in.c"):
        env = {k: v for k, v in os.environ.items()
               if k not in ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "IMAGE_FLAGS", "IMAGE_VERSION")}
        return subprocess.run(
            ["make", "--no-print-directory", f"MAKE={self.make}", goal,
             f"BOARD={BOARD}", f"TFM_OTA_SRCS={srcs}", f"BUILD_DIR={self.built.name}",
             f"TFM_WORK={self.work}", f"TFM_PYTHON={self.python}", f"IMAGE_VERSION={version}",
             *([] if flags is None else [f"IMAGE_FLAGS={flags}"]), *args],
            cwd=ROOT, env=env, capture_output=True, text=True, timeout=120)

    def update(self, suffix):
        return self.out / f"tfw_ns_update.{suffix}"

    def assert_ok(self, got):
        self.assertEqual(got.returncode, 0, got.stdout + got.stderr)
        self.assertEqual(list(self.out.glob(".update.*")), [], "a run's own directory is left")

    def assert_refused(self, got, says):
        self.assertNotEqual(got.returncode, 0, got.stdout)
        self.assertIn(says, got.stdout + got.stderr)
        self.assertFalse(self.update("stream").exists())
        self.assertEqual(list(self.out.glob(".update.*")), [], "a run's own directory is left")

    def test_both_runs_seal_the_first_runs_image(self):
        self.assert_ok(self.run_make())
        image = self.update("bin").read_bytes()
        self.assertEqual(image, HEADER + PAYLOAD)
        spans = [self.update(s).read_bytes() for s in ("suit.tbs", "tbs")]
        # A second run that built or signed again would change the image.
        self.make = self.script("make", "exit 9\n")
        self.python = self.script("python", "exit 9\n")
        self.assert_ok(self.run_make(*self.sigs))
        stream = self.update("stream").read_bytes()
        self.assertTrue(stream.startswith(image))
        self.assertIn((self.dir / "SUIT_SIG").read_bytes(), stream)
        self.assertIn(spans[1] + (self.dir / "IMAGE_SIG").read_bytes(), stream)
        self.assertEqual(self.update("bin").read_bytes(), image)
        self.assertEqual([self.update(s).read_bytes() for s in ("suit.tbs", "tbs")], spans)

    def test_a_second_run_at_another_version_is_refused(self):
        self.assert_ok(self.run_make())
        self.assert_refused(self.run_make(*self.sigs, version="8"), "the span that was signed")

    def test_a_second_run_with_other_flags_is_refused(self):
        self.assert_ok(self.run_make())
        # This run's flags pass the development check: it is the span's that differ from them.
        self.update("tbs").write_bytes(self.span_with_flags(0x00))
        self.assert_refused(self.run_make(*self.sigs), "the span that was signed")

    def span_with_flags(self, flags):
        span = bytearray(self.update("tbs").read_bytes())
        self.assertEqual(span[FLAGS_BYTE], 0x01)
        span[FLAGS_BYTE] = flags
        return bytes(span)

    def test_the_span_marks_a_development_image_and_no_other_is_made(self):
        for flags in ("0x00", None, "0x02"):  # None: mk/boot.mk's default
            with self.subTest(run="first", IMAGE_FLAGS=flags):
                self.assert_refused(self.run_make(flags=flags), "development key")
        self.assert_ok(self.run_make())
        self.assertEqual(self.update("tbs").read_bytes()[FLAGS_BYTE], 0x01)
        for flags in ("0x00", None):
            with self.subTest(run="second", IMAGE_FLAGS=flags):
                self.assert_refused(self.run_make(*self.sigs, flags=flags), "development key")

    def test_an_image_replaced_while_the_run_signs_makes_it_fail(self):
        # What another run in the same TFM_WORK does: its image under the published name.
        self.signer(f'printf other >"{self.update("bin")}"\n')
        self.assert_refused(self.run_make(), "is not this run's")
        self.assertFalse(self.update("tbs").exists())

    def test_a_manifest_span_of_another_image_is_refused(self):
        self.assert_ok(self.run_make())
        span = bytearray(self.update("suit.tbs").read_bytes())
        span[-1] ^= 1
        self.update("suit.tbs").write_bytes(span)
        self.assert_refused(self.run_make(*self.sigs), "suit.tbs, the span that was signed")

    def test_a_first_run_removes_the_set_before_it(self):
        self.assert_ok(self.run_make())
        self.assert_ok(self.run_make(*self.sigs))
        self.python = self.script("python", "exit 9\n")
        self.assert_refused(self.run_make(), "Error")
        self.assertEqual(list(self.out.glob("tfw_ns_update.*")), [])

    def test_the_raw_image_of_a_tfm_only_board_is_not_sealed(self):
        for goal in ("image-tbs", "image-seal"):
            with self.subTest(goal=goal):
                got = self.run_make(goal=goal)
                self.assertNotEqual(got.returncode, 0, got.stdout)
                self.assertIn("run make tfm-ota-image", got.stdout)
                got = self.run_make(goal=goal, srcs="")
                self.assertNotEqual(got.returncode, 0, got.stdout)
                self.assertIn("nothing on it reads a trailer", got.stdout)
                self.assertNotIn("tfm-ota-image", got.stdout)

    def test_the_update_image_has_a_reference_of_its_own(self):
        self.version_3()
        self.assert_ok(self.run_make("ALIAS_UCCS_V3=1"))
        self.assertEqual(self.update("coswid").read_bytes(), self.reference())
        self.assert_ok(self.run_make())
        self.assertFalse(self.update("coswid").exists(), "an image that mints version 1 has a reference")

    def test_the_flashed_image_has_a_reference_of_its_own(self):
        self.version_3()
        ref = self.out / "tfw_ns.coswid"
        app = hashlib.sha256(b"app").digest()
        # The image is the one version_3 built: this goal signs it.
        sign = dict(goal="tfm-ns-image")
        self.assert_ok(self.run_make("-o", "tfm-ns-bin", "ALIAS_UCCS_V3=1", **sign))
        self.assertEqual(ref.read_bytes(), self.reference())
        self.assert_ok(self.run_make("-o", "tfm-ns-bin", "ALIAS_UCCS_V3=1", "APP_DIR=test/app/example",
                                     "APP_EVIDENCE_REF=" + app.hex(), **sign))
        self.assertEqual(ref.read_bytes(), self.reference(("app", app)))
        self.assert_ok(self.run_make("-o", "tfm-ns-bin", **sign))
        self.assertFalse(ref.exists(), "an image that mints version 1 has a reference")

    def test_an_application_without_a_digest_has_no_version_3_image(self):
        self.version_3()
        got = self.run_make("ALIAS_UCCS_V3=1", "APP_DIR=test/app/example", "APP_EVIDENCE_REF=",
                            "TFM_IDENTITY_SRCS=stand-in.c", "ARCH_CC=false", "ARCH_OBJCOPY=false",
                            goal="tfm-ns-bin")
        self.assertNotEqual(got.returncode, 0, got.stdout)
        self.assertIn("names no APP_EVIDENCE_REF", got.stdout)
        self.assertNotIn("tfm-ns-layout", got.stderr, "the refused build went on")


if __name__ == "__main__":
    unittest.main()
