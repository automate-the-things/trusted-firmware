# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# scripts/verify-vectors.sh is the only thing that keeps the C and Go mirrors
# of the wire vectors equal, and each of its blocks is a sed pattern. A
# pattern that stops matching makes both sides empty and the block "agree",
# so this pins the counts the real pair has and makes each kind of drift a
# failure. Each case copies the real pair into a temp dir under the paths the
# script reads, edits the copy and runs the real script there (#629).
#
# VERIFY_VECTORS_SCRIPT points the suite at a scratch copy of the script; it
# exists only to prove the suite bites a mutated script and is never set by
# the Makefile.

import os
import re
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
SCRIPT = os.environ.get("VERIFY_VECTORS_SCRIPT") or os.path.join(HERE, "verify-vectors.sh")
C = os.path.join("testdata", "vectors.h")
G = os.path.join("sdk", "go", "internal", "vectors", "vectors.go")
A = os.path.join("sdk", "go", "ota_auth_vectors_test.go")

# What the real pair carries today. A new vector moves a count here; a sed
# pattern that stops matching moves it to 0 and turns test_real_pair red.
AGREE = [
    "wire vectors agree: 7 CRC values and 37 wire frames, both languages",
    "SYS_INFO reply vectors agree: 6 values, both languages",
    "CAPS reply vectors agree: 2 values, both languages",
    "APP_INFO reply vectors agree: 3 values, both languages",
    "APP_CMD vectors agree: 8 values, both languages",
    "application evidence vectors agree: 3 values, both languages",
    "image trailer vectors agree: 10 values, both languages",
    "SHA-256 vectors hold: 3 digests recomputed",
    "HMAC-SHA-256 vector holds: 1 tag recomputed",
    "CSR vectors hold: 2 digests recomputed",
    "OTA_ACTIVATE vectors agree: 1 value, both languages",
]

# One vector of each family that is compared by name: what the script calls the
# family, the C macro and the Go constant.
FAMILIES = [
    ("SYS_INFO reply", "TFWV_SYSINFO_OLD_REPLY", "SysInfoOldReply"),
    ("CAPS reply", "TFWV_CAPS_PIN13_REPLY", "CapsPin13Reply"),
    ("APP_INFO reply", "TFWV_APPINFO_REFUSED_REPLY", "AppInfoRefusedReply"),
    ("APP_CMD", "TFWV_APPCMD_TRAILING_REQUEST", "AppCmdTrailingRequest"),
    ("application evidence", "TFWV_APPEV_WITH_UCCS", "AppEvWithUccs"),
    ("image trailer", "TFWV_TRAILER_DEVIMAGE_SPAN", "TrailerDevImageSpan"),
]


