# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Tests of scripts/tfm-smoke-attest-check.py, the DICE smoke's ATTEST
signature check (row #608, slice 9a): frames signed here with a fresh key."""

import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))

# cryptography is optional on the host (the stdlib-only rule of
# test_ci_workflow_text.py): the check script imports it too, so it is
# loaded inside the same guard and the tests skip without it.
try:
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature

    spec = importlib.util.spec_from_file_location(
        "tfm_smoke_attest_check", os.path.join(HERE, "tfm-smoke-attest-check.py"))
    chk = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(chk)
    HAVE_CRYPTOGRAPHY = True
except ImportError:
    HAVE_CRYPTOGRAPHY = False


def c_bytes(name, b):
    return "#define %s { %s }\n" % (name, ", ".join("0x%02x" % v for v in b))


@unittest.skipUnless(HAVE_CRYPTOGRAPHY, "the ATTEST check needs cryptography")
class AttestCheck(unittest.TestCase):
    def setUp(self):
        self.key = ec.generate_private_key(ec.SECP256R1())
        n = self.key.public_key().public_numbers()
        self.pub = n.x.to_bytes(32, "big") + n.y.to_bytes(32, "big")
        head = bytes([1]) + bytes(range(0xa0, 0xb0)) + bytes([0x50] * 16) + bytes([0x70] * 32)
        self.head = head
        body = head + bytes(4) + (1234).to_bytes(4, "little")
        r, s = decode_dss_signature(self.key.sign(body, ec.ECDSA(hashes.SHA256())))
        self.frame = body + bytes([0x11]) + r.to_bytes(32, "big") + s.to_bytes(32, "big") + bytes(26)
        self.header = c_bytes("TFW_DICE_SMOKE_DEVICEID_PUB", self.pub) + \
            c_bytes("TFW_DICE_SMOKE_ATTEST_HEAD", head)

    def log(self, frame):
        return "[INF] boot\ntfw-dice-smoke: ATTEST %s\r\ntfw-dice-smoke: PASS\n" % frame.hex()

    def test_signed_frame_passes(self):
        chk.check(self.log(self.frame), self.header)

    def test_tampered_signature_fails(self):
        bad = bytearray(self.frame)
        bad[chk.OFF_SIG + 5] ^= 1
        with self.assertRaisesRegex(chk.CheckError, "does not verify"):
            chk.check(self.log(bytes(bad)), self.header)

    def test_tampered_signed_bytes_fail(self):
        bad = bytearray(self.frame)
        bad[70] ^= 1
        with self.assertRaisesRegex(chk.CheckError, "does not verify"):
            chk.check(self.log(bytes(bad)), self.header)

    def test_other_key_fails(self):
        n = ec.generate_private_key(ec.SECP256R1()).public_key().public_numbers()
        other = n.x.to_bytes(32, "big") + n.y.to_bytes(32, "big")
        header = c_bytes("TFW_DICE_SMOKE_DEVICEID_PUB", other) + \
            c_bytes("TFW_DICE_SMOKE_ATTEST_HEAD", self.head)
        with self.assertRaisesRegex(chk.CheckError, "does not verify"):
            chk.check(self.log(self.frame), header)

    def test_wrong_head_fails(self):
        header = c_bytes("TFW_DICE_SMOKE_DEVICEID_PUB", self.pub) + \
            c_bytes("TFW_DICE_SMOKE_ATTEST_HEAD", bytes(65))
        with self.assertRaisesRegex(chk.CheckError, "head"):
            chk.check(self.log(self.frame), header)

    def test_another_firmware_hash_fails(self):
        # A partition that got no measurement signs 32 zero bytes: a good
        # signature, and not the image's evidence.
        header = c_bytes("TFW_DICE_SMOKE_DEVICEID_PUB", self.pub) + \
            c_bytes("TFW_DICE_SMOKE_ATTEST_HEAD", self.head[:33] + bytes(32))
        with self.assertRaisesRegex(chk.CheckError, "firmware hash is not the signed image's"):
            chk.check(self.log(self.frame), header)

    def test_a_header_without_the_firmware_hash_is_refused(self):
        # make tfm-smoke-expected's header, which names no image.
        header = c_bytes("TFW_DICE_SMOKE_DEVICEID_PUB", self.pub) + \
            c_bytes("TFW_DICE_SMOKE_ATTEST_HEAD", self.head[:33])
        with self.assertRaisesRegex(chk.CheckError, "33 bytes, want 65"):
            chk.check(self.log(self.frame), header)

    def test_missing_or_short_line_fails(self):
        with self.assertRaisesRegex(chk.CheckError, "0 ATTEST lines"):
            chk.check("tfw-dice-smoke: PASS\n", self.header)
        with self.assertRaisesRegex(chk.CheckError, "hex digits"):
            chk.check(self.log(self.frame[:-1]), self.header)


if __name__ == "__main__":
    unittest.main()
