# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Tests of the firmware hash the TF-M proofs expect (make scripts-test):
scripts/tfm-image-hash.py on images built here in MCUboot's layout, and the
two headers of expected values, make tfm-smoke-expected and make
tfm-image-expected. The make tests compile the host tool, which needs the host
compiler and nothing of TF-M."""

import hashlib
import importlib.util
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
SCRIPT = os.path.join(HERE, "tfm-image-hash.py")

sys.path.insert(0, os.path.dirname(SCRIPT))

import ref_coswid  # noqa: E402 (found beside this file)

spec = importlib.util.spec_from_file_location("tfm_image_hash", SCRIPT)
tih = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tih)

SHA256 = 0x10
SIGNATURE = 0x20


def tlv(kind, value):
    return struct.pack("<HH", kind, len(value)) + value


def area(magic, entries):
    return struct.pack("<HH", magic, 4 + len(entries)) + entries


def signed_image(body=b"firmware" * 9, protected=b"", header=0x40, hashes=None, tail=b""):
    """An image as MCUboot's signing tool writes it. protected is the TLVs of
    the protected area, hashes the IMAGE_TLV_SHA256 values in place of the
    image's own, tail what follows the TLVs in the slot."""
    protected = area(0x6908, protected) if protected else b""
    head = struct.pack("<IIHHI", 0x96F3B83D, 0, header, len(protected), len(body))
    data = head.ljust(header, b"\0") + body + protected
    if hashes is None:
        hashes = [hashlib.sha256(data).digest()]
    entries = tlv(0x01, b"k" * 32) + b"".join(tlv(SHA256, h) for h in hashes) + tlv(SIGNATURE, b"s" * 64)
    return data + area(0x6907, entries) + tail


class ImageHash(unittest.TestCase):
    def test_the_hash_covers_header_body_and_protected_tlvs(self):
        body = b"another body"
        protected = tlv(0x50, b"\x01\x02")
        image = signed_image(body, protected)
        covered = 0x40 + len(body) + 4 + len(protected)
        self.assertEqual(tih.image_hash(image), hashlib.sha256(image[:covered]).digest())
        plain = signed_image(body)
        self.assertEqual(tih.image_hash(plain), hashlib.sha256(plain[: 0x40 + len(body)]).digest())
        # What the slot holds after the TLVs is not the image's.
        self.assertEqual(tih.image_hash(signed_image(body, tail=b"\xff" * 40)), tih.image_hash(plain))

    def refused(self, image, reason):
        with self.assertRaisesRegex(tih.ImageError, reason):
            tih.image_hash(image)

    def test_an_image_that_carries_another_hash_is_refused(self):
        image = signed_image(protected=tlv(0x50, b"\x01\x02"))
        for at in (0x20, 0x40, 0x40 + 72 + 9):
            with self.subTest(at=at):
                changed = bytearray(image)
                changed[at] ^= 1
                self.refused(bytes(changed), "is not the image's SHA-256")
        self.refused(signed_image(hashes=[b"\0" * 32]), "is not the image's SHA-256")

    def test_an_image_without_exactly_one_hash_is_refused(self):
        own = tih.image_hash(signed_image())
        self.refused(signed_image(hashes=[]), "0 IMAGE_TLV_SHA256")
        self.refused(signed_image(hashes=[own, own]), "2 IMAGE_TLV_SHA256")

    def test_a_file_of_another_shape_is_refused(self):
        image = signed_image(protected=tlv(0x50, b"\x01\x02"))
        end = 0x40 + 72 + 10
        self.refused(b"", "no MCUboot header")
        self.refused(b"\0" * 64, "no MCUboot header")
        self.refused(signed_image(header=0x40)[:31], "no MCUboot header")
        self.refused(image[: end + 3], "ends before its TLVs")
        self.refused(image[:end] + b"\xff" * 64, "no TLV area 0x6907")
        self.refused(image[:-1], "runs past the image")
        self.refused(image[:end] + struct.pack("<HH", 0x6907, 3), "runs past the image")
        self.refused(image[:end] + area(0x6907, b"\x10\0\x20"), "a TLV runs past its area")
        self.refused(image[:end] + area(0x6907, b"\x10\0\x20\0" + b"h" * 31), "a TLV runs past its area")
        # The header's lengths: its own, and the protected TLVs'.
        for at, value, reason in ((8, 31, "the header is 31 bytes"),
                                  (10, 9, "not as long as the header says")):
            changed = bytearray(image)
            struct.pack_into("<H", changed, at, value)
            self.refused(bytes(changed), reason)
        self.refused(signed_image()[:10] + b"\x08\0" + signed_image()[12:], "no TLV area 0x6908")


