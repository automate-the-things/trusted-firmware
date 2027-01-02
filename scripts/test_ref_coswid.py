# SPDX-License-Identifier: AGPL-3.0-or-later
"""scripts/ref_coswid.py: an image's reference CoSWID (#1555)."""
import contextlib
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ref_coswid  # noqa: E402
from test_tfm_image_hash import signed_image  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIGEST = bytes(range(0xE0, 0x100))


def vector(name):
    """A byte array from testdata/uccs_vectors.h."""
    with open(os.path.join(ROOT, "testdata", "uccs_vectors.h")) as f:
        text = f.read()
    m = re.search(r"#define " + name + r" \\\n((?:\s*\"[^\"]*\"\s*\\?\n)+)", text)
    return bytes(int(x, 16) for x in re.findall(r"\\x([0-9A-Fa-f]{2})", m.group(1)))


TAG_ID = vector("TFWV_UCCS_V3_TAG_ID")
VERSION = "0.5.1"


def as_reference(evidence_set, ref):
    """The evidence CoSWID that ends the claims set, with its evidence key (3)
    read as payload (6): the reference tag the build must write."""
    ev = bytearray(evidence_set[-len(ref):])
    at = ref.index(bytes([0x06, 0xA1, 0x11]))
    self_check = ev[at]
    ev[at] = 0x06
    return bytes(ev), self_check


def der_head(tag, n, form):
    """A DER head in form 1 (tag 81 n) or 2 (tag 82 n n), as the template's."""
    return bytes([tag, 0x80 + form]) + n.to_bytes(form, "big")


def der_evidence(claims, forms):
    """The evidence Extension around a claims set, in alias_tmpl_v3.c's order."""
    b = der_head(0x04, len(claims), forms["CLAIMS"]) + claims
    b = der_head(0x30, len(b), forms["UCCS"]) + b
    b = der_head(0x04, len(b), forms["EVID_OCT"]) + b
    b = bytes([0x06, 0x06, 0x67, 0x81, 0x05, 0x05, 0x04, 0x06, 0x01, 0x01, 0xFF]) + b
    return der_head(0x30, len(b), forms["EVID_EXT"]) + b


def der_tlv(d, at, tag):
    """The content offset and length of the DER element at at, its length in
    the minimal form (X.690 10.1)."""
    assert d[at] == tag, (at, d[at], tag)
    first = d[at + 1]
    if first < 0x80:
        return at + 2, first
    k = first - 0x80
    assert k in (1, 2), first
    n = int.from_bytes(d[at + 2:at + 2 + k], "big")
    assert n >= (0x80 if k == 1 else 0x100), (k, n)
    assert at + 2 + k + n <= len(d)
    return at + 2 + k, n