class TestVerifyVectors(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        for rel in (C, G, A):
            dst = os.path.join(self.tmp.name, rel)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(os.path.join(REPO, rel), dst)

    def read(self, rel):
        with open(os.path.join(self.tmp.name, rel), encoding="utf-8") as f:
            return f.read().split("\n")

    def write(self, rel, lines):
        with open(os.path.join(self.tmp.name, rel), "w", encoding="utf-8") as f:
            f.write("\n".join(lines))

    def edit(self, rel, pattern, fn, count=1):
        """Apply fn to the first `count` lines matching pattern; return the
        (old, new) pairs. fn returning None deletes the line."""
        lines, out, done = self.read(rel), [], []
        rx = re.compile(pattern)
        for line in lines:
            if len(done) < count and rx.search(line):
                new = fn(line)
                done.append((line, new))
                if new is not None:
                    out.append(new)
            else:
                out.append(line)
        self.assertEqual(len(done), count, f"{pattern!r} matched too few lines of {rel}")
        self.write(rel, out)
        return done

    def run_script(self):
        return subprocess.run(["bash", SCRIPT], cwd=self.tmp.name,
                              capture_output=True, text=True, timeout=60)

    def assertFails(self, r, *needles):
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        for n in needles:
            self.assertIn(n, r.stdout)

    # (1) The unedited pair agrees, block by block, at today's counts.
    def test_real_pair(self):
        r = self.run_script()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(r.stdout.splitlines(), AGREE)

    # (2) A CRC result one side has and the other does not.
    def test_crc_value_drift(self):
        with self.subTest("C value changed"):
            self.edit(C, r"^#define TFWV_CRC_CHECK_RESULT ",
                      lambda l: l.replace("0x29B1u", "0x29B2u"))
            r = self.run_script()
            self.assertFails(r, f"value(s) in {C} with no counterpart in {G}:",
                             "  0x29b2", "  0x29b1")
        with self.subTest("C-only value"):
            self.setUp()
            self.edit(C, r"^#define TFWV_CRC_CHECK_RESULT ",
                      lambda l: l + "\n#define TFWV_CRC_EXTRA_RESULT  0xBEEFu")
            r = self.run_script()
            self.assertFails(r, f"value(s) in {C} with no counterpart in {G}:", "  0xbeef")
            self.assertNotIn("with no counterpart in " + C, r.stdout)

    # (3) A wire frame the Go side no longer pins.
    def test_frame_missing_in_go(self):
        [(old, _)] = self.edit(G, r'^\tFrame[A-Za-z0-9]* *= *"', lambda l: None)
        frame = re.search(r'"(.*)"', old).group(1)
        r = self.run_script()
        self.assertFails(r, f"wire frame(s) in {C} with no counterpart in {G}:", frame)

    # (4) A SYS_INFO reply string that differs.
    def test_sysinfo_string_drift(self):
        self.edit(G, r'^\tSysInfo[A-Za-z]* *= *"', lambda l: l.replace('"\\x78', '"\\x79', 1))
        r = self.run_script()
        self.assertFails(r, "SYS_INFO reply vectors differ:",
                         f"  {C}: sysinfooldreply 78", f"  {G}: sysinfooldreply 79")

    # (5) Two CAPS replies that swap names: same value set, different pairing.
    def test_caps_swapped(self):
        lines = self.read(C)
        i = next(n for n, l in enumerate(lines) if l.startswith("#define TFWV_CAPS_PROTO_REPLY "))
        j = next(n for n, l in enumerate(lines) if l.startswith("#define TFWV_CAPS_PIN13_REPLY "))
        val = lambda l: l[l.index('"'):]
        lines[i], lines[j] = (lines[i][:lines[i].index('"')] + val(lines[j]),
                              lines[j][:lines[j].index('"')] + val(lines[i]))
        self.write(C, lines)
        r = self.run_script()
        self.assertFails(r, "CAPS reply vectors differ:")

    # (6) An image trailer span that differs.
    def test_trailer_span_drift(self):
        self.edit(C, r'^#define TFWV_TRAILER_ATTINY85_SPAN "',
                  lambda l: l.replace('"\\x54', '"\\x55', 1))
        r = self.run_script()
        self.assertFails(r, "image trailer vectors differ:")

    # (7) No CAPS vectors at all is a failure, not an empty agreement.
    def test_caps_missing(self):
        lines = [l for l in self.read(C) if "TFWV_CAPS_" not in l]
        self.write(C, lines)
        r = self.run_script()
        self.assertFails(r, f"no CAPS reply vectors found in {C}")

    # (8) No CRC result, wire frame or SYS_INFO vector on either side is a failure, not an empty agreement.
    def test_empty_blocks_fail(self):
        for name, c_key, g_rx, msg in (
                ("CRC", "TFWV_CRC_", r"^\tCRC[A-Za-z]* *= *0x", "CRC result"),
                ("frame", "TFWV_FRAME_", r'^\tFrame[A-Za-z0-9]* *= *"', "wire frame"),
                ("SYS_INFO", "TFWV_SYSINFO_", r'^\tSysInfo[A-Za-z]* *= *"', "SYS_INFO reply")):
            with self.subTest(name):
                self.setUp()
                self.write(C, [l for l in self.read(C) if c_key not in l])
                self.write(G, [l for l in self.read(G) if not re.search(g_rx, l)])
                r = self.run_script()
                self.assertFails(r, f"no {msg} vectors found in {C}")

    def value_line(self, name):
        """The index of the first line of the macro's value."""
        lines = self.read(C)
        i = next(n for n, l in enumerate(lines) if re.match(rf"#define {name}\b", l))
        return i + 1 if lines[i].endswith("\\") else i

    # (9) One changed literal in any vector that is recomputed or that the
    # OTA_ACTIVATE block compares.
    def test_one_literal_changed(self):
        for name, old, new, msg in (
                ("TFWV_SHA256_ABC_INPUT", '"abc"', '"abd"', "TFWV_SHA256_ABC in"),
                ("TFWV_SHA256_ABC", '"ba', '"bb', "TFWV_SHA256_ABC in"),
                ("TFWV_SHA256_EMPTY", '"e3', '"e4', "TFWV_SHA256_EMPTY in"),
                ("TFWV_SHA256_448_INPUT", '"abcd', '"abce', "TFWV_SHA256_448 in"),
                ("TFWV_SHA256_448", '"24', '"25', "TFWV_SHA256_448 in"),
                ("TFWV_HMAC_TC1_KEY_BYTE", "0x0bu", "0x0cu", "TFWV_HMAC_TC1 in"),
                ("TFWV_HMAC_TC1_KEY_LEN", "20u", "21u", "TFWV_HMAC_TC1 in"),
                ("TFWV_HMAC_TC1_DATA", "Hi", "Ho", "TFWV_HMAC_TC1 in"),
                ("TFWV_HMAC_TC1", '"b0', '"b1', "TFWV_HMAC_TC1 in"),
                ("TFWV_CSR_CRI_LEN", "365u", "366u", "TFWV_CSR_CRI in"),
                ("TFWV_CSR_CRI", '"\\x30', '"\\x31', "TFWV_CSR_CRI_DIGEST in"),
                ("TFWV_CSR_CRI_DIGEST", '"\\x32', '"\\x33', "TFWV_CSR_CRI_DIGEST in"),
                ("TFWV_CSR_V2_CRI_LEN", "470u", "471u", "TFWV_CSR_V2_CRI in"),
                ("TFWV_CSR_V2_CRI", '"\\x30', '"\\x31', "TFWV_CSR_V2_CRI_DIGEST in"),
                ("TFWV_CSR_V2_CRI_DIGEST", '"\\xBB', '"\\xBC', "TFWV_CSR_V2_CRI_DIGEST in"),
                ("TFWV_OTA_ACTIVATE_SIG_STRUCTURE", '"\\x84', '"\\x85',
                 "OTA_ACTIVATE vectors differ:"),
                ("TFWV_OTA_ACTIVATE_SIG_STRUCTURE_HASH_AT", "39u", "40u",
                 "the OTA_ACTIVATE measurement in")):
            with self.subTest(name):
                self.setUp()
                lines, i = self.read(C), self.value_line(name)
                self.assertIn(old, lines[i])
                lines[i] = lines[i].replace(old, new, 1)
                self.write(C, lines)
                self.assertFails(self.run_script(), msg)
        with self.subTest("Go"):
            self.setUp()
            self.edit(A, r"^const otaActivateSigStructure = ", lambda l: l.replace('"84', '"85'))
            self.assertFails(self.run_script(), "OTA_ACTIVATE vectors differ:")

    # (10) A vector that lost the escape of one byte still has every hex digit, and
    # is a failure all the same.
    def test_lost_escape_fails(self):
        for name, msg in (
                ("TFWV_CSR_CRI", "TFWV_CSR_CRI in"),
                ("TFWV_CSR_CRI_DIGEST", "TFWV_CSR_CRI_DIGEST in"),
                ("TFWV_CSR_V2_CRI", "TFWV_CSR_V2_CRI in"),
                ("TFWV_CSR_V2_CRI_DIGEST", "TFWV_CSR_V2_CRI_DIGEST in"),
                ("TFWV_OTA_ACTIVATE_SIG_STRUCTURE", "not \\xHH throughout: ")):
            with self.subTest(name):
                self.setUp()
                lines, i = self.read(C), self.value_line(name)
                self.assertIn("\\x", lines[i])
                lines[i] = lines[i].replace("\\x", "", 1)
                self.write(C, lines)
                self.assertFails(self.run_script(), msg)

    # (11) A number is one literal: only blanks and one comment may follow it.
    def test_text_after_a_number_fails(self):
        for name, num, msg in (
                ("TFWV_HMAC_TC1_KEY_BYTE", "0x0bu", "no HMAC vector found in"),
                ("TFWV_HMAC_TC1_KEY_LEN", "20u", "no HMAC vector found in"),
                ("TFWV_CSR_CRI_LEN", "365u", "TFWV_CSR_CRI in"),
                ("TFWV_CSR_V2_CRI_LEN", "470u", "TFWV_CSR_V2_CRI in"),
                ("TFWV_OTA_ACTIVATE_SIG_STRUCTURE_HASH_AT", "39u", "HASH_AT says ''")):
            for tail, ok in ((" + 1u", False), (" /* a */ + 1u /* b */", False),
                             ("  /* a * b */ ", True), (" // a * b", True), ("  //", True),
                             (" // a \\", False), (" + 1u // a", False)):
                with self.subTest(name, tail=tail):
                    self.setUp()
                    self.edit(C, rf"^#define {name}\b",
                              lambda l: l[:l.index(num) + len(num)] + tail)
                    r = self.run_script()
                    if ok:
                        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                    else:
                        self.assertFails(r, msg)

    # (12) An escape ends with its C string fragment: "\x8" "4" is two bytes.
    def test_split_escape_fails(self):
        for name in ("TFWV_CSR_CRI", "TFWV_CSR_V2_CRI", "TFWV_OTA_ACTIVATE_SIG_STRUCTURE"):
            with self.subTest(name):
                self.setUp()
                lines, i = self.read(C), self.value_line(name)
                lines[i], n = re.subn(r'"(\\x[0-9A-F])([0-9A-F])', r'"\1" "\2', lines[i], count=1)
                self.assertEqual(n, 1)
                self.write(C, lines)
                self.assertFails(self.run_script(), "not \\xHH throughout: ")

    # (13) bash reads \0060 as one byte, 0x30, and C as two: the CSR text is
    # \xHH throughout or it is refused, whatever bash makes of it.
    def test_octal_escape_in_csr_fails(self):
        for name in ("TFWV_CSR_CRI", "TFWV_CSR_V2_CRI"):
            with self.subTest(name):
                self.setUp()
                lines, i = self.read(C), self.value_line(name)
                self.assertIn('"\\x30', lines[i])
                lines[i] = lines[i].replace('"\\x30', '"\\0060', 1)
                self.write(C, lines)
                self.assertFails(self.run_script(), f"{name} in {C} is not \\xHH throughout: ")

    # (14) Only a // comment may follow a Go CRC value, and nothing a Go frame. A
    # line that breaks this is reported even when C has no such vector.
    def test_text_after_a_go_literal_fails(self):
        for name, tail, shown in (
                ("CRCZeroZero", " + 1", "  0x1d0f + 1"),
                ("CRCZeroZero", "0", "  0x1d0f0"),
                ("CRCZeroZero", " + 1 // a", "  0x1d0f + 1 // a"),
                ("CRCZeroZero", " // a", None),
                ("FrameHSMHeartbeatReq", ' + "\\x00"', '" + "\\x00'),
                ("FrameHSMHeartbeatReq", "[1:]", '"[1:]')):
            with self.subTest(name, tail=tail):
                self.setUp()
                self.edit(G, rf"^\t{name} *= ", lambda l: l + tail)
                r = self.run_script()
                if shown is None:
                    self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                else:
                    self.assertFails(r, f"in {G} with no counterpart in {C}:", shown)
        for line, shown in (("\tCRCExtra = 0xBEEF + 1", "  0xbeef + 1"),
                            ('\tFrameExtra = "\\xa5"[1:]', '"\\xa5"[1:]')):
            with self.subTest(line):
                self.setUp()
                self.edit(G, r"^\tCRCZeroZero *= ", lambda l: l + "\n" + line)
                self.assertFails(self.run_script(), f"in {G} with no counterpart in {C}:", shown)

    # (15) A macro of those families that is not there is a failure too.
    def test_missing_macro_fails(self):
        lines = self.read(C)
        names = [m.group(1) for l in lines if (m := re.match(
            r"#define (TFWV_(?:SHA256|HMAC|CSR|OTA_ACTIVATE)_\w+)", l))]
        self.assertEqual(len(names), 17)
        for name in names:
            with self.subTest(name):
                self.setUp()
                self.edit(C, rf"^#define {name}\b", lambda l: l.replace("TFWV_", "GONE_", 1))
                self.assertFails(self.run_script(), C)

    # (16) The SHA-256 and HMAC inputs are read as C reads them, one fragment at
    # a time. Each refused spelling is one that bash alone reads as the old bytes.
    def test_input_spelling(self):
        for name, old, new, ok in (
                ("TFWV_HMAC_TC1_DATA", '"Hi There"', r'"\x4" "8i There"', False),
                ("TFWV_HMAC_TC1_DATA", '"Hi There"', r'"\0110i There"', False),
                ("TFWV_HMAC_TC1_DATA", '"Hi There"', r'"\x48i" " There"', True),
                ("TFWV_SHA256_ABC_INPUT", '"abc"', r'"\x6" "1bc"', False),
                ("TFWV_SHA256_ABC_INPUT", '"abc"', r'"\0141bc"', False),
                ("TFWV_SHA256_ABC_INPUT", '"abc"', r'"\x61bc"', False),
                ("TFWV_SHA256_ABC_INPUT", '"abc"', r'"\x61" "bc"', True)):
            with self.subTest(name, new=new):
                self.setUp()
                lines, i = self.read(C), self.value_line(name)
                self.assertIn(old, lines[i])
                lines[i] = lines[i].replace(old, new, 1)
                self.write(C, lines)
                r = self.run_script()
                if ok:
                    self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                else:
                    self.assertFails(r, f"{name} in {C} is not plain text and \\xHH: ")

    # (17) C reads every hex digit after \x and Go two, so a frame the two sides
    # spell alike is the same bytes only when it is \xHH throughout.
    def test_frame_not_hex_escapes_fails(self):
        c_line = '#define TFWV_FRAME_EXTRA "%s"'
        for text in (r"\x0a5", r"\xa", r"\xa5A", r"\012", ""):
            with self.subTest(text):
                self.setUp()
                self.edit(C, r"^#define TFWV_CRC_CHECK_RESULT ",
                          lambda l: l + "\n" + c_line % text)
                self.edit(G, r"^\tCRCZeroZero *= ", lambda l: l + f'\n\tFrameExtra = "{text}"')
                self.assertFails(self.run_script(),
                                 f"wire frame(s) in {C} that are not \\xHH throughout:\n"
                                 + c_line % text,
                                 f"wire frame(s) in {G} that are not \\xHH throughout:\n"
                                 f'\tFrameExtra = "{text}"')

    # (18) A string that a backslash continues on the next line is refused, also
    # when the fragments that close on their line hold the whole vector.
    def test_continued_string_fails(self):
        for name, msg in (
                ("TFWV_SHA256_ABC_INPUT", "TFWV_SHA256_ABC_INPUT in"),
                ("TFWV_SHA256_ABC", "TFWV_SHA256_ABC in"),
                ("TFWV_HMAC_TC1_DATA", "TFWV_HMAC_TC1_DATA in"),
                ("TFWV_HMAC_TC1", "TFWV_HMAC_TC1 in"),
                ("TFWV_CSR_CRI", "TFWV_CSR_CRI in"),
                ("TFWV_CSR_CRI_DIGEST", "TFWV_CSR_CRI_DIGEST in"),
                ("TFWV_OTA_ACTIVATE_SIG_STRUCTURE", "OTA_ACTIVATE vectors differ:")):
            for cont in ('"\\x00\\\n\\x00"', '"\\\n00"', '"\\"\\\n00"'):
                with self.subTest(name, cont=cont):
                    self.setUp()
                    lines, i = self.read(C), self.value_line(name)
                    while lines[i].endswith("\\"):
                        i += 1
                    lines[i] += " " + cont
                    self.write(C, lines)
                    self.assertFails(self.run_script(), msg)

    # (19) A C CRC result or frame that is more than its literal is reported by
    # name, also when Go has no counterpart that would miss it.
    def test_text_after_a_c_literal_fails(self):
        crc = f"CRC result(s) in {C} that are not one 0x...u literal:\n"
        frame = f"wire frame(s) in {C} that are not \\xHH throughout:\n"
        for line, msg in (
                ("#define TFWV_CRC_EXTRA_RESULT 0xBEEFu + 1u", crc),
                ("#define TFWV_CRC_EXTRA_RESULT 0xBEEF", crc),
                ("#define TFWV_CRC_EXTRA_RESULT \\\n  0xBEEFu", crc),
                ('#define TFWV_FRAME_EXTRA "\\xa5" + 1', frame),
                ('#define TFWV_FRAME_EXTRA "\\xa5" "\\x01"', frame),
                ('#define TFWV_FRAME_EXTRA \\\n  "\\xa5"', frame)):
            with self.subTest(line):
                self.setUp()
                self.edit(C, r"^#define TFWV_CRC_CHECK_RESULT ", lambda l: l + "\n" + line)
                self.assertFails(self.run_script(), msg + line.split("\n")[0])

    # (20) A digit in a CRC macro's name does not hide its value.
    def test_crc_name_with_a_digit(self):
        self.edit(C, r"^#define TFWV_CRC_CHECK_RESULT ",
                  lambda l: l + "\n#define TFWV_CRC_EXTRA2_RESULT 0xBEEFu")
        self.assertFails(self.run_script(),
                         f"value(s) in {C} with no counterpart in {G}:", "  0xbeef")

    def run_families(self, *edits):
        """Run the script on a fresh copy with each (rel, fn) edit made to the
        line of every vector of FAMILIES: one run shows all six families."""
        self.setUp()
        for rel, fn in edits:
            for _, macro, const in FAMILIES:
                name = macro if rel == C else const
                [(old, new)] = self.edit(rel, rf"^(#define |\t){name}\b", fn)
                self.assertNotEqual(old, new)
        return self.run_script()

    def assertRefused(self, r, what, rel, name):
        self.assertFails(r, f"{what} vector(s) in {rel} that are not \\xHH throughout,"
                            f" or one number for a status:\n  {name} ")

    @staticmethod
    def first_byte(new):
        """An edit that spells the first byte of a vector as new."""
        return lambda l: re.sub(r'"\\x..', lambda _: '"' + new, l, count=1)

    # (21) One byte changed on either side, in each family. A printable character
    # that changes only its case is a changed byte.
    def test_family_byte_changed(self):
        for c_byte, g_byte in ((r"\xee", None), (None, r"\xee"), (r"\x41", r"\x61")):
            r = self.run_families(*((rel, self.first_byte(b))
                                    for rel, b in ((C, c_byte), (G, g_byte)) if b))
            for what, _, const in FAMILIES:
                with self.subTest(what, c=c_byte, go=g_byte):
                    self.assertFails(r, f"{what} vectors differ:",
                                     f"  {C}: {const.lower()} {(c_byte or '')[2:]}",
                                     f"  {G}: {const.lower()} {(g_byte or '')[2:]}")
                    self.assertNotIn(f"{what} vectors agree", r.stdout)

    # (22) A byte that is not spelled \xHH is refused by name on each side that
    # has it: a character whose case differs, a lost escape, an escape that C and
    # Go read differently, a short one, an octal one, and no byte at all.
    def test_family_not_hex_escapes_fails(self):
        for c_byte, g_byte in (("A", "a"), ("41", "41"), (r"\x41A", r"\x41A"),
                               (r"\x4", r"\x4"), (r"\101", r"\101"), (None, None)):
            if c_byte is None:
                c_fn = g_fn = lambda l: l[:l.index('"')] + '""'
            else:
                c_fn, g_fn = self.first_byte(c_byte), self.first_byte(g_byte)
            r = self.run_families((C, c_fn), (G, g_fn))
            for what, macro, const in FAMILIES:
                with self.subTest(what, c=c_byte, go=g_byte):
                    self.assertRefused(r, what, C, macro)
                    self.assertRefused(r, what, G, const)

    # (23) A name that one side does not have, in each family.
    def test_family_name_missing(self):
        for rel, other in ((C, G), (G, C)):
            r = self.run_families((rel, lambda l: None))
            for what, _, const in FAMILIES:
                with self.subTest(what, rel=rel):
                    self.assertFails(r, f"{what} vectors differ:\n  {other}: {const.lower()} ")
                    self.assertNotIn(f"  {rel}: ", r.stdout)

    # (24) A vector is one literal on one line: a string or a macro continued on
    # the next line, a second fragment and text after the literal are refused.
    def test_family_more_than_a_literal_fails(self):
        for rel, fn in (
                (C, lambda l: l.replace('"', '"\\\n', 1)),
                (C, lambda l: l.replace('"', '\\\n  "', 1)),
                (C, lambda l: l[:-1] + '\\\n"'),
                (C, lambda l: l + ' "\\x00"'),
                (C, lambda l: l + " + 1"),
                (G, lambda l: l + ' + "\\x00"'),
                (G, lambda l: l + "[1:]"),
                (G, lambda l: l.replace("=", "string =", 1))):
            r = self.run_families((rel, fn))
            for what, macro, const in FAMILIES:
                with self.subTest(what, rel=rel, line=fn('X = "Y"')):
                    self.assertRefused(r, what, rel, macro if rel == C else const)

    # (25) A macro of a family is compared whatever it is called: only a length
    # and an offset are C's own.
    def test_family_other_name(self):
        def extra(tail):
            return lambda l: l + "\n" + re.match(r"#define TFWV_[A-Z]+_", l).group() + tail

        r = self.run_families((C, extra('EXTRA "\\xa5"')))
        for what, macro, _ in FAMILIES:
            with self.subTest(what):
                key = macro.split("_")[1].lower() + "extra"
                self.assertFails(r, f"{what} vectors differ:\n  {C}: {key} a5\n")
        for tail in ("EXTRA_LEN 1u", "EXTRA_HASH_AT 1u"):
            with self.subTest(tail):
                r = self.run_families((C, extra(tail)))
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    # (26) The bytes are the contract, not how a hex digit is spelled.
    def test_family_hex_digit_case(self):
        self.edit(C, r"^#define TFWV_CAPS_PIN13_REPLY\b", lambda l: l.replace(r"\xff", r"\xFF"))
        r = self.run_script()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    # (27) An APP_CMD status is one number on each side, and the same one.
    def test_appcmd_status(self):
        macro, const = "TFWV_APPCMD_UNKNOWN_STATUS", "AppCmdUnknownStatus"
        for rel, name, new, same_form in (
                (C, macro, "8u", True), (G, const, "8", True),
                (C, macro, "7u + 1u", False), (C, macro, "7", False),
                (G, const, "7 + 1", False)):
            with self.subTest(rel, new=new):
                self.setUp()
                self.edit(rel, rf"^(#define |\t){name}\b", lambda l: re.sub(r"7u?$", new, l))
                r = self.run_script()
                if same_form:
                    self.assertFails(r, "APP_CMD vectors differ:",
                                     f"  {C}: appcmdunknownstatus ", f"  {G}: appcmdunknownstatus ",
                                     f"  {rel}: appcmdunknownstatus 8")
                else:
                    self.assertRefused(r, "APP_CMD", rel, name)

    # (28) A status is a number: a string whose hex digits are the other side's
    # decimal ones is refused by name, however the name spells its last word.
    def test_status_string_fails(self):
        macro, const = "TFWV_APPCMD_STOPPED_STATUS", "AppCmdStoppedStatus"
        for rel, old, name in (
                (C, macro, macro), (C, macro, "TFWV_APPCMD_STOPPEDSTATUS"),
                (G, const, const), (G, const, "AppCmdStoppedstatus")):
            with self.subTest(rel, name=name):
                self.setUp()
                self.edit(rel, rf"^(#define |\t){old}\b",
                          lambda l: re.sub(r"\b19u?$", r'"\\x19"', l.replace(old, name)))
                self.assertRefused(self.run_script(), "APP_CMD", rel, name)

    # (29) Two names of one side that compare as the same name are refused by
    # name, also where the other side has the same two values under them.
    def test_family_names_that_become_one_fail(self):
        twin = {C: lambda n: "".join(n.rsplit("_", 1)),
                G: lambda n: n[:-1] + n[-1].upper()}

        def add_twin(rel):
            def fn(line):
                name = re.search(r"\w+", line.removeprefix("#define")).group()
                return line + "\n" + self.first_byte(r"\xee")(line.replace(name, twin[rel](name)))
            return fn

        for rels in ((C,), (G,), (C, G)):
            r = self.run_families(*((rel, add_twin(rel)) for rel in rels))
            for what, macro, const in FAMILIES:
                for rel, name in ((C, macro), (G, const)):
                    with self.subTest(what, rels=rels, rel=rel):
                        clash = (f"{what} vectors in {rel} whose names differ only in case or"
                                 f" underscores:\n  {name} and {twin[rel](name)}\n")
                        self.assertEqual((r.returncode, clash in r.stdout), (1, rel in rels))

    # (30) So are two such names with others of the family before, between and
    # after them: each name is held against all the earlier ones.
    def test_family_names_that_become_one_apart_fail(self):
        for rel, name, twin, after in (
                (C, "TFWV_APPCMD_BLINK_REPLY", "TFWV_APPCMD_BLINKREPLY", "TFWV_APPCMD_UNKNOWN_STATUS"),
                (G, "AppCmdBlinkReply", "AppCmdBlinkReplY", "AppCmdUnknownStatus")):
            with self.subTest(rel):
                self.setUp()
                line = next(l for l in self.read(rel) if re.match(rf"(#define |\t){name}\b", l))
                self.edit(rel, rf"^(#define |\t){after}\b",
                          lambda l: l + "\n" + line.replace(name, twin))
                self.assertFails(self.run_script(),
                                 f"APP_CMD vectors in {rel} whose names differ only in case or"
                                 f" underscores:\n  {name} and {twin}\n")


if __name__ == "__main__":
    unittest.main()
