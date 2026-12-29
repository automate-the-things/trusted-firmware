# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""ref_coswid.py refuses a layer name given twice."""
import contextlib
import io
import os
import tempfile
import unittest

import ref_coswid

TAG_ID = bytes(range(16))
FIRST = bytes([0x11]) * 32
SECOND = bytes([0x22]) * 32


class LayerNamedTwice(unittest.TestCase):
    def test_reference_refuses_it(self):
        for layers in ([("fw", FIRST), ("fw", SECOND)],
                       [("fw", FIRST), ("fw", FIRST)],
                       [("fw", FIRST), ("app", FIRST), ("app", SECOND)]):
            with self.subTest(layers=[name for name, _ in layers]):
                with self.assertRaisesRegex(ValueError, "given twice"):
                    ref_coswid.reference(TAG_ID, "1.2.3", layers)

    def test_one_digest_under_two_names_is_accepted(self):
        self.assertTrue(ref_coswid.reference(TAG_ID, "1.2.3", [("fw", FIRST), ("app", FIRST)]))

    def test_command_line_refuses_it_and_writes_nothing(self):
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, "ref.coswid")
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                rc = ref_coswid.main(["--tag-name", "test", "--version", "1.2.3",
                                      "--layer", "fw=" + FIRST.hex(),
                                      "--layer", "fw=" + SECOND.hex(), "--out", out])
            self.assertEqual(rc, 2)
            self.assertIn("'fw' is given twice", err.getvalue())
            self.assertFalse(os.path.exists(out))


if __name__ == "__main__":
    unittest.main()