class Reference(unittest.TestCase):
    def test_one_layer_is_the_evidence_coswid_with_payload_for_evidence(self):
        ref = ref_coswid.reference(TAG_ID, VERSION, [("fw", vector("TFWV_UCCS_FWHASH"))])
        want, key = as_reference(vector("TFWV_UCCS_V3_FW"), ref)
        self.assertEqual(0x03, key)
        self.assertEqual(want, ref)

    def test_two_layers_are_an_array_as_the_evidence_sends_them(self):
        ref = ref_coswid.reference(TAG_ID, VERSION, [("fw", vector("TFWV_UCCS_FWHASH")),
                                                     ("app", vector("TFWV_UCCS_APPHASH"))])
        want, key = as_reference(vector("TFWV_UCCS_V3_FW_APP"), ref)
        self.assertEqual(0x03, key)
        self.assertEqual(want, ref)
        self.assertIn(bytes([0x11, 0x82]), ref)

    def test_the_tag_id_is_a_name_based_uuid(self):
        a = ref_coswid.tag_id_for("tfw:b:t:none:1")
        self.assertEqual(16, len(a))
        self.assertEqual(0x50, a[6] & 0xF0)
        self.assertEqual(a, ref_coswid.tag_id_for("tfw:b:t:none:1"))
        self.assertNotEqual(a, ref_coswid.tag_id_for("tfw:b:t:app:1"))

    def test_bad_inputs_are_refused(self):
        with self.assertRaises(ValueError):
            ref_coswid.reference(TAG_ID, VERSION, [("kernel", DIGEST)])
        with self.assertRaises(ValueError):
            ref_coswid.reference(TAG_ID, VERSION, [("fw", DIGEST[:31])])
        with self.assertRaises(ValueError):
            ref_coswid.reference(TAG_ID, "", [("fw", DIGEST)])
        with self.assertRaises(ValueError):
            ref_coswid.reference(TAG_ID, VERSION, [])
        self.assertEqual(2, ref_coswid.main(["--tag-name", "n", "--version", VERSION,
                                             "--layer", "fw=zz", "--out", os.devnull]))
        self.assertEqual(2, ref_coswid.main(["--layer", "fw=" + DIGEST.hex()]))

    def test_the_missing_measurement_is_never_a_reference(self):
        # The firmware sends 32 zero bytes for a layer it has no measurement
        # for (a stopped application): a reference carrying them would match
        # the absent layer, so neither layer may name them.
        for fs_name in ("fw", "app"):
            with self.assertRaises(ValueError):
                ref_coswid.reference(TAG_ID, VERSION, [("fw", DIGEST), (fs_name, bytes(32))]
                                     if fs_name == "app" else [(fs_name, bytes(32))])
        self.assertEqual(2, ref_coswid.main(["--tag-name", "n", "--version", VERSION,
                                             "--layer", "fw=" + DIGEST.hex(),
                                             "--layer", "app=" + "0" * 64, "--out", os.devnull]))

    def test_inputs_are_named_by_place_and_read_for_bytes(self):
        with tempfile.TemporaryDirectory() as d:
            for name in ("a.c", "a.h", "b.h", "app.c"):
                with open(os.path.join(d, name), "w") as f:
                    f.write(name)
            deps = os.path.join(d, "inputs.d")
            with open(deps, "w") as f:
                f.write(f"a.o: {d}/a.c {d}/a.h \\\n {d}/b.h gone.h\napp.o: {d}/app.c {d}/a.h\n")
            got = ref_coswid.read_inputs(deps)
            self.assertEqual([f"{d}/a.c", f"{d}/a.h", f"{d}/b.h", "gone.h", f"{d}/app.c"], got)
            self.assertEqual("app/app.c", ref_coswid.input_key(f"{d}/app.c", [("app", d)]))
            self.assertEqual(os.path.abspath("/elsewhere/x.h"), ref_coswid.input_key("/elsewhere/x.h"))
            base = ref_coswid.build_tag_name("n", "i", got, [("app", d)])
            # The order and the header being written do not move it; a byte does.
            self.assertEqual(base, ref_coswid.build_tag_name("n", "i", list(reversed(got)), [("app", d)]))
            self.assertEqual(base, ref_coswid.build_tag_name("n", "i", got + [f"{d}/id.h"], [("app", d)],
                                                             skip=[f"{d}/id.h"]))
            self.assertEqual(base, ref_coswid.build_tag_name("n", "i", got + ["id.h"], [("app", d)],
                                                             skip=[f"{d}/id.h"]))
            with open(os.path.join(d, "b.h"), "a") as f:
                f.write(" ")
            self.assertNotEqual(base, ref_coswid.build_tag_name("n", "i", got, [("app", d)]))

    def test_link_trace_digests_what_the_link_opens_by_bytes(self):
        # Review #1645 round 3 item 2: every file the link opened (the
        # toolchain's crt object, libraries and default script, -l and
        # TFM_NS_LIBS archives, INCLUDE'd scripts) is digested by its bytes;
        # a toolchain file by its name alone, not its install path; the
        # probe's own temporaries and the objects digested in link order are
        # left out; an internal default script's text and ld's version count.
        with tempfile.TemporaryDirectory() as d:
            def tree(root):
                os.makedirs(os.path.join(d, root, "tmp"))
                paths = {}
                for n in ("libc.a", "crt.o", "inc.ld", "own.o", "ltrans0.o"):
                    p = os.path.join(d, root, "tmp" if n == "ltrans0.o" else "", n)
                    with open(p, "wb") as f:
                        f.write(n.encode())
                    paths[n] = p
                trace = os.path.join(d, root, "trace")
                with open(trace, "w") as f:
                    f.write("GNU ld (GNU Binutils) 2.43\n"
                            "using internal linker script:\n" + "=" * 50 + "\n"
                            "SECTIONS { .text : { *(.text) } }\n" + "=" * 50 + "\n"
                            f"opened script file {paths['inc.ld']}\n"
                            f"attempt to open {paths['crt.o']} succeeded\n"
                            f"attempt to open {os.path.join(d, root, 'nope.a')} failed\n"
                            f"attempt to open {paths['own.o']} succeeded\n"
                            f"attempt to open {paths['libc.a']} succeeded\n"
                            f"attempt to open {paths['libc.a']} succeeded\n"
                            f"attempt to open {paths['ltrans0.o']} succeeded\n")
                return trace, paths

            def name(trace, paths):
                text, linked = ref_coswid.read_link_trace(
                    trace, skip_dirs=[os.path.dirname(paths["ltrans0.o"])], skip=[paths["own.o"]])
                return text, linked, ref_coswid.build_tag_name("n", "i" + text, linked=linked)

            ta, pa = tree("a")
            text, linked, a = name(ta, pa)
            self.assertIn("GNU ld", text)
            self.assertIn("SECTIONS { .text", text)
            self.assertEqual(["toolchain/inc.ld", "toolchain/crt.o", "toolchain/libc.a"],
                             [k for k, _ in linked])
            tb, pb = tree("b")
            self.assertEqual(a, name(tb, pb)[2], "the toolchain's install path moved the name")
            with open(pb["libc.a"], "ab") as f:
                f.write(b"x")
            self.assertNotEqual(a, name(tb, pb)[2], "a library's bytes did not reach the name")
            with open(pb["libc.a"], "wb") as f:
                f.write(b"libc.a")
            with open(pb["inc.ld"], "ab") as f:
                f.write(b"x")
            self.assertNotEqual(a, name(tb, pb)[2], "a linker script's bytes did not reach the name")
            empty = os.path.join(d, "empty")
            open(empty, "w").close()
            with self.assertRaises(ValueError):
                ref_coswid.read_link_trace(empty)

    def test_a_toolchain_file_is_named_under_its_root_not_its_install_path(self):
        # Review #1661 round 9: a toolchain file (a specs file) enters the
        # tag-id by its path under the toolchain's root, a named root
        # (--input-root toolchain=ROOT, review #1659), and its bytes: one
        # toolchain at two paths gives one tag-id, a changed byte another.
        # Review #1659: a file outside every root is named by its position
        # among such files and its name, so two of one name that swap their
        # contents, or their order, move the tag-id.
        self.assertEqual("/opt/x", ref_coswid.toolchain_root("/opt/x/lib/gcc/avr/14.2.0/"))
        self.assertEqual("/opt/y", ref_coswid.toolchain_root("/opt/y"))
        with tempfile.TemporaryDirectory() as d:
            names = []
            for top in ("one", "two"):
                inst = os.path.join(d, top, "lib", "gcc", "avr", "14")
                os.makedirs(os.path.join(inst, "device-specs"))
                spec = os.path.join(inst, "device-specs", "specs-m")
                with open(spec, "w") as f:
                    f.write("*cpp:\n+ -DX\n")
                roots = (("toolchain", ref_coswid.toolchain_root(inst)),)
                self.assertEqual("toolchain/lib/gcc/avr/14/device-specs/specs-m",
                                 ref_coswid.file_key(spec, roots))
                names.append(ref_coswid.build_tag_name("n", "i", [spec], roots))
            self.assertEqual(names[0], names[1])
            with open(spec, "a") as f:
                f.write("\n")
            self.assertNotEqual(names[0], ref_coswid.build_tag_name("n", "i", [spec], roots))
            other = []
            for top in ("p", "q"):
                os.makedirs(os.path.join(d, top))
                path = os.path.join(d, top, "common.specs")
                with open(path, "w") as f:
                    f.write(top)
                other.append(path)
            self.assertEqual("external/1/common.specs", ref_coswid.file_key(other[0], (), 1))
            both = ref_coswid.build_tag_name("n", "i", other)
            self.assertNotEqual(both, ref_coswid.build_tag_name("n", "i", other[:1]))
            self.assertNotEqual(both, ref_coswid.build_tag_name("n", "i", other[1:]))
            self.assertNotEqual(both, ref_coswid.build_tag_name("n", "i", list(reversed(other))),
                                "the order the driver reads two specs files in kept the tag-id")
            for path, body in zip(other, ("q", "p")):
                with open(path, "w") as f:
                    f.write(body)
            self.assertNotEqual(both, ref_coswid.build_tag_name("n", "i", other),
                                "two same-named specs files that swapped contents kept the tag-id")
            # The same files at other paths, read in the same order, keep it.
            moved = []
            for path, body in zip(other, ("p", "q")):
                with open(path, "w") as f:
                    f.write(body)
                dst = os.path.join(d, "moved", os.path.basename(os.path.dirname(path)))
                os.makedirs(dst)
                moved.append(shutil.copy(path, dst))
            self.assertEqual(both, ref_coswid.build_tag_name("n", "i", moved))

    def test_the_innermost_root_names_a_file(self):
        # Review #1659: a toolchain root that holds the checkout does not
        # rename the checkout's files; a root inside the checkout does.
        cwd = os.getcwd()
        inner = os.path.join(cwd, "build", "x")
        up = (("toolchain", os.path.dirname(cwd)),)
        self.assertEqual("obj/a.o", ref_coswid.input_key(os.path.join(inner, "a.o"),
                                                         up + (("obj", inner),)))
        self.assertEqual("src/main.c", ref_coswid.input_key(os.path.join(cwd, "src", "main.c"), up))
        # The file system's root names nothing.
        self.assertEqual("external/0/x.specs",
                         ref_coswid.file_key("/nonexistent-dir/x.specs", (("toolchain", "/"),)))

    def test_a_file_is_read_by_the_path_the_compiler_was_given(self):
        # Review #1659 round 12: "a/link/../x" names, through the link, the
        # file the compiler opened; folded lexically it names a/x, another
        # file. The tag-id moves with the file the path opens and not with
        # the one its folded spelling names.
        with tempfile.TemporaryDirectory() as d:
            for rel, body in (("a/x.specs", "lexical"), ("b/x.specs", "real")):
                os.makedirs(os.path.join(d, os.path.dirname(rel)), exist_ok=True)
                with open(os.path.join(d, rel), "w") as f:
                    f.write(body)
            os.makedirs(os.path.join(d, "b", "sub"))
            os.symlink(os.path.join(d, "b", "sub"), os.path.join(d, "a", "link"))
            given = os.path.join(d, "a", "link", "..", "x.specs")
            with open(given) as f:
                self.assertEqual("real", f.read())
            before = ref_coswid.build_tag_name("n", "i", [given])
            with open(os.path.join(d, "a", "x.specs"), "w") as f:
                f.write("lexical, edited")
            self.assertEqual(before, ref_coswid.build_tag_name("n", "i", [given]),
                             "a file the compiler never read moved the tag-id")
            with open(os.path.join(d, "b", "x.specs"), "w") as f:
                f.write("real, edited")
            self.assertNotEqual(before, ref_coswid.build_tag_name("n", "i", [given]),
                                "the file the compiler read kept the tag-id")

    def test_id_header_round_trips_and_names_the_build(self):
        a = ref_coswid.build_tag_name("tfw:b:t:none:1", "commit=1 cflags=-DX")
        self.assertNotEqual(a, ref_coswid.build_tag_name("tfw:b:t:none:1", "commit=1 cflags=-DY"))
        self.assertEqual(a, ref_coswid.build_tag_name("tfw:b:t:none:1", "commit=1 cflags=-DX"))
        with tempfile.TemporaryDirectory() as d:
            src = os.path.join(d, "app.c")
            with open(src, "w") as f:
                f.write("int x;")
            b = ref_coswid.build_tag_name("n", "i", [src])
            with open(src, "w") as f:
                f.write("int y;")
            self.assertNotEqual(b, ref_coswid.build_tag_name("n", "i", [src]))
            hdr = os.path.join(d, "alias_v3_id.h")
            os.environ["TFW_TEST_IDENTITY"] = "commit=1"
            self.addCleanup(os.environ.pop, "TFW_TEST_IDENTITY", None)
            self.assertEqual(0, ref_coswid.main(["--id-header", hdr, "--tag-name", "n",
                                                 "--version", VERSION,
                                                 "--identity-env", "TFW_TEST_IDENTITY"]))
            tag_id, version = ref_coswid.read_id_header(hdr)
            self.assertEqual(ref_coswid.tag_id_for(ref_coswid.build_tag_name("n", "commit=1")),
                             tag_id)
            self.assertEqual(VERSION, version)
            mtime = os.stat(hdr).st_mtime_ns
            self.assertEqual(0, ref_coswid.main(["--id-header", hdr, "--tag-name", "n",
                                                 "--version", VERSION,
                                                 "--identity-env", "TFW_TEST_IDENTITY"]))
            self.assertEqual(mtime, os.stat(hdr).st_mtime_ns, "an unchanged header was rewritten")
            out = os.path.join(d, "ref.coswid")
            self.assertEqual(0, ref_coswid.main(["--from-header", hdr, "--layer",
                                                 "fw=" + DIGEST.hex(), "--out", out]))
            with open(out, "rb") as f:
                self.assertEqual(ref_coswid.reference(tag_id, VERSION, [("fw", DIGEST)]), f.read())
            os.environ["TFW_TEST_IDENTITY"] = ""
            self.assertEqual(2, ref_coswid.main(["--id-header", hdr, "--tag-name", "n",
                                                 "--version", VERSION,
                                                 "--identity-env", "TFW_TEST_IDENTITY"]))
        for bad in ('1"2', "a\\b", "", "x" * 256, "1 2"):
            with self.assertRaises(ValueError):
                ref_coswid.id_header("n", bad, False)

    def test_version_text_comes_from_the_environment_and_is_checked_first(self):
        # Review #1644 item 6: the build passes the version and the tag name
        # through the environment, and any text a shell or the header's C
        # comment would misread is refused before a header is written.
        self.addCleanup(os.environ.pop, "TFW_TEST_VERSION", None)
        self.addCleanup(os.environ.pop, "TFW_TEST_TAG_NAME", None)
        with tempfile.TemporaryDirectory() as d:
            hdr = os.path.join(d, "alias_v3_id.h")
            env_args = ["--id-header", hdr, "--tag-name-env", "TFW_TEST_TAG_NAME",
                        "--version-env", "TFW_TEST_VERSION"]
            os.environ["TFW_TEST_TAG_NAME"] = "tfw:b:t:none:" + VERSION
            os.environ["TFW_TEST_VERSION"] = VERSION
            self.assertEqual(0, ref_coswid.main(env_args))
            self.assertEqual(VERSION, ref_coswid.read_id_header(hdr)[1])
            os.remove(hdr)
            for bad in ('1"2', "1'2", "1*/2", "1$(id)2", "1\n2", "1`id`2", "1;2", "1/*2"):
                with self.subTest(version=bad):
                    os.environ["TFW_TEST_VERSION"] = bad
                    self.assertEqual(2, ref_coswid.main(env_args))
                    self.assertFalse(os.path.exists(hdr))
                    with self.assertRaises(ValueError):
                        ref_coswid.check_version(bad)
            os.environ["TFW_TEST_VERSION"] = VERSION
            for bad in ("tfw:*/:x", "tfw:a\nb", "tfw:$(id)", ""):
                with self.subTest(tag_name=bad):
                    os.environ["TFW_TEST_TAG_NAME"] = bad
                    self.assertEqual(2, ref_coswid.main(env_args))
                    self.assertFalse(os.path.exists(hdr))
            del os.environ["TFW_TEST_VERSION"]
            os.environ["TFW_TEST_TAG_NAME"] = "n"
            self.assertEqual(2, ref_coswid.main(env_args), "an unset variable was taken as empty")
            self.assertEqual(2, ref_coswid.main(env_args + ["--version", VERSION]),
                             "--version and --version-env together were accepted")

    def test_der_forms_follow_the_lengths(self):
        # The shipped five-character version: every head 81 under "fw"; [3]
        # and the SEQUENCE OF 82 under "fw" and "app" (the pinned vectors).
        forms, lens = ref_coswid.der_forms(5, False)
        self.assertEqual({k: 1 for k in ref_coswid.DER_HEADS}, forms)
        self.assertEqual((170, 225, 228), (lens["CLAIMS"], lens["EXTS_SEQ"], lens["EXTS_TAG"]))
        forms, _ = ref_coswid.der_forms(5, True)
        self.assertEqual((1, 1, 1, 1, 2, 2), tuple(forms[k] for k in ref_coswid.DER_HEADS))
        # Each head is 82 exactly when its length passes 255, and each length
        # counts the heads inside it, for every version the build accepts.
        refused = []
        for app in (False, True):
            for v in range(1, 256):
                try:
                    forms, lens = ref_coswid.der_forms(v, app)
                except ValueError:
                    refused.append((app, v))
                    continue
                for k in ref_coswid.DER_HEADS:
                    self.assertEqual(2 if lens[k] > 255 else 1, forms[k], (app, v, k))
                self.assertEqual(lens["CLAIMS"] + 2 + forms["CLAIMS"], lens["UCCS"])
                self.assertEqual(lens["UCCS"] + 2 + forms["UCCS"], lens["EVID_OCT"])
                self.assertEqual(lens["EXTS_SEQ"] + 2 + forms["EXTS_SEQ"], lens["EXTS_TAG"])
        # Only where the software root's one extra byte would change the
        # form of [3] or the SEQUENCE OF.
        self.assertEqual([(False, 31), (False, 34)], refused)
        # The longest version makes the longest set, which two template steps
        # still copy.
        self.assertEqual(467, ref_coswid.der_forms(255, True)[1]["CLAIMS"])
        header = ref_coswid.layout_header("v" * 60, False)
        self.assertIn("#define TFW_ALIAS_V3_FW_F_EXTS_TAG 2", header)
        self.assertIn("#define TFW_ALIAS_V3_SW_VERSION_LEN 60u", header)
        self.assertNotIn("_APP_F_", header)
        both = ref_coswid.layout_header("v" * 60, False, both_sets=True)
        self.assertIn("#define TFW_ALIAS_V3_APP_F_EXTS_TAG 2", both)
        # The security-event record's digest: 43 bytes more, and the longest
        # set still fits the template's two copy steps (510).
        forms, lens = ref_coswid.der_forms(5, False, has_hsm=True)
        self.assertEqual((213, (1, 1, 1, 1, 2, 2)),
                         (lens["CLAIMS"], tuple(forms[k] for k in ref_coswid.DER_HEADS)))
        forms, lens = ref_coswid.der_forms(5, True, has_hsm=True)
        self.assertEqual((258, {2}), (lens["CLAIMS"], set(forms.values())))
        self.assertEqual(510, ref_coswid.der_forms(255, True, has_hsm=True)[1]["CLAIMS"])
        # The secure image's file-entry under TF-M: 43 bytes beside "fw" alone
        # (the array's head comes with it), 42 as the third entry.
        forms, lens = ref_coswid.der_forms(5, False, has_s=True)
        self.assertEqual((213, (1, 1, 1, 1, 2, 2)),
                         (lens["CLAIMS"], tuple(forms[k] for k in ref_coswid.DER_HEADS)))
        self.assertEqual(257, ref_coswid.der_forms(5, True, has_s=True)[1]["CLAIMS"])
        secure = ref_coswid.layout_header(VERSION, False, has_s=True)
        self.assertIn("#define TFW_ALIAS_V3_FW_S_F_EXTS_TAG 2", secure)
        self.assertIn(" * layers fw, s */", secure)
        self.assertIn("#define TFW_ALIAS_V3_APP_HSM_F_CLAIMS 2",
                      ref_coswid.layout_header(VERSION, True, has_hsm=True))

    def test_the_layout_header_never_carries_the_tag_id(self):
        # Review #1645 decision (a): alias.c, csr.c and dispatch.c take the
        # layout numbers from a header without the tag-id, so a new tag-id
        # recompiles alias_tmpl_v3.c alone. The layout header is written from
        # the version and the layer set; the id header carries no layout.
        idh = ref_coswid.id_header("tfw:t", VERSION, True)
        self.assertNotIn("_F_", idh)
        self.assertNotIn("SW_VERSION_LEN", idh)
        with tempfile.TemporaryDirectory() as d:
            lay = os.path.join(d, "alias_v3_layout.h")
            self.assertEqual(0, ref_coswid.main(["--layout-header", lay, "--version", VERSION,
                                                 "--app"]))
            with open(lay, encoding="ascii") as f:
                text = f.read()
            self.assertEqual(ref_coswid.layout_header(VERSION, True), text)
            self.assertNotIn("TAG_ID", text)
            self.assertIn(f"#define TFW_ALIAS_V3_SW_VERSION_LEN {len(VERSION)}u", text)
            self.assertIn("#define TFW_ALIAS_V3_APP_F_EXTS_TAG", text)
            os.remove(lay)
            # A version whose forms the template cannot carry writes nothing.
            self.assertEqual(2, ref_coswid.main(["--layout-header", lay, "--version", "v" * 31]))
            self.assertFalse(os.path.exists(lay))
            self.assertEqual(2, ref_coswid.main(["--layout-header", lay]))

    def test_a_claims_set_past_byte_255_decodes_exactly(self):
        # A version that takes the claims set past 255 bytes: its OCTET
        # STRING head and every head around it take the 82 form, and each
        # element, decoded as DER, ends where its parent does.
        for app in (False, True):
            v = 120
            forms, lens = ref_coswid.der_forms(v, app)
            self.assertGreater(lens["CLAIMS"], 255)
            self.assertEqual(2, forms["CLAIMS"])
            claims = bytes(i & 0xFF for i in range(lens["CLAIMS"]))
            ext = der_evidence(claims, forms)
            self.assertEqual(lens["EVID_EXT"], len(ext) - 2 - forms["EVID_EXT"])
            at, n = der_tlv(ext, 0, 0x30)
            self.assertEqual(len(ext), at + n)
            self.assertEqual(lens["EVID_EXT"], n)
            at = at + 8 + 3
            at, n = der_tlv(ext, at, 0x04)
            self.assertEqual((lens["EVID_OCT"], len(ext)), (n, at + n))
            at, n = der_tlv(ext, at, 0x30)
            self.assertEqual((lens["UCCS"], len(ext)), (n, at + n))
            at, n = der_tlv(ext, at, 0x04)
            self.assertEqual((lens["CLAIMS"], len(ext)), (n, at + n))
            self.assertEqual(claims, ext[at:])
            # The reference CoSWID carries the long version as one text string.
            ref = ref_coswid.reference(TAG_ID, "v" * v, [("fw", DIGEST)])
            self.assertIn(bytes([0x78, v]) + b"v" * v, ref)

    def test_main_writes_the_file(self):
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, "image.coswid")
            self.assertEqual(0, ref_coswid.main(["--tag-name", "n", "--version", VERSION,
                                                 "--layer", "fw=" + DIGEST.hex(), "--out", out]))
            with open(out, "rb") as f:
                self.assertEqual(ref_coswid.reference(ref_coswid.tag_id_for("n"), VERSION,
                                                      [("fw", DIGEST)]), f.read())

    def test_a_replaced_or_new_file_keeps_readable_mode(self):
        # Review #1655: the atomic writer's temporary is mode 0600; a
        # replaced 0644 reference stays 0644 and a new one is 0o666 less the
        # umask, not 0600.
        umask = os.umask(0o022)
        try:
            with tempfile.TemporaryDirectory() as d:
                old = os.path.join(d, "old.coswid")
                with open(old, "wb") as f:
                    f.write(b"old")
                os.chmod(old, 0o644)
                ref_coswid.write_if_changed(old, b"new")
                self.assertEqual(0o644, os.stat(old).st_mode & 0o7777)
                os.chmod(old, 0o640)
                ref_coswid.write_if_changed(old, b"newer")
                self.assertEqual(0o640, os.stat(old).st_mode & 0o7777)
                new = os.path.join(d, "new.coswid")
                ref_coswid.write_if_changed(new, b"new")
                self.assertEqual(0o644, os.stat(new).st_mode & 0o7777)
                os.umask(0o027)
                other = os.path.join(d, "other.coswid")
                ref_coswid.write_if_changed(other, b"new")
                self.assertEqual(0o640, os.stat(other).st_mode & 0o7777)
        finally:
            os.umask(umask)

    def test_a_thin_archive_among_the_link_inputs_is_refused(self):
        # Review #1645 round 4 item 3: a thin archive's bytes are not its
        # members', so identity generation refuses it and names it; a normal
        # archive is digested by its bytes as before.
        with tempfile.TemporaryDirectory() as d:
            thin, normal = os.path.join(d, "libthin.a"), os.path.join(d, "libnormal.a")
            with open(thin, "wb") as f:
                f.write(b"!<thin>\n" + b"/               0           0     0     644     4         `\n")
            with open(normal, "wb") as f:
                f.write(b"!<arch>\n")
            for kw in ({"linked": [("lib/libthin.a", thin)]}, {"ordered": [thin]}):
                with self.assertRaisesRegex(ValueError, re.escape(thin) + ".*thin archive"):
                    ref_coswid.build_tag_name("n", "i", **kw)
            self.assertRegex(ref_coswid.build_tag_name("n", "i", linked=[("lib/libnormal.a", normal)]),
                             r"^n:[0-9a-f]{64}$")

    def test_main_refuses_a_destination_that_is_not_a_regular_file(self):
        # Review #1645 round 4 item 6: the atomic writer refuses a path that
        # exists and is not a regular file (a device, a FIFO), leaves it as it
        # is and creates no temporary file; a regular file is still replaced
        # whole.
        args = ["--tag-name", "n", "--version", VERSION, "--layer", "fw=" + DIGEST.hex()]
        with tempfile.TemporaryDirectory() as d:
            fifo = os.path.join(d, "out.fifo")
            os.mkfifo(fifo)
            for out in (os.devnull, fifo):
                before = os.stat(out)
                with contextlib.redirect_stderr(io.StringIO()) as err:
                    self.assertEqual(2, ref_coswid.main(args + ["--out", out]))
                self.assertIn("not a regular file", err.getvalue())
                after = os.stat(out)
                self.assertEqual((before.st_mode, before.st_ino, before.st_rdev),
                                 (after.st_mode, after.st_ino, after.st_rdev), out)
            self.assertEqual(["out.fifo"], os.listdir(d), "a refused write left a file")
            reg = os.path.join(d, "image.coswid")
            with open(reg, "wb") as f:
                f.write(b"old")
            self.assertEqual(0, ref_coswid.main(args + ["--out", reg]))
            with open(reg, "rb") as f:
                self.assertEqual(ref_coswid.reference(ref_coswid.tag_id_for("n"), VERSION,
                                                      [("fw", DIGEST)]), f.read())
            self.assertEqual(["image.coswid", "out.fifo"], sorted(os.listdir(d)))

    def test_main_refuses_a_symbolic_link_destination(self):
        # Review #1645 round 5: the destination's own entry is checked, so a
        # link to a regular file holding the very bytes is refused and left
        # as it is (its referent unread and unchanged), and a dangling link
        # is refused, never replaced as if the destination were absent.
        args = ["--tag-name", "n", "--version", VERSION, "--layer", "fw=" + DIGEST.hex()]
        want = ref_coswid.reference(ref_coswid.tag_id_for("n"), VERSION, [("fw", DIGEST)])
        with tempfile.TemporaryDirectory() as d:
            target = os.path.join(d, "elsewhere.coswid")
            with open(target, "wb") as f:
                f.write(want)
            for name, to in (("same.coswid", target), ("dangling.coswid", os.path.join(d, "none"))):
                out = os.path.join(d, name)
                os.symlink(to, out)
                with contextlib.redirect_stderr(io.StringIO()) as err:
                    self.assertEqual(2, ref_coswid.main(args + ["--out", out]), name)
                self.assertIn("symbolic link", err.getvalue())
                self.assertTrue(os.path.islink(out), name)
                self.assertEqual(to, os.readlink(out), name)
            self.assertEqual(["dangling.coswid", "elsewhere.coswid", "same.coswid"],
                             sorted(os.listdir(d)), "a refused write left a file")
            with open(target, "rb") as f:
                self.assertEqual(want, f.read())

    def test_the_esp_idf_options_are_taken_only_where_they_mean_something(self):
        # An option the command would ignore is an answer drawn over less than
        # its caller named, so each is refused outside its own form.
        with tempfile.TemporaryDirectory() as d:
            hdr, out = os.path.join(d, "id.h"), os.path.join(d, "ref.coswid")
            made = ["--id-header", hdr, "--tag-name", "n", "--version", VERSION]
            fw = "fw=" + DIGEST.hex()
            for args in (made + ["--esp-idf-build", d],
                         made + ["--sdkconfig", hdr],
                         made + ["--input-tree", d],
                         made + ["--sealed-image", hdr],
                         ["--tag-name", "n", "--version", VERSION, "--sealed-image", hdr,
                          "--out", out],
                         ["--tag-name", "n", "--version", VERSION, "--layer", fw,
                          "--esp-idf-build", d, "--out", out]):
                with self.subTest(args=[a for a in args if a.startswith("--")]), \
                        contextlib.redirect_stderr(io.StringIO()) as err:
                    self.assertEqual(2, ref_coswid.main(args))
                    self.assertRegex(err.getvalue(), "^ref_coswid: ")
            self.assertEqual([], os.listdir(d))

    def test_a_text_keeps_no_root(self):
        # The innermost root names a path, and a path that only begins with a
        # root's letters is not under it.
        roots = [("top", "/r"), ("in", "/r/in")]
        got = ref_coswid.pathless("-I/r/in/a -I/r/b -I/r2/c", roots)
        self.assertIn("in/a", got)
        self.assertIn("top/b", got)
        self.assertIn("/r2/c", got)
        self.assertNotIn("/r/", got)


