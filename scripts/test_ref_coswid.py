# SPDX-License-Identifier: AGPL-3.0-or-later
"""scripts/ref_coswid.py: one layer's reference CoSWID (#1555)."""
import os
import re
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ref_coswid  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIGEST = bytes(range(0xE0, 0x100))


def vector(name):
    """A byte array from testdata/uccs_vectors.h."""
    with open(os.path.join(ROOT, "testdata", "uccs_vectors.h")) as f:
        text = f.read()
    m = re.search(r"#define " + name + r" \\\n((?:\s*\"[^\"]*\"\s*\\?\n)+)", text)
    return bytes(int(x, 16) for x in re.findall(r"\\x([0-9A-Fa-f]{2})", m.group(1)))


class Reference(unittest.TestCase):
    def test_the_bytes_are_pinned(self):
        want = bytes.fromhex(
            "a5"
            "0050bcc710071a6653c1967ef0d3d5ede421"
            "0163746677"
            "02a2181f63746677182101"
            "06a111" "81" "a2" "07" "8201" "5820") + DIGEST + bytes.fromhex(
            "1818" "626677"
            "0c00")
        self.assertEqual(want, ref_coswid.reference("fw", DIGEST))

    def test_its_items_are_the_evidence_coswids_but_payload_for_evidence(self):
        # The device's version-3 CoSWID, from slice 2's vector: everything up
        # to the evidence key (3) is the reference's up to payload (6), and
        # the file-entry for "fw" is the same bytes under both.
        ev = vector("TFWV_UCCS_V3_FW")
        fw = vector("TFWV_UCCS_FWHASH")
        ref = ref_coswid.reference("fw", fw)
        start = ev.index(ref[:18])
        common = ref.index(bytes([0x06, 0xA1]))
        self.assertEqual(ref[:common], ev[start:start + common])
        self.assertEqual(0x03, ev[start + common])
        entry = ref[common + 4:-2]
        self.assertIn(entry, ev)

    def test_the_app_layer_is_named_app(self):
        tag = ref_coswid.reference("app", DIGEST)
        self.assertTrue(tag.endswith(bytes.fromhex("1818" "63617070" "0c00")))

    def test_an_unknown_layer_and_a_short_digest_are_refused(self):
        with self.assertRaises(ValueError):
            ref_coswid.reference("kernel", DIGEST)
        with self.assertRaises(ValueError):
            ref_coswid.reference("fw", DIGEST[:31])
        self.assertEqual(2, ref_coswid.main(["--fs-name", "fw", "--digest", "zz", "--out", os.devnull]))

    def test_main_writes_the_file(self):
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, "fw.coswid")
            self.assertEqual(0, ref_coswid.main(["--fs-name", "fw", "--digest", DIGEST.hex(), "--out", out]))
            with open(out, "rb") as f:
                self.assertEqual(ref_coswid.reference("fw", DIGEST), f.read())


if __name__ == "__main__":
    unittest.main()