class ExpectedHeaders(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)

    def write(self, name, data):
        path = os.path.join(self.dir, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)
        return path

    def make(self, *args, **env):
        # A make above this one hands its own flags down; these runs take none.
        env = {**{k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")}, **env}
        return subprocess.run(["make", "--no-print-directory", "HOST_DIR=" + os.path.join(self.dir, "host"), *args],
                              cwd=REPO, env=env, capture_output=True, text=True, timeout=300)

    def header(self, proc, target):
        self.assertEqual(proc.returncode, 0, proc.stderr)
        path = proc.stdout.rsplit(target + ": ", 1)[1].strip()
        with open(path, encoding="utf-8") as f:
            text = f.read()
        return {name: bytes(int(v, 16) for v in value.split(","))
                for name, value in re.findall(r"#define TFW_DICE_SMOKE_(\w+) \{([^}]*)\}", text)}

    def test_the_images_header_carries_its_hash_and_the_smokes_none(self):
        smoke = self.header(self.make("tfm-smoke-expected"), "tfm-smoke-expected")
        # Version, challenge and UEID: an image cannot hold its own hash.
        self.assertEqual(len(smoke["ATTEST_HEAD"]), 33)
        self.assertNotIn("CRI_DIGEST", smoke)
        digests = []
        for body in (b"one", b"two"):
            signed = self.write("signed.bin", signed_image(body))
            got = self.header(self.make("tfm-image-expected", "TFM_SIGNED=" + signed), "tfm-image-expected")
            self.assertEqual(got["ATTEST_HEAD"], smoke["ATTEST_HEAD"] + tih.image_hash(signed_image(body)))
            self.assertEqual(got["DEVICEID_PUB"], smoke["DEVICEID_PUB"])
            self.assertEqual(len(got["CRI_DIGEST"]), 32)
            digests.append(got["CRI_DIGEST"])
        self.assertNotEqual(*digests)

    def test_version_3s_request_carries_the_secure_images_hash(self):
        v3 = ("TFM_WORK=" + self.dir, "BOARD=mps2-an505", "ALIAS_UCCS_V3=1")
        ns = signed_image(b"our firmware")
        signed = "TFM_SIGNED=" + self.write("tfw-ns/tfw_ns_signed.bin", ns)
        v1 = self.header(self.make("tfm-image-expected", signed), "tfm-image-expected")
        self.write("build/bin/tfm_s_signed.bin", signed_image(b"secure one"))
        proc = self.make("tfm-image-expected", signed, *v3)
        self.assertNotEqual(proc.returncode, 0)
        self.assertIn("holds no secure image that mints version 3", proc.stderr)
        # What scripts/tfm-build.sh --uccs-v3 leaves beside the secure image.
        self.write("alias-v3/alias_v3_id.h", ref_coswid.id_header("tfw:tfm-s", "1.2.3", False, has_s=True).encode())
        self.write("alias-v3/alias_v3_layout.h", ref_coswid.layout_header("1.2.3", False, has_s=True).encode())
        self.write("alias-v3/cflags", b"-DTFW_HWMODEL_BOARD=0x000Au\n")
        digests = [v1["CRI_DIGEST"]]
        for body in (b"secure one", b"secure two"):
            self.write("build/bin/tfm_s_signed.bin", signed_image(body))
            got = self.header(self.make("tfm-image-expected", signed, *v3), "tfm-image-expected")
            self.assertEqual(got["ATTEST_HEAD"], v1["ATTEST_HEAD"])
            self.assertEqual(got["DEVICEID_PUB"], v1["DEVICEID_PUB"])
            digests.append(got["CRI_DIGEST"])
        self.assertEqual(len(set(digests)), 3)
        self.assertEqual(sorted(os.listdir(os.path.join(self.dir, "tfw-ns"))),
                         ["tfw_dice_image_expected.h", "tfw_ns_signed.bin"])

    def test_no_header_is_written_for_an_image_that_carries_another_hash(self):
        signed = self.write("signed.bin", signed_image(hashes=[b"\0" * 32]))
        for args in ((), ("TFM_SIGNED=" + signed + ".none",), ("TFM_SIGNED=" + signed,)):
            with self.subTest(args=args):
                proc = self.make("tfm-image-expected", *args)
                self.assertNotEqual(proc.returncode, 0)
                self.assertNotIn("tfm-image-expected: ", proc.stdout)
        self.assertIn("IMAGE_TLV_SHA256 is not the image's SHA-256", proc.stderr)
        self.assertEqual([n for n in os.listdir(self.dir) if n != "host"], ["signed.bin"])

    def test_the_tool_takes_a_whole_hash_or_none(self):
        self.header(self.make("tfm-smoke-expected"), "tfm-smoke-expected")
        tool = os.path.join(self.dir, "host", "tfm_smoke_expected")
        for args in (("ab" * 31,), ("ab" * 33,), ("ab" * 31 + "xy",), ("",), ("ab" * 32, "ab" * 32)):
            with self.subTest(args=args):
                proc = subprocess.run([tool, *args], capture_output=True, text=True, timeout=60)
                self.assertEqual(proc.returncode, 1)
                self.assertEqual(proc.stdout, "")

    def test_the_wire_suite_expects_the_signed_non_secure_images_hash(self):
        for name in ("build/bin/bl2.axf", "build/bin/tfm_s_signed.bin"):
            self.write(name, b"\0")
        image = signed_image(b"our firmware")
        self.write("tfw-ns/tfw_ns_signed.bin", image)
        proc = self.make("integration-test-tfm-wire", "BOARD=mps2-an505", "TFM_WORK=" + self.dir, QEMU="false")
        # The stub QEMU ends the run at the boot, after the values are printed.
        self.assertNotEqual(proc.returncode, 0)
        self.assertIn("qemu_tfm_wire_test: APP_REFERENCE %s " % tih.image_hash(image).hex(), proc.stdout)


if __name__ == "__main__":
    unittest.main()