class UnderTfm(unittest.TestCase):
    """An image under TF-M is two signed images, each with a reference of its own."""

    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.dir = os.path.realpath(d.name)
        self.repo = os.path.join(self.dir, "repo")
        self.secure_id = os.path.join(self.dir, "s_id.h")
        put = self.put
        # The checkout: the partition, a header it reaches, and the
        # non-secure image's own files.
        put("repo/src/tz/core.c", '#include "core.h"\n#include TMPL\n')
        put("repo/src/tz/core.h", "#define A 1\n")
        put("repo/src/tz/tmpl.h", '#include <deep.h>\n')
        put("repo/include/deep.h", "#define B 1\n")
        put("repo/src/tz/tfm/CMakeLists.txt", "add_library(p)\n")
        put("repo/src/main.c", '#include "app.h"\n')
        put("repo/src/app.h", "#define C 1\n")
        put("work/tf-m/spm/spm.c", "int s;\n")
        put("work/tf-m/spm/spm.h", "#define D 1\n")
        put("work/build/lib/ext/mcuboot-src/boot.h", "#define E 1\n")
        put("work/build/CMakeCache.txt", "MCUBOOT_IMAGE_VERSION_S:STRING=2.3.1\n"
            "MCUBOOT_IMAGE_VERSION_NS:STRING=0.6.0\nOTHER:STRING=x\n")
        put("work/build/build.ninja",
            "build bin/tfm_s.axf: C_EXECUTABLE_LINKER__tfm_s_MinSizeRel a.o\n"
            "  LINK_FLAGS = -Wl,--gc-sections\n  LINK_LIBRARIES = -lgcc\n")
        self.cc = os.path.realpath(shutil.which("gcc"))
        self.commands("-Os")

    def put(self, name, text):
        path = os.path.join(self.dir, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb" if isinstance(text, bytes) else "w") as f:
            f.write(text)
        return path

    def commands(self, flag):
        at = lambda *n: os.path.join(self.dir, *n)
        build = at("work", "build")
        said = [self.cc, flag, "-DTMPL=\\\"tmpl.h\\\"", "-I" + at("repo", "include")]
        self.put("work/build/compile_commands.json", json.dumps([
            {"directory": build, "file": f, "command": " ".join(said + ["-c", f])}
            for f in (at("repo", "src", "tz", "core.c"), at("work", "tf-m", "spm", "spm.c"),
                      at("work", "build", "generated", "made.c"))]))

    def run_tool(self, *args, rc=0):
        """scripts/ref_coswid.py in the stand-in checkout, as scripts/tfm-build.sh runs it."""
        p = subprocess.run([sys.executable, "-B", ref_coswid.__file__, *args], cwd=self.repo,
                           env=dict(os.environ, TFW_ID="platform"), stdin=subprocess.DEVNULL,
                           capture_output=True, text=True)
        self.assertEqual(rc, p.returncode, p.stderr)
        return p.stderr

    def secure_tag(self):
        """The secure image's id header, drawn anew, and the tag-id in it."""
        self.run_tool("--id-header", self.secure_id, "--secure", "--tag-name", "tfw:b:tfm-s:" + VERSION,
                      "--version", VERSION, "--identity-env", "TFW_ID",
                      "--tfm-build", os.path.join(self.dir, "work", "build"),
                      "--input-tree", "src/tz/tfm",
                      "--input-root", "tfm=" + os.path.join(self.dir, "work", "tf-m"),
                      "--input-root", "build=" + os.path.join(self.dir, "work", "build"))
        return ref_coswid.read_id_header(self.secure_id)[0]

    def sign(self, name, body):
        """A signed image on disk, and the hash its boot record would state."""
        image = signed_image(body)
        return self.put(name, image), hashlib.sha256(image[:0x40 + len(body)]).digest()

    def reference(self, header, *args):
        out = os.path.join(self.dir, "ref.coswid")
        self.run_tool("--from-header", header, *args, "--out", out)
        with open(out, "rb") as f:
            return f.read()

    def test_a_signed_image_whose_hash_does_not_match_is_refused(self):
        tag = self.secure_tag()
        image = signed_image(b"secure" + tag)
        out = os.path.join(self.dir, "ref.coswid")
        for name, change in (("body", 0x42), ("header", 0x10), ("hash", image.index(
                hashlib.sha256(image[:0x40 + 6 + 16]).digest()))):
            with self.subTest(name):
                bad = bytearray(image)
                bad[change] ^= 1
                path = self.put("bad.bin", bytes(bad))
                err = self.run_tool("--from-header", self.secure_id, "--signed-image", "s=" + path,
                                    "--out", out, rc=2)
                self.assertIn("bad.bin", err)
                self.assertIn("IMAGE_TLV_SHA256 is not the image's SHA-256", err)
                self.assertFalse(os.path.exists(out))

    def test_each_image_under_tfm_has_its_own_reference(self):
        tag = self.secure_tag()
        s, s_hash = self.sign("s.bin", b"secure" + tag)
        ns, ns_hash = self.sign("ns.bin", b"non-secure")
        ns_id = os.path.join(self.dir, "ns_id.h")
        self.run_tool("--id-header", ns_id, "--tag-name", "tfw:b:t:none:0.6.0", "--version", "0.6.0")
        ns_tag = ref_coswid.read_id_header(ns_id)[0]
        self.assertNotEqual(tag, ns_tag)
        self.assertEqual(ref_coswid.reference(tag, VERSION, [("s", s_hash)]),
                         self.reference(self.secure_id, "--signed-image", "s=" + s))
        self.assertEqual(ref_coswid.reference(ns_tag, "0.6.0", [("fw", ns_hash)]),
                         self.reference(ns_id, "--signed-image", "fw=" + ns))
        # The application's evidence comes after the image that links it.
        self.assertEqual(ref_coswid.reference(ns_tag, "0.6.0", [("fw", ns_hash), ("app", DIGEST)]),
                         self.reference(ns_id, "--signed-image", "fw=" + ns, "--layer", "app=" + DIGEST.hex()))
        # A secure image of another build does not carry this build's tag-id.
        other, _ = self.sign("other.bin", b"secure")
        out = os.path.join(self.dir, "none.coswid")
        for args, why in ((["--signed-image", "s=" + other], "does not carry the tag-id"),
                          (["--signed-image", "fw=" + ns, "--layer", "fw=" + DIGEST.hex()], "given twice"),
                          (["--signed-image", ns], "wants FS=FILE"),
                          (["--signed-image", "fw=" + ns + ".gone"], "No such file")):
            with self.subTest(why):
                self.assertIn(why, self.run_tool("--from-header", self.secure_id, *args, "--out", out, rc=2))
        self.assertIn("--signed-image needs --from-header", self.run_tool(
            "--tag-name", "n", "--version", VERSION, "--signed-image", "fw=" + ns, "--out", out, rc=2))
        self.assertFalse(os.path.exists(out))

    def test_a_new_non_secure_image_leaves_the_secure_reference(self):
        tag = self.secure_tag()
        s, _ = self.sign("s.bin", b"secure" + tag)
        before = self.reference(self.secure_id, "--signed-image", "s=" + s)
        # The non-secure image's sources, headers and version, and what the
        # secure build itself writes, are no input of the secure image.
        self.put("repo/src/main.c", "int main;\n")
        self.put("repo/src/app.h", "#define C 2\n")
        self.put("repo/include/new.h", "#define F 1\n")
        self.put("work/build/generated/made.c", "int g;\n")
        self.put("work/build/CMakeCache.txt", "MCUBOOT_IMAGE_VERSION_S:STRING=2.3.1\n"
                 "MCUBOOT_IMAGE_VERSION_NS:STRING=0.6.1\nOTHER:STRING=y\n")
        self.sign("ns.bin", b"another non-secure")
        self.assertEqual(tag, self.secure_tag())
        self.assertEqual(before, self.reference(self.secure_id, "--signed-image", "s=" + s))
        # Each input of its own moves its tag-id.
        for name, text in (("repo/src/tz/core.c", '#include "core.h"\n#include TMPL\nint x;\n'),
                           ("repo/src/tz/core.h", "#define A 2\n"),
                           ("repo/src/tz/tmpl.h", '#include <deep.h>\n\n'),
                           ("repo/include/deep.h", "#define B 2\n"),
                           ("repo/src/tz/tfm/CMakeLists.txt", "add_library(q)\n"),
                           ("work/tf-m/spm/spm.c", "int t;\n"),
                           ("work/tf-m/spm/spm.h", "#define D 2\n"),
                           ("work/build/lib/ext/mcuboot-src/boot.h", "#define E 2\n"),
                           ("work/build/CMakeCache.txt", "MCUBOOT_IMAGE_VERSION_S:STRING=2.3.2\n"),
                           ("work/build/build.ninja",
                            "build bin/tfm_s.axf: C_EXECUTABLE_LINKER__tfm_s_MinSizeRel a.o\n"
                            "  LINK_LIBRARIES = -lc\n")):
            with self.subTest(name):
                self.put(name, text)
                now = self.secure_tag()
                self.assertNotEqual(tag, now)
                tag = now
        self.commands("-O2")
        self.assertNotEqual(tag, self.secure_tag())

    def test_an_include_the_compile_command_does_not_give_is_refused(self):
        # Left out, a header could change under the same tag-id.
        guarded = "#ifdef OTHER\n#include OTHER\n#endif\n"
        for name, text in (("no guard", "#include OTHER\n"),
                           ("the guard of another macro", "#ifdef ANOTHER\n#include OTHER\n#endif\n"),
                           ("the opposite guard", "#ifndef OTHER\n#include OTHER\n#endif\n"),
                           ("guarded once, then not", guarded + "#include OTHER\n"),
                           ("defined by a file", '#define OTHER "deep.h"\n' + guarded)):
            with self.subTest(name):
                self.put("repo/src/tz/core.h", text)
                err = self.run_tool("--id-header", self.secure_id, "--secure", "--tag-name", "n",
                                    "--version", VERSION, "--identity-env", "TFW_ID",
                                    "--tfm-build", os.path.join(self.dir, "work", "build"),
                                    "--input-root", "tfm=" + os.path.join(self.dir, "work", "tf-m"), rc=2)
                self.assertIn("includes OTHER, which no -D of its compile command gives", err)
                self.assertFalse(os.path.exists(self.secure_id))

    def test_an_include_under_its_own_macros_guard_follows_the_compile_command(self):
        # include/tfw/config.h names the board's header so, and the secure image has no board header.
        self.put("repo/src/tz/core.h", "#ifdef BOARD\n#include BOARD\n#endif\n")
        self.put("repo/include/board.h", "#define G 1\n")
        without = self.secure_tag()
        self.put("repo/include/board.h", "#define G 2\n")
        self.assertEqual(without, self.secure_tag())
        self.commands('-DBOARD=\\"board.h\\"')
        given = self.secure_tag()
        self.put("repo/include/board.h", "#define G 3\n")
        self.assertNotEqual(given, self.secure_tag())

    def test_the_configuration_header_is_read_without_a_board(self):
        config = os.path.join(ROOT, "include", "tfw", "config.h")
        said = ["cc", '-DTFW_ALIAS_TMPL_HEADER="alias_tmpl_v3_s.h"',
                "-I" + os.path.join(ROOT, "include"), "-I" + os.path.join(ROOT, "src", "caps")]
        found = ref_coswid.included_headers([(config, said)], ROOT, lambda p: p.startswith(ROOT + os.sep))
        self.assertNotIn("board_profile.h", [os.path.basename(p) for p in found])

    def test_the_tfm_build_is_taken_only_where_it_means_something(self):
        build = os.path.join(self.dir, "work", "build")
        made = ["--id-header", self.secure_id, "--tag-name", "n", "--version", VERSION]
        for args, why in ((made + ["--tfm-build", build], "--tfm-build needs"),
                          (made + ["--identity-env", "TFW_ID", "--tfm-build", build], "--input-root tfm=DIR"),
                          (made + ["--identity-env", "TFW_ID", "--tfm-build", build, "--esp-idf-build", build,
                                   "--sdkconfig", build], "exclusive")):
            with self.subTest(why):
                self.assertIn(why, self.run_tool(*args, rc=2))
        self.assertFalse(os.path.exists(self.secure_id))


if __name__ == "__main__":
    unittest.main()
