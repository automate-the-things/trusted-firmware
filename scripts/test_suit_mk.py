# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""make suit-tbs, suit-envelope and image-seal, for both signature classes (make scripts-test).

The rules and suit-emit are the real ones. The image is a stand-in: provenance-one,
which builds it, is held (make -o) and its publisher file is written here, so no
cross compiler is needed. No board is hybrid, so the class is given to the tool's
compiler; each class has its own BUILD_DIR, and one REL_DIR is used by both.
"""

import hashlib
import json
import os
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
BOARD = "atmega2560"  # its profile states a SUIT class id
CLASS = {"classical": "", "hybrid": " -DTFW_SUIT_PQ_ALG=-46"}
IMAGE = b"the stand-in image"
MAKE_ID = "stand-in-make"
OUTPUTS = ("suit-manifest", "suit-tbs", "suit-tbs-pq", "suit")
# The longest envelope is 2157 bytes of the limit's 2176 with a second signature of 1776
# (test/unit/test_suit_hybrid.c), so 19 more is the longest signature that fits.
PQ_SIG_FITS = 1776 + 2176 - 2157


class EnvelopeLimit(unittest.TestCase):
    def test_a_second_signature_too_long_for_the_limit_does_not_compile(self):
        def compiled(sig_max):
            return subprocess.run(
                [os.environ.get("CC", "cc"), "-std=c11", "-fsyntax-only", "-Iinclude",
                 "-Isrc/core", "-DTFW_SUIT_PQ_ALG=-46", f"-DTFW_SUIT_PQ_SIG_MAX={sig_max}u",
                 "src/core/suit_sig_hybrid.c"],
                cwd=ROOT, capture_output=True, text=True)
        got = compiled(PQ_SIG_FITS)
        self.assertEqual(got.returncode, 0, got.stderr)
        got = compiled(PQ_SIG_FITS + 1)
        self.assertNotEqual(got.returncode, 0)
        self.assertIn("fits TFW_SUIT_ENVELOPE_LIMIT", got.stderr)


class SuitRules(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.built = tempfile.TemporaryDirectory(prefix="tfw-suit-tools-")

    @classmethod
    def tearDownClass(cls):
        cls.built.cleanup()

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="tfw-suit-mk-")
        self.addCleanup(tmp.cleanup)
        self.dir = pathlib.Path(tmp.name)
        self.file("image.bin", IMAGE)
        self.file("publisher", f"{MAKE_ID} {hashlib.sha256(IMAGE).hexdigest()}\n".encode())
        self.sig = self.file("es256.sig", os.urandom(64))
        self.pq_sig = self.file("pq.sig", os.urandom(1776))

    def file(self, name, data):
        path = self.dir / name
        path.write_bytes(data)
        return path

    def run_make(self, signature_class, goal, *args):
        env = {k: v for k, v in os.environ.items()
               if k not in ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "IMAGE_VERSION", "SUIT_SIG",
                            "SUIT_SIG_PQ")}
        return subprocess.run(
            ["make", "--no-print-directory", "-o", "provenance-one", goal, f"BOARD={BOARD}",
             f"BUILD_DIR={self.built.name}/{signature_class}",
             f"HOST_CC=sh mk/ccdeps.sh cc{CLASS[signature_class]}",
             f"REL_DIR={self.dir}", "REL_NAME=image", f"REL_MAKE_ID={MAKE_ID}",
             f"REL_PUBLISHER={self.dir}/publisher", "IMAGE_VERSION=7", *args],
            cwd=ROOT, env=env, capture_output=True, text=True, timeout=120)

    def output(self, suffix):
        return self.dir / f"image.{suffix}"

    def assert_wrote(self, got, *suffixes):
        """The run passed, and of the steps' outputs these and no others are there."""
        self.assertEqual(got.returncode, 0, got.stdout + got.stderr)
        self.assertEqual([s for s in OUTPUTS if self.output(s).exists()], list(suffixes))

    def assert_refused(self, got, says):
        self.assertNotEqual(got.returncode, 0, got.stdout)
        self.assertIn(says, got.stdout + got.stderr)
        self.assertFalse(self.output("suit").exists())

    def test_a_hybrid_board_writes_two_files_to_sign(self):
        got = self.run_make("hybrid", "suit-tbs")
        self.assert_wrote(got, "suit-manifest", "suit-tbs", "suit-tbs-pq")
        self.assertIn(f"{self.output('suit-tbs-pq')}\n", got.stdout)
        first, second = (self.output(s).read_bytes() for s in ("suit-tbs", "suit-tbs-pq"))
        self.assertNotEqual(first, second)
        digest = hashlib.sha256(self.output("suit-manifest").read_bytes()).digest()
        self.assertTrue(first.endswith(digest) and second.endswith(digest))

    def test_a_hybrid_envelope_takes_both_signatures_by_name(self):
        self.assert_wrote(self.run_make("hybrid", "suit-tbs"),
                          "suit-manifest", "suit-tbs", "suit-tbs-pq")
        one, two = f"SUIT_SIG={self.sig}", f"SUIT_SIG_PQ={self.pq_sig}"
        self.assert_refused(self.run_make("hybrid", "suit-envelope", two), "SUIT_SIG=<file>")
        self.assert_refused(self.run_make("hybrid", "suit-envelope", one), "SUIT_SIG_PQ=<file>")
        self.assert_wrote(self.run_make("hybrid", "suit-envelope", one, two), *OUTPUTS)
        envelope = self.output("suit").read_bytes()
        self.assertTrue(envelope.endswith(self.output("suit-manifest").read_bytes()))
        self.assertLess(0, envelope.find(self.sig.read_bytes()))
        self.assertLess(envelope.find(self.sig.read_bytes()),
                        envelope.find(self.pq_sig.read_bytes()))

    def test_a_signature_file_may_have_a_space_in_its_name(self):
        one = f"SUIT_SIG={self.file('es256 of image.sig', os.urandom(64))}"
        two = f"SUIT_SIG_PQ={self.file('pq of image.sig', os.urandom(1776))}"
        self.assert_wrote(self.run_make("hybrid", "suit-tbs"),
                          "suit-manifest", "suit-tbs", "suit-tbs-pq")
        self.assert_wrote(self.run_make("hybrid", "suit-envelope", one, two), *OUTPUTS)
        self.assert_wrote(self.run_make("classical", "suit-tbs"),
                          "suit-manifest", "suit-tbs", "suit")
        self.assert_wrote(self.run_make("classical", "suit-envelope", one),
                          "suit-manifest", "suit-tbs", "suit")

    def test_a_classical_board_drops_a_hybrid_builds_second_file(self):
        self.assert_wrote(self.run_make("hybrid", "suit-tbs"),
                          "suit-manifest", "suit-tbs", "suit-tbs-pq")
        hybrid = [self.output(s).read_bytes() for s in ("suit-manifest", "suit-tbs")]
        got = self.run_make("classical", "suit-tbs")
        self.assert_wrote(got, "suit-manifest", "suit-tbs")
        self.assertNotIn("suit-tbs-pq", got.stdout)
        # One manifest, and the first file to sign, whatever the class.
        self.assertEqual([self.output(s).read_bytes() for s in ("suit-manifest", "suit-tbs")],
                         hybrid)

    def test_a_classical_envelope_takes_one_signature(self):
        self.assert_wrote(self.run_make("classical", "suit-tbs"), "suit-manifest", "suit-tbs")
        one, two = f"SUIT_SIG={self.sig}", f"SUIT_SIG_PQ={self.pq_sig}"
        self.assert_refused(self.run_make("classical", "suit-envelope", one, two),
                            "takes one signature")
        self.assert_refused(self.run_make("classical", "suit-envelope"), "SUIT_SIG=<file>")
        self.assert_wrote(self.run_make("classical", "suit-envelope", one),
                          "suit-manifest", "suit-tbs", "suit")

    def seal(self, signature_class):
        """The steps up to make image-seal, which writes the record."""
        sigs = [f"SUIT_SIG={self.sig}"]
        if signature_class == "hybrid":
            sigs.append(f"SUIT_SIG_PQ={self.pq_sig}")
        for goal, *args in (("suit-tbs",), ("suit-envelope", *sigs), ("image-tbs",),
                            ("image-seal", f"IMAGE_SIG={self.sig}")):
            got = self.run_make(signature_class, goal, *args)
            self.assertEqual(got.returncode, 0, got.stdout + got.stderr)
        self.assertIn(f"{self.output('signatures.json')}\n", got.stdout)
        return json.loads(self.output("signatures.json").read_text())["signatures"]

    def test_image_seal_records_the_class_of_each_signature(self):
        trailer = {"covers": "trailer", "algorithm": "ECDSA-SHA256", "class": "classical"}
        self.assertEqual(self.seal("hybrid"), [
            trailer,
            {"covers": "manifest", "algorithm": "ECDSA-SHA256+HSS-LMS", "class": "hybrid"}])
        self.assertEqual(self.seal("classical"), [
            trailer,
            {"covers": "manifest", "algorithm": "ECDSA-SHA256", "class": "classical"}])

    def test_a_refused_seal_leaves_no_earlier_record(self):
        self.seal("classical")
        short = self.file("short.sig", os.urandom(63))
        got = self.run_make("classical", "image-seal", f"IMAGE_SIG={short}")
        self.assertNotEqual(got.returncode, 0, got.stdout)
        self.assertFalse(self.output("signatures.json").exists())


if __name__ == "__main__":
    unittest.main()
