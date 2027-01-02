# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The version-3 claims set's build (#1555, review #1644): ALIAS_UCCS_V3=1 gets
# its own output directory; the tag-id and version header is rewritten only on
# a change and recompiles what includes it; images that differ in their build
# identity get different tag-ids; a failing generator or measurement fails the
# build; make firmware writes the reference with the image, and images that
# cannot carry version 3 (the TZ=1 split, a tier with no certificate builder)
# are refused. Builds the ATmega2560 in a temporary build directory, so it
# needs make and avr-gcc, and links one MPS2 image with the Arm toolchain: without a tool its tests fail in
# CI (CI set) and skip elsewhere (_need).

import fcntl
import glob
import hashlib
import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ref_coswid  # noqa: E402

_REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_MAKE = shutil.which("make")
_AVR = shutil.which("avr-gcc")
_TOOLS = ("make", "avr-gcc")
_ARM_TOOLS = ("arm-none-eabi-gcc", "arm-none-eabi-gcc-nm")
_BOARD = "BOARD=atmega2560"


def _env():
    env = dict(os.environ)
    for name in ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "APP_DIR", "ALIAS_UCCS_V3",
                 "VERSION", "FWHASH", "ETH", "HSM"):
        env.pop(name, None)
    return env


def _need(tools):
    """Stop the caller where one of tools is absent. The toolchain image CI
    runs this in has them all, so there an absent one is a broken image and
    fails: a skip would leave version 3's build untested on a green run. A
    host without them skips."""
    missing = [t for t in tools if shutil.which(t) is None]
    if missing:
        why = "not on PATH: " + ", ".join(missing)
        if os.environ.get("CI"):
            raise AssertionError(why)
        raise unittest.SkipTest(why)


class AliasV3BuildTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        _need(_TOOLS)

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.build = tmp.name

    def _make(self, *args, ok=True, repo=_REPO, build=None, env=None):
        p = subprocess.run(
            [_MAKE, "-s", "--no-print-directory", "-C", repo,
             "BUILD_DIR=" + (build or self.build)] + list(args),
            env=dict(_env(), **(env or {})), capture_output=True, text=True, timeout=900)
        if ok:
            self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        return p

    def _release(self, *args, board=_BOARD):
        """The release files' path, without an extension, that make names
        for this board and args (mk/release.mk's REL_NAME)."""
        p = self._make(board, *args, "--eval", "tfw-rel: ; @echo '$(SUIT_OUT)'", "tfw-rel")
        return p.stdout.strip().splitlines()[-1]

    def _v3_dirs(self):
        return sorted(glob.glob(os.path.join(self.build, "atmega2560", "uccs-v3", "*")))

    def _header(self, d):
        return os.path.join(d, "alias-v3", "alias_v3_id.h")

    def _layout(self, d):
        return os.path.join(d, "alias-v3", "alias_v3_layout.h")

    def _id_header(self, *args, ok=True, repo=_REPO, build=None, env=None):
        # The generated header asked for by its file target (review #1644
        # item 8): make names the image's directory, the test makes the file.
        d = self._make("firmware-dir", *args, repo=repo, build=build).stdout.strip()
        h = self._header(d)
        p = self._make(*args, h, ok=ok, repo=repo, build=build, env=env)
        if ok:
            self.assertEqual(["alias_v3_id.h", "alias_v3_layout.h"],
                             sorted(os.listdir(os.path.dirname(h))),
                             "the header's generator left a file beside it")
        return h, p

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
        with open(os.path.join(_REPO, "VERSION"), encoding="utf-8") as f:
            self.assertEqual(f.read().strip(), version, "the default is not the VERSION file's")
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

    def _embedded_tag_id(self, d):
        # The tag-id the shipped image carries: the template's v3_tag_id, at
        # the address and size the ELF's symbol table gives, read out of the
        # HEX a programmer flashes.
        elf = os.path.join(d, "trusted-firmware.elf")
        syms = subprocess.run([_AVR[:-3] + "nm", "-S", "--defined-only", elf],
                              capture_output=True, text=True, check=True).stdout.split("\n")
        (addr, size), = [(int(f[0], 16), int(f[1], 16)) for f in map(str.split, syms)
                         if len(f) == 4 and f[3].split(".")[0] == "v3_tag_id"]
        self.assertEqual(16, size)
        image = {}
        base = 0
        with open(os.path.join(d, "trusted-firmware.hex"), encoding="ascii") as f:
            for line in f:
                rec = bytes.fromhex(line.strip()[1:])
                n, off, kind, data = rec[0], int.from_bytes(rec[1:3], "big"), rec[3], rec[4:4 + rec[0]]
                if kind == 0:
                    for i in range(n):
                        image[base + off + i] = data[i]
                elif kind == 2:
                    base = int.from_bytes(data, "big") << 4
                elif kind == 4:
                    base = int.from_bytes(data, "big") << 16
        return bytes(image[addr + i] for i in range(size))

    def test_the_shipped_image_embeds_the_header_and_reference_tag_id(self):
        # Review #1645 round 3 item 5: the tag-id in the linked image is the
        # header's and the reference's, and two images built from different
        # inputs embed different ones.
        got = []
        for n, version in enumerate(("0.4.0-alpha", "0.4.1-test")):
            b = os.path.join(self.build, "img%d" % n)
            self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1", "VERSION=" + version, build=b)
            (d,) = glob.glob(os.path.join(b, "atmega2560", "uccs-v3", "*"))
            embedded = self._embedded_tag_id(d)
            tag_id, _ = ref_coswid.read_id_header(self._header(d))
            self.assertEqual(tag_id, embedded, "the image does not embed the header's tag-id")
            with open(os.path.join(d, "trusted-firmware.coswid"), "rb") as f:
                self.assertIn(b"\x50" + embedded, f.read(),
                              "the reference does not carry the image's tag-id")
            got.append(embedded)
        self.assertNotEqual(got[0], got[1], "two images with different inputs embed one tag-id")

    def test_a_failing_measurement_publishes_nothing(self):
        self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1")
        (d,) = self._v3_dirs()
        ref = os.path.join(d, "trusted-firmware.coswid")
        os.remove(ref)
        p = self._make(ref, _BOARD, "ALIAS_UCCS_V3=1",
                       "FWHASH=sh -c 'echo " + "ab" * 32 + " 100; exit 1' fwhash", ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertFalse(os.path.exists(ref), "a failed measurement's digest was published")

    def test_a_response_file_in_the_link_is_refused(self):
        # Review #1645 rounds 5 and 6: the linker expands a response file, but
        # the identity would see only its name; generating the id header
        # refuses any "@" in a flag variable, in every spelling, naming the
        # variable, so no header, image or reference is written.
        for var, value in (("TFM_NS_LIBS", "@link.rsp"), ("TFM_NS_LIBS", "-Wl,@link.rsp"),
                           ("TFM_NS_LIBS", "-Xlinker @link.rsp"),
                           ("TFM_NS_LIBS", '"@link.rsp"'),
                           ("FW_LDFLAGS", "-mmcu=atmega2560 -Wl,@link.rsp")):
            with self.subTest(var=var, value=value):
                p = self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1", var + "=" + value, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn("ALIAS_UCCS_V3=1: " + var + ': an "@"', p.stderr)
                (d,) = self._v3_dirs()
                for name in (self._header(d), os.path.join(d, "trusted-firmware.hex"),
                             os.path.join(d, "trusted-firmware.coswid")):
                    self.assertFalse(os.path.exists(name), name)

    def test_a_response_file_in_an_objects_own_flags_is_refused(self):
        # Review #1645 round 7: uECC.o compiles with FW_UECC_CFLAGS (and
        # ARCH_UECC_CFLAGS in it), not FW_CFLAGS; each object's own flags are
        # refused before it compiles, so neither the object nor its stamp is
        # written.
        d = self._make("firmware-dir", _BOARD, "ALIAS_UCCS_V3=1").stdout.strip()
        obj = os.path.join(d, "src", "third_party", "micro-ecc", "uECC.o")
        p = self._make(obj, _BOARD, "ALIAS_UCCS_V3=1", "ARCH_UECC_CFLAGS=@uecc.rsp", ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertIn("ALIAS_UCCS_V3=1: " + obj + ': an "@"', p.stdout + p.stderr)
        self.assertFalse(os.path.exists(obj))
        self.assertFalse(os.path.exists(obj[:-2] + ".cflags"))
        # Version 1 takes no identity from the flags and is left as it was.
        p = self._make(obj.replace("uccs-v3/", ""), _BOARD, "ARCH_UECC_CFLAGS=@uecc.rsp", ok=False)
        self.assertNotIn('an "@"', p.stdout + p.stderr)

    def test_a_response_file_in_the_apps_flags_is_refused_before_it_compiles(self):
        # Review #1661: the application's flags stamp refuses an "@" in
        # APP_FW_CFLAGS, so an application object asked for by name, or a
        # whole build, never compiles with a response file.
        app = ("APP_DIR=" + os.path.join(_REPO, "test", "app", "example"), "APP_CFLAGS=@app.rsp")
        d = self._make("firmware-dir", _BOARD, "ALIAS_UCCS_V3=1", *app).stdout.strip()
        obj = os.path.join(d, "app", "example.o")
        for target in (obj, "firmware"):
            with self.subTest(target=target):
                p = self._make(target, _BOARD, "ALIAS_UCCS_V3=1", *app, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn('ALIAS_UCCS_V3=1: APP_FW_CFLAGS: an "@"', p.stdout + p.stderr)
                self.assertFalse(os.path.exists(obj))
                self.assertFalse(os.path.exists(os.path.join(d, "app", "cflags.txt")))

    def test_coswid_ref_leaves_a_destination_that_is_not_a_regular_file(self):
        # Review #1645 round 5: the writer refuses a FIFO or a symbolic link
        # at the reference's path, and make coswid-ref then fails without
        # removing it: its stale-reference cleanup reaches regular files only.
        self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1")
        (d,) = self._v3_dirs()
        ref = os.path.join(d, "trusted-firmware.coswid")
        for kind in ("fifo", "symlink"):
            with self.subTest(kind=kind):
                os.remove(ref)
                if kind == "fifo":
                    os.mkfifo(ref)
                else:
                    os.symlink(os.path.join(self.build, "elsewhere"), ref)
                p = self._make("coswid-ref", _BOARD, "ALIAS_UCCS_V3=1", ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertTrue(os.path.lexists(ref), kind + " removed by make coswid-ref")
                mode = os.lstat(ref).st_mode
                self.assertTrue(stat.S_ISFIFO(mode) if kind == "fifo" else stat.S_ISLNK(mode), kind)

    def _checkout(self, name):
        # The tracked tree as it is on disk, in a directory of its own.
        dst = os.path.join(self.build, name)
        files = subprocess.run(["git", "-C", _REPO, "ls-files", "-z"], capture_output=True,
                               check=True).stdout.decode().split("\0")
        for rel in files:
            src = os.path.join(_REPO, rel)
            if rel and os.path.isfile(src):
                os.makedirs(os.path.dirname(os.path.join(dst, rel)), exist_ok=True)
                shutil.copy2(src, os.path.join(dst, rel))
        return dst

    def _tag_id(self, *args, repo=_REPO, build=None, env=None):
        build = build or self.build
        h, _ = self._id_header(_BOARD, "ALIAS_UCCS_V3=1", *args, repo=repo, build=build, env=env)
        return ref_coswid.read_id_header(h)[0]

    def test_identity_is_what_is_built_not_where(self):
        # Review #1645 item 1: the tag-id is a digest of what is built. Two
        # checkouts of one tree in two directories, each with its own build
        # directory, build the same objects (they hold no path) and agree; a
        # source revision that changes no byte built does not move it; the
        # link flags and a byte of a header alias_tmpl_v3.c reads each do.
        rev = "SOURCE_COMMIT=" + "1" * 40
        a, b = self._checkout("one"), self._checkout("two")
        ba, bb = os.path.join(self.build, "ba"), os.path.join(self.build, "bb")
        ida = self._tag_id(rev, repo=a, build=ba)
        self.assertEqual(ida, self._tag_id(rev, repo=b, build=bb),
                         "two checkouts of one tree got different tag-ids")
        objs = [os.path.relpath(o, ba) for o in
                glob.glob(os.path.join(ba, "**", "*.o"), recursive=True)]
        self.assertGreater(len(objs), 10)
        for rel in objs:
            with open(os.path.join(ba, rel), "rb") as fa, open(os.path.join(bb, rel), "rb") as fb:
                self.assertEqual(fa.read(), fb.read(), rel + " differs between two checkouts")
            with open(os.path.join(ba, rel), "rb") as fa:
                self.assertNotIn(a.encode(), fa.read(), rel + " holds the checkout's path")
        self.assertEqual(ida, self._tag_id("SOURCE_COMMIT=" + "2" * 40, repo=b,
                                           build=os.path.join(self.build, "bc")),
                         "a revision that changes no byte built moved the tag-id")
        self.assertNotEqual(ida, self._tag_id(rev, "ARCH_LDFLAGS=-mmcu=atmega2560 -Os", repo=b,
                                              build=os.path.join(self.build, "bd")))
        with open(os.path.join(b, "src", "caps", "alias_tmpl_v3_der.h"), "a") as f:
            f.write("/* a byte */\n")
        self.assertNotEqual(ida, self._tag_id(rev, repo=b, build=os.path.join(self.build, "be")),
                            "a transitively included header did not reach the tag-id")

    def test_a_linked_library_moves_the_tag_id_by_its_bytes(self):
        # Review #1645 round 3 item 2: the libraries the link opens (the
        # toolchain's, -l's, TFM_NS_LIBS' archives) are digested by their
        # bytes: one archive path, two contents, two tag-ids.
        lib = os.path.join(self.build, "lib", "libextra.a")
        os.makedirs(os.path.dirname(lib))
        ids = []
        for n, body in enumerate(("int tfw_extra(void) { return 1; }",
                                  "int tfw_extra(void) { return 2; }")):
            src = os.path.join(self.build, "extra.c")
            with open(src, "w") as f:
                f.write(body + "\n")
            obj = src[:-2] + ".o"
            subprocess.run([_AVR, "-mmcu=atmega2560", "-Os", "-c", "-o", obj, src], check=True)
            if os.path.exists(lib):
                os.remove(lib)
            subprocess.run([_AVR[:-3] + "ar", "rcD", lib, obj], check=True)
            ids.append(self._tag_id("TFM_NS_LIBS=" + lib,
                                    build=os.path.join(self.build, "lib%d" % n)))
        self.assertNotEqual(ids[0], ids[1], "a linked archive's bytes did not reach the tag-id")

    def test_a_specs_file_moves_the_tag_id_by_its_bytes(self):
        # Review #1645 round 7: the driver reads a specs file before it runs
        # the linker, so the probe's trace never names it; the identity
        # digests it by its bytes, so a link-only spec edited in place (an
        # AVR relaxation) moves the tag-id. A bare -specs is refused.
        spec = os.path.join(self.build, "link.specs")
        ids = []
        for body in ("*link:\n+ --relax\n\n", "*link:\n+ --no-relax\n\n"):
            with open(spec, "w") as f:
                f.write(body)
            h, _ = self._id_header(_BOARD, "ALIAS_UCCS_V3=1", "TFM_NS_LIBS=-specs=" + spec)
            ids.append(ref_coswid.read_id_header(h)[0])
        self.assertNotEqual(ids[0], ids[1], "an edited specs file kept the tag-id")
        os.remove(spec)
        _, p = self._id_header(_BOARD, "ALIAS_UCCS_V3=1", "TFM_NS_LIBS=--specs=" + spec, ok=False)
        self.assertNotEqual(0, p.returncode)
        with open(spec, "w") as f:
            f.write(body)
        _, p = self._id_header(_BOARD, "ALIAS_UCCS_V3=1", "TFM_NS_LIBS=-specs " + spec, ok=False)
        self.assertIn("ALIAS_UCCS_V3=1: -specs with its file as the next word", p.stderr)

    def _toolchain(self, name, edit_specs=False):
        # The installed avr-gcc at another path: its driver copied (GCC finds
        # its programs and libraries relative to the driver), the rest
        # reached through symbolic links; edit_specs gives it its own copy of
        # the device-specs with one byte added.
        out = subprocess.run([_AVR, "-print-search-dirs"], capture_output=True, text=True,
                             check=True).stdout
        install = next(l[len("install: "):] for l in out.splitlines()
                       if l.startswith("install: "))
        install = os.path.normpath(install)
        prefix = os.path.dirname(os.path.dirname(os.path.realpath(_AVR)))
        if os.path.relpath(install, prefix).split(os.sep)[1:2] != ["gcc"]:
            self.skipTest("avr-gcc is not installed as PREFIX/LIB/gcc/TARGET/VERSION")
        root = os.path.join(self.build, name)
        os.makedirs(os.path.join(root, "bin"))
        shutil.copy2(os.path.realpath(_AVR), os.path.join(root, "bin", "avr-gcc"))
        inst = os.path.join(root, os.path.relpath(install, prefix))
        os.makedirs(inst)
        for n in os.listdir(install):
            if n == "device-specs" and edit_specs:
                shutil.copytree(os.path.join(install, n), os.path.join(inst, n))
                with open(os.path.join(inst, n, "specs-atmega2560"), "a") as f:
                    f.write("\n")
            else:
                os.symlink(os.path.join(install, n), os.path.join(inst, n))
        lib = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(install))), "avr")
        if os.path.isdir(lib):
            dst = os.path.join(root, os.path.relpath(lib, prefix))
            if not os.path.exists(dst):
                os.symlink(lib, dst)
        return {"PATH": os.path.join(root, "bin") + os.pathsep + os.environ["PATH"]}

    def test_the_toolchains_install_path_does_not_move_the_tag_id(self):
        # Review #1661 round 9: a specs file of the toolchain's (AVR's
        # device-specs) is named by its path under the toolchain's root, so
        # one toolchain at two install paths gives one tag-id; a byte of the
        # specs file moves it.
        rev = "SOURCE_COMMIT=" + "1" * 40
        ids = [self._tag_id(rev, build=os.path.join(self.build, "b" + n),
                            env=self._toolchain("tc" + n, edit_specs=(n == "c")))
               for n in ("a", "b", "c")]
        self.assertEqual(ids[0], ids[1], "two install paths of one toolchain got two tag-ids")
        self.assertNotEqual(ids[0], ids[2], "an edited device-specs file kept the tag-id")

    def test_absolute_tool_paths_do_not_move_the_tag_id(self):
        # Review #1659: one toolchain at two install paths, its compiler and
        # objcopy named by absolute paths, gives one tag-id: the commands
        # are named by their programs' file names and the rest of the
        # identity's paths under the toolchain's root.
        rev = "SOURCE_COMMIT=" + "1" * 40
        ids = []
        for n in ("a", "b"):
            self._toolchain("abs" + n)
            bindir = os.path.join(self.build, "abs" + n, "bin")
            shutil.copy2(os.path.realpath(shutil.which("avr-objcopy")),
                         os.path.join(bindir, "avr-objcopy"))
            ids.append(self._tag_id(rev, "ARCH_CC=" + os.path.join(bindir, "avr-gcc"),
                                    "ARCH_OBJCOPY=" + os.path.join(bindir, "avr-objcopy"),
                                    build=os.path.join(self.build, "b" + n)))
        self.assertEqual(ids[0], ids[1], "two absolute paths of one toolchain got two tag-ids")

    def test_the_linker_a_search_prefix_selects_moves_the_tag_id(self):
        # Review #1659: the programs digested are the ones the link runs,
        # asked of the driver with the link's flags: an ld a -B prefix
        # selects is digested, so one replaced in place moves the tag-id.
        real = subprocess.run([_AVR, "-print-prog-name=ld"], capture_output=True, text=True,
                              check=True).stdout.strip()
        flags = self._make(_BOARD, "ALIAS_UCCS_V3=1", "--eval",
                           "tfw-ld: ; @echo '$(FW_LDFLAGS)'", "tfw-ld").stdout.strip()
        d = os.path.join(self.build, "prefix")
        os.makedirs(d)
        # The prefix through the link's flags, or through TFM_NS_LIBS, which
        # the link passes to the driver too.
        for var in (("FW_LDFLAGS=" + flags + " -B" + d + "/",), ("TFM_NS_LIBS=-B" + d + "/",)):
            ids = []
            for note in ("one", "two", "one"):
                with open(os.path.join(d, "ld.new"), "w") as f:
                    f.write("#!/bin/sh\n# %s\nexec %s \"$@\"\n" % (note, real))
                os.chmod(os.path.join(d, "ld.new"), 0o755)
                os.replace(os.path.join(d, "ld.new"), os.path.join(d, "ld"))
                ids.append(self._tag_id(*var))
            with self.subTest(var=var[0].split("=")[0]):
                self.assertNotEqual(ids[0], ids[1],
                                    "an ld under a -B prefix replaced in place kept the tag-id")
                self.assertEqual(ids[0], ids[2])

    def test_objcopy_replaced_in_place_moves_the_tag_id(self):
        # Review #1661 round 9: the identity holds the digest of the objcopy
        # the build runs, not only its --version text, so one replaced in
        # place by another program of the same --version moves the tag-id,
        # as it moves the HEX the measurement is taken over.
        # Review #1659: one a launcher runs (env TOOL) too, and the same for
        # the driver (env CC): the identity digests the program the command
        # runs, not only its first word.
        tool = os.path.join(self.build, "bin", "objcopy")
        os.makedirs(os.path.dirname(tool))
        real = shutil.which("avr-objcopy")
        for cmd in (tool, "env " + tool):
            ids = []
            for extra in ("", "--pad-to 0xFF80 ", ""):
                with open(tool + ".new", "w") as f:
                    f.write('#!/bin/sh\nexec %s %s"$@"\n' % (real, extra))
                os.chmod(tool + ".new", 0o755)
                os.replace(tool + ".new", tool)
                ids.append(self._tag_id("ARCH_OBJCOPY=" + cmd))
            with self.subTest(cmd=cmd.split()[0]):
                self.assertNotEqual(ids[0], ids[1], "an objcopy replaced in place kept the tag-id")
                self.assertEqual(ids[0], ids[2])
        cc = os.path.join(self.build, "bin", "cc")
        ids = []
        for note in ("one", "two", "one"):
            with open(cc + ".new", "w") as f:
                f.write('#!/bin/sh\n# %s\nexec %s "$@"\n' % (note, _AVR))
            os.chmod(cc + ".new", 0o755)
            os.replace(cc + ".new", cc)
            ids.append(self._tag_id("ARCH_CC=env " + cc))
        self.assertNotEqual(ids[0], ids[1], "a driver a launcher runs, replaced in place, kept the tag-id")
        self.assertEqual(ids[0], ids[2])

    def test_specs_found_by_a_search_directory_or_included_move_the_tag_id(self):
        # Review #1661: the identity digests each specs file the driver itself
        # reads: one found through -B in the application's compile flags, and
        # one a named specs file pulls in with %include, whose link-only edit
        # moves the tag-id.
        d = os.path.join(self.build, "specs")
        os.makedirs(d)
        with open(os.path.join(d, "outer.specs"), "w") as f:
            f.write("%include <inner.specs>\n")
        with open(os.path.join(d, "app.specs"), "w") as f:
            f.write("*cc1:\n+ -DTFW_TEST_APP_SPEC=1\n\n")
        app = ("APP_DIR=" + os.path.join(_REPO, "test", "app", "example"),
               "APP_CFLAGS=-B" + d + " -specs=app.specs")
        ids = []
        for body in ("*link:\n+ --relax\n\n", "*link:\n+ --no-relax\n\n"):
            with open(os.path.join(d, "inner.specs"), "w") as f:
                f.write(body)
            h, _ = self._id_header(_BOARD, "ALIAS_UCCS_V3=1", *app,
                                   "TFM_NS_LIBS=-B" + d + " -specs=outer.specs")
            ids.append(ref_coswid.read_id_header(h)[0])
        self.assertNotEqual(ids[0], ids[1], "an edited %include'd specs file kept the tag-id")

    def test_an_edited_compile_specs_file_recompiles_what_it_reaches(self):
        # Review #1661: each object's flags stamp holds the digests of the
        # specs files its compile reads, so a -D a specs file adds, edited in
        # place, recompiles the object, and the incremental image is the
        # clean one's.
        spec = os.path.join(self.build, "uecc.specs")
        base = (_BOARD, "ALIAS_UCCS_V3=1", "SOURCE_COMMIT=" + "1" * 40,
                "ARCH_UECC_CFLAGS=-specs=" + spec)
        inc = os.path.join(self.build, "inc")
        seen = []
        # *cc1, not *cpp: AVR's device-specs, read after, replace *cpp.
        for n, body in enumerate(("*cc1:\n+ -DuECC_SQUARE_FUNC=0\n\n",
                                  "*cc1:\n+ -DuECC_WORD_SIZE=1 -DuECC_SQUARE_FUNC=1\n\n")):
            with open(spec, "w") as f:
                f.write(body)
            self._make("firmware", *base, build=inc)
            seen.append((self._hex(inc), self._built_tag_id(inc)))
        clean = os.path.join(self.build, "clean")
        self._make("firmware", *base, build=clean)
        self.assertNotEqual(seen[0][0], seen[1][0], "the edited specs file left the image")
        self.assertEqual(self._hex(clean), seen[1][0],
                         "the incremental build is not the clean one after a specs edit")
        self.assertEqual(self._built_tag_id(clean), seen[1][1])
        self.assertNotEqual(seen[0][1], seen[1][1], "an object-specific specs edit kept the tag-id")

    def test_an_object_specific_specs_file_moves_the_tag_id_by_its_bytes(self):
        # Review #1665: a specs file only uECC.o's own flags read is digested
        # by its bytes, as the template's and the link's are, so an edit that
        # leaves uECC.o's bytes as they were still moves the tag-id.
        spec = os.path.join(self.build, "uecc.specs")
        base = (_BOARD, "ALIAS_UCCS_V3=1", "ARCH_UECC_CFLAGS=-specs=" + spec)
        d = self._make("firmware-dir", *base).stdout.strip()
        obj = os.path.join(d, "src", "third_party", "micro-ecc", "uECC.o")
        got = []
        for value in ("1", "2", "1"):
            with open(spec, "w") as f:
                f.write("*cc1:\n+ -DTFW_TEST_UNUSED_SPEC=%s\n\n" % value)
            tag_id = self._tag_id(*base[2:])
            with open(obj, "rb") as f:
                got.append((tag_id, f.read()))
        self.assertEqual(got[0][1], got[1][1], "the unused -D changed uECC.o")
        self.assertNotEqual(got[0][0], got[1][0], "an object-specific specs edit kept the tag-id")
        self.assertEqual(got[0][0], got[2][0])

    def test_a_legacy_build_writes_no_specs_list(self):
        # Review #1685: only the v3 identity reads a flags stamp's specs list
        # (STAMP.specs), so a version 1 or 2 build, which holds no image
        # lock, writes none and leaves one it finds as it is.
        v = "ALIAS_UCCS_V3=0"
        fw = self._make("firmware-dir", _BOARD, v).stdout.strip()
        self._make("firmware", _BOARD, v)
        found = [os.path.join(r, n) for r, _, names in os.walk(fw) for n in names if n.endswith(".specs")]
        self.assertEqual([], found)
        planted = os.path.join(fw, "src", "main.cflags.specs")
        with open(planted, "w") as f:
            f.write("a v3 build's list\n")
        self._make("firmware", _BOARD, v)
        with open(planted) as f:
            self.assertEqual("a v3 build's list\n", f.read())

    def test_the_locale_does_not_move_the_tag_id(self):
        # Review #1645 round 4 item 5: the probe link and the tool version
        # queries run under LC_ALL=C. Tools that translate their banner and
        # trace when the locale is not C (stand-ins that wrap the real ones)
        # give the C locale's tag-id under another locale.
        tools = os.path.join(self.build, "tools")
        os.makedirs(tools)
        wrapped = []
        for name, real in (("cc", _AVR), ("objcopy", _AVR[:-3] + "objcopy")):
            path = os.path.join(tools, name)
            with open(path, "w") as f:
                f.write('#!/bin/sh\n'
                        'case "$1:${LC_ALL:-${LANG:-C}}" in --version:C|--version:POSIX) ;;\n'
                        '  --version:*) echo "Version (uebersetzt)";;\n'
                        'esac\n'
                        'exec "%s" "$@"\n' % real)
            os.chmod(path, 0o755)
            wrapped.append(path)
        args = ("ARCH_CC=" + wrapped[0], "ARCH_OBJCOPY=" + wrapped[1])
        c = self._tag_id(*args, build=os.path.join(self.build, "c"),
                         env={"LC_ALL": "C", "LANG": "C"})
        other = self._tag_id(*args, build=os.path.join(self.build, "de"),
                             env={"LC_ALL": "de_DE.UTF-8", "LANG": "de_DE.UTF-8"})
        self.assertEqual(c, other, "the locale moved the tag-id")

    def test_the_id_header_follows_every_other_object(self):
        # Review #1645 item 1: step one compiles every object but
        # alias_tmpl_v3.o, step two writes the header from them, so the
        # header is never older than an object it digests and the template
        # object is never older than the header.
        self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1")
        (d,) = self._v3_dirs()
        h = os.stat(self._header(d)).st_mtime_ns
        tmpl = os.path.join(d, "src", "caps", "alias_tmpl_v3.o")
        for o in glob.glob(os.path.join(d, "**", "*.o"), recursive=True):
            if o != tmpl:
                self.assertLessEqual(os.stat(o).st_mtime_ns, h, o)
        self.assertGreaterEqual(os.stat(tmpl).st_mtime_ns, h)

    def test_the_claims_version_is_a_path_component(self):
        v1 = self._make("firmware-dir", _BOARD).stdout.strip()
        v3 = self._make("firmware-dir", _BOARD, "ALIAS_UCCS_V3=1").stdout.strip()
        self.assertEqual(os.path.join(self.build, "atmega2560", "uccs-v3", os.path.basename(v1)), v3)
        b1 = self._make("bench-dir", _BOARD).stdout.strip()
        b3 = self._make("bench-dir", _BOARD, "ALIAS_UCCS_V3=1").stdout.strip()
        self.assertNotEqual(b1, b3)
        self.assertIn(os.sep + "uccs-v3" + os.sep, b3)

    def test_a_v1_build_removes_v3_files_from_its_image_directory(self):
        d = self._make("firmware-dir", _BOARD).stdout.strip()
        os.makedirs(os.path.join(d, "alias-v3"))
        planted = [os.path.join(d, "trusted-firmware.coswid"),
                   os.path.join(d, "alias-v3", "alias_v3_id.h"),
                   os.path.join(d, "alias-v3", "alias_v3_layout.h")]
        for p in planted:
            with open(p, "w") as f:
                f.write("stale\n")
        self._make("firmware", _BOARD)
        self.assertTrue(os.path.exists(os.path.join(d, "trusted-firmware.hex")))
        for p in planted:
            self.assertFalse(os.path.exists(p), p)
        self.assertFalse(os.path.exists(os.path.join(d, "alias-v3")))

    def test_a_v1_build_keeps_a_file_the_generator_did_not_make(self):
        # Review #1645 round 4 item 7: the cleanup removes only the files
        # version 3's rules write, and their directory only when it is empty.
        d = self._make("firmware-dir", _BOARD).stdout.strip()
        os.makedirs(os.path.join(d, "alias-v3"))
        made = [os.path.join(d, "alias-v3", "alias_v3_id.h"),
                os.path.join(d, "alias-v3", "alias_v3_layout.h")]
        kept = os.path.join(d, "alias-v3", "notes.txt")
        for p in made + [kept]:
            with open(p, "w") as f:
                f.write("planted\n")
        self._make("firmware", _BOARD)
        for p in made:
            self.assertFalse(os.path.exists(p), p)
        with open(kept) as f:
            self.assertEqual("planted\n", f.read(), "a v1 build removed a file it did not make")

    def test_a_v1_build_removes_nothing_through_a_symbolic_link(self):
        # Review #1645 round 7: the cleanup enters the headers' directory only
        # when it is a real directory, and removes only regular files in it,
        # so a link at alias-v3 (or at a header) reaches nothing outside.
        d = self._make("firmware-dir", _BOARD).stdout.strip()
        os.makedirs(d)
        elsewhere = os.path.join(self.build, "elsewhere")
        os.makedirs(elsewhere)
        kept = [os.path.join(elsewhere, n) for n in ("alias_v3_id.h", "alias_v3_layout.h")]
        for p in kept:
            with open(p, "w") as f:
                f.write("not the build's\n")
        os.symlink(elsewhere, os.path.join(d, "alias-v3"))
        self._make("firmware", _BOARD)
        for p in kept:
            self.assertTrue(os.path.exists(p), p + " was removed through the link")
        os.unlink(os.path.join(d, "alias-v3"))
        os.makedirs(os.path.join(d, "alias-v3"))
        link = os.path.join(d, "alias-v3", "alias_v3_id.h")
        os.symlink(kept[0], link)
        self._make("firmware", _BOARD)
        self.assertTrue(os.path.lexists(link), "a link the build did not make was removed")
        self.assertTrue(os.path.exists(kept[0]))

    def test_a_v1_cleanup_that_cannot_remove_a_v3_file_fails(self):
        # Review #1661: each removal's failure fails the build, so it never
        # says "built" beside a stale reference or header.
        d = self._make("firmware-dir", _BOARD).stdout.strip()
        ref = os.path.join(d, "trusted-firmware.coswid")
        os.makedirs(os.path.join(ref, "inside"))
        p = self._make("firmware", _BOARD, ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertNotIn("built", p.stdout)
        shutil.rmtree(ref)
        hdrs = os.path.join(d, "alias-v3")
        os.makedirs(hdrs)
        stale = os.path.join(hdrs, "alias_v3_id.h")
        with open(stale, "w") as f:
            f.write("stale\n")
        os.chmod(hdrs, 0o555)
        self.addCleanup(os.chmod, hdrs, 0o755)
        if os.access(hdrs, os.W_OK):
            self.skipTest("a read-only directory stays writable here (root)")
        p = self._make("firmware", _BOARD, ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertNotIn("built", p.stdout)
        self.assertTrue(os.path.exists(stale))

    def test_auxiliary_images_wait_for_the_image_lock(self):
        # Review #1645 round 4 item 1: the bench images that compile with
        # FW_CFLAGS read the layout header, so outside the lock they are built
        # under the firmware image directory's lock: while a firmware build
        # holds it, they neither write the header nor compile.
        d = self._make("firmware-dir", _BOARD, "ALIAS_UCCS_V3=1").stdout.strip()
        bench = self._make("bench-dir", _BOARD, "ALIAS_UCCS_V3=1").stdout.strip()
        probe = self._make("wiznet-probe-dir", _BOARD, "ALIAS_UCCS_V3=1").stdout.strip()
        os.makedirs(d)
        for target in (os.path.join(bench, "agbench.elf"),
                       os.path.join(probe, "wiznet-probe.hex")):
            if os.path.exists(self._layout(d)):
                os.unlink(self._layout(d))
            with open(os.path.join(d, "build.lock"), "w") as lock:
                fcntl.flock(lock, fcntl.LOCK_EX)
                p = subprocess.Popen(
                    [_MAKE, "-s", "--no-print-directory", "-C", _REPO,
                     "BUILD_DIR=" + self.build, _BOARD, "ALIAS_UCCS_V3=1", target],
                    env=_env(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                self.addCleanup(lambda p=p: p.poll() is None and p.kill())
                try:
                    with self.assertRaises(subprocess.TimeoutExpired,
                                           msg=target + " did not wait for the lock"):
                        p.wait(timeout=5)
                    self.assertFalse(os.path.exists(self._layout(d)),
                                     target + " wrote the layout header outside the lock")
                    self.assertFalse(os.path.exists(target), target)
                finally:
                    fcntl.flock(lock, fcntl.LOCK_UN)
                    out = p.communicate(timeout=900)[0]
            self.assertEqual(0, p.returncode, out)
            self.assertTrue(os.path.exists(target), target)
            self.assertTrue(os.path.exists(self._layout(d)))

    def test_objects_asked_for_by_name_wait_for_the_image_lock(self):
        # Review #1645 round 5: outside the lock, a firmware object, an
        # application object, an object's flag stamp and the compiler stamp
        # asked for by file name are built by a make under the image
        # directory's lock: while a build holds it, none of them compiles or
        # is written, so none can replace an object the identity has read.
        app = ("APP_DIR=" + os.path.join(_REPO, "test", "app", "example"),)
        d = self._make("firmware-dir", _BOARD, "ALIAS_UCCS_V3=1", *app).stdout.strip()
        src = next(n for n in sorted(os.listdir(os.path.join(_REPO, "test", "app", "example")))
                   if n.endswith(".c"))
        for target in (os.path.join(d, "src", "main.o"),
                       os.path.join(d, "app", src[:-2] + ".o"),
                       os.path.join(d, "src", "core", "reader.cflags"),
                       os.path.join(d, "compiler.id")):
            shutil.rmtree(d, ignore_errors=True)
            os.makedirs(d)
            with open(os.path.join(d, "build.lock"), "w") as lock:
                fcntl.flock(lock, fcntl.LOCK_EX)
                p = subprocess.Popen(
                    [_MAKE, "-s", "--no-print-directory", "-C", _REPO,
                     "BUILD_DIR=" + self.build, _BOARD, "ALIAS_UCCS_V3=1", *app, target],
                    env=_env(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                self.addCleanup(lambda p=p: p.poll() is None and p.kill())
                try:
                    with self.assertRaises(subprocess.TimeoutExpired,
                                           msg=target + " did not wait for the lock"):
                        p.wait(timeout=5)
                    self.assertEqual(["build.lock"], os.listdir(d),
                                     target + " wrote beside the lock's holder")
                finally:
                    fcntl.flock(lock, fcntl.LOCK_UN)
                    out = p.communicate(timeout=900)[0]
            self.assertEqual(0, p.returncode, out)
            self.assertTrue(os.path.exists(target), target)

    def test_bench_objects_wait_for_the_header(self):
        d = self._make("bench-dir", _BOARD, "ALIAS_UCCS_V3=1").stdout.strip()
        obj = os.path.join(d, "src", "caps", "alias_tmpl_v3.o")
        self._make(obj, _BOARD, "ALIAS_UCCS_V3=1")
        self.assertTrue(os.path.exists(obj))

    def test_app_objects_follow_their_compile_flags(self):
        app = ("APP_DIR=" + os.path.join(_REPO, "test", "app", "example"),)
        self._make("firmware", _BOARD, *app, "APP_CFLAGS=-DTFW_TEST_FLAG=1")
        (obj,) = glob.glob(os.path.join(self.build, "atmega2560", "*", "app", "*.o"))
        m = os.stat(obj).st_mtime_ns
        self._make("firmware", _BOARD, *app, "APP_CFLAGS=-DTFW_TEST_FLAG=1")
        self.assertEqual(m, os.stat(obj).st_mtime_ns, "unchanged flags recompiled the application")
        self._make("firmware", _BOARD, *app, "APP_CFLAGS=-DTFW_TEST_FLAG=2")
        self.assertNotEqual(m, os.stat(obj).st_mtime_ns, "a changed APP_CFLAGS kept the old object")

    def test_app_objects_follow_the_compiler(self):
        # Review #1645 round 4 item 4: the application's stamp names ARCH_CC,
        # as the firmware objects' do: another compiler rebuilds them.
        app = ("APP_DIR=" + os.path.join(_REPO, "test", "app", "example"),)
        self._make("firmware", _BOARD, *app)
        (obj,) = glob.glob(os.path.join(self.build, "atmega2560", "*", "app", "*.o"))
        m = os.stat(obj).st_mtime_ns
        self._make("firmware", _BOARD, *app, "ARCH_CC=" + _AVR)
        self.assertNotEqual(m, os.stat(obj).st_mtime_ns, "a changed ARCH_CC kept the old object")

    def test_objects_follow_a_compiler_upgraded_in_place(self):
        # Review #1645 round 5: ARCH_CC names the same path before and after
        # an upgrade, so the flag stamps alone would keep the old objects.
        # The shared compiler-identity stamp holds the driver's digest: a new
        # driver at the same path rebuilds the firmware's and the
        # application's objects, and the same driver rebuilds neither.
        app = ("APP_DIR=" + os.path.join(_REPO, "test", "app", "example"),)
        cc = os.path.join(self.build, "toolchain", "avr-gcc")
        os.makedirs(os.path.dirname(cc))

        def install(note):
            with open(cc, "w") as f:
                f.write("#!/bin/sh\n# " + note + "\nexec " + _AVR + ' "$@"\n')
            os.chmod(cc, 0o755)

        install("release 1")
        args = ("firmware", _BOARD, "ARCH_CC=" + cc) + app
        self._make(*args)
        (fw,) = glob.glob(os.path.join(self.build, "atmega2560", "*", "src", "main.o"))
        (ap,) = glob.glob(os.path.join(self.build, "atmega2560", "*", "app", "*.o"))
        m = [os.stat(o).st_mtime_ns for o in (fw, ap)]
        self._make(*args)
        self.assertEqual(m, [os.stat(o).st_mtime_ns for o in (fw, ap)],
                         "the same compiler rebuilt the objects")
        install("release 2")
        self._make(*args)
        for o, before in zip((fw, ap), m):
            self.assertNotEqual(before, os.stat(o).st_mtime_ns,
                                o + ": a compiler upgraded in place kept the old object")

    def test_objects_follow_a_compiler_replaced_behind_a_launcher(self):
        # Review #1659 round 12: the compiler-identity stamp digests every
        # program a multiword ARCH_CC names, so a driver replaced behind env
        # (whose own digest is unchanged) rebuilds the objects, as the v3
        # tag-id, which digests it too, moves.
        cc = os.path.join(self.build, "toolchain", "avr-gcc")
        os.makedirs(os.path.dirname(cc))

        def install(note):
            with open(cc + ".new", "w") as f:
                f.write("#!/bin/sh\n# " + note + "\nexec " + _AVR + ' "$@"\n')
            os.chmod(cc + ".new", 0o755)
            os.replace(cc + ".new", cc)

        install("release 1")
        args = ("firmware", _BOARD, "ARCH_CC=env " + cc)
        self._make(*args)
        (fw,) = glob.glob(os.path.join(self.build, "atmega2560", "*", "src", "main.o"))
        m = os.stat(fw).st_mtime_ns
        self._make(*args)
        self.assertEqual(m, os.stat(fw).st_mtime_ns, "the same compiler rebuilt the object")
        install("release 2")
        self._make(*args)
        self.assertNotEqual(m, os.stat(fw).st_mtime_ns,
                            "a compiler replaced behind env kept the old object")

    def test_a_tool_is_found_by_the_path_its_launcher_sets(self):
        # Review #1659 round 12: "env PATH=DIR tool" runs DIR's tool, so the
        # stamp digests that one, not what the make's own PATH finds; an env
        # form that clears PATH before a bare program name is refused.
        bindir = os.path.join(self.build, "bin")
        os.makedirs(bindir)
        tool = os.path.join(bindir, "tfw-objcopy")
        real = shutil.which("avr-objcopy")
        cmd = "ARCH_OBJCOPY=env PATH=%s:%s tfw-objcopy" % (bindir, os.environ["PATH"])
        hex_path = os.path.join(self._make("firmware-dir", _BOARD).stdout.strip(),
                                "trusted-firmware.hex")
        seen = []
        for extra in ("", "--pad-to 0xFF80 ", ""):
            with open(tool + ".new", "w") as f:
                f.write('#!/bin/sh\nexec %s %s"$@"\n' % (real, extra))
            os.chmod(tool + ".new", 0o755)
            os.replace(tool + ".new", tool)
            self._make("firmware", _BOARD, cmd)
            with open(hex_path) as f:
                seen.append(f.read())
        self.assertNotEqual(seen[0], seen[1], "the objcopy env's PATH finds left the old conversion")
        self.assertEqual(seen[0], seen[2], "the old objcopy left the new conversion")
        # Review #1659 round 13: env's long options with "=" are options,
        # not assignments, short ones are read letter by letter, and the
        # program env runs must resolve: "env --chdir=DIR ./tool" runs
        # DIR's tool, which the stamp would otherwise never digest.
        for form in ("env -i tfw-objcopy", "env -u PATH tfw-objcopy", "env -S tfw-objcopy",
                     "env --chdir=%s ./tfw-objcopy" % bindir, "env -vC%s ./tfw-objcopy" % bindir,
                     "env --split-string=tfw-objcopy", "env --unset=PATH tfw-objcopy",
                     "env -vuPATH tfw-objcopy", "env ./tfw-objcopy"):
            with self.subTest(form=form):
                p = self._make("firmware", _BOARD, "ARCH_OBJCOPY=" + form, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn("cannot find the program of tool", p.stderr)

    def test_a_new_tag_id_recompiles_only_the_template(self):
        # Review #1645 decision (a): only alias_tmpl_v3.c includes the id
        # header; alias.c, csr.c and dispatch.c take the layout numbers from
        # alias_v3_layout.h, which holds no tag-id. Changing only the id
        # header's bytes recompiles exactly alias_tmpl_v3.o.
        self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1")
        (d,) = self._v3_dirs()
        with open(self._layout(d), encoding="ascii") as f:
            self.assertNotIn("TAG_ID", f.read())
        objs = glob.glob(os.path.join(d, "**", "*.o"), recursive=True)
        # make compares nanosecond times: the header's rewrite, after the
        # build returned, is newer than every object without a wait.
        before = {o: os.stat(o).st_mtime_ns for o in objs}
        with open(self._header(d), "a", encoding="ascii") as f:
            f.write("/* changed */\n")
        self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1")
        rebuilt = sorted(os.path.relpath(o, d) for o in objs
                         if os.stat(o).st_mtime_ns != before[o])
        self.assertEqual([os.path.join("src", "caps", "alias_tmpl_v3.o")], rebuilt)

    def _built_tag_id(self, build):
        (path,) = glob.glob(os.path.join(build, "atmega2560", "uccs-v3", "*",
                                         "alias-v3", "alias_v3_id.h"))
        return ref_coswid.read_id_header(path)[0]

    def test_the_app_digest_moves_the_tag_id(self):
        # Review #1645 item 1: the validated effective application digest is
        # part of the identity: two references for one application's code
        # give two tag-ids.
        app = "APP_DIR=" + os.path.join(_REPO, "test", "app", "example")
        ids = []
        for n, ref in enumerate(("ab" * 32, "cd" * 32)):
            b = os.path.join(self.build, "app%d" % n)
            self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1", app, "APP_EVIDENCE_REF=" + ref,
                       build=b)
            ids.append(self._built_tag_id(b))
        self.assertNotEqual(ids[0], ids[1])

    def test_the_apps_declared_digest_outranks_an_ordinary_environment(self):
        # Review #1661: an ordinary environment value keeps make's normal
        # precedence, so app.mk's later assignment sets the digest the
        # firmware reports, and the reference carries that one, not the
        # inherited one. The tag-id is the one built with no environment.
        app = "APP_DIR=" + os.path.join(_REPO, "test", "app", "example")
        declared = bytes(range(0xE0, 0x100))
        ids = []
        for n, env in enumerate(({}, {"APP_EVIDENCE_REF": "ab" * 32})):
            b = os.path.join(self.build, "env%d" % n)
            self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1", app, build=b, env=env)
            ids.append(self._built_tag_id(b))
            (ref,) = glob.glob(os.path.join(b, "atmega2560", "uccs-v3", "*", "*.coswid"))
            with open(ref, "rb") as f:
                body = f.read()
            self.assertIn(declared, body, "the reference lost app.mk's digest")
            self.assertNotIn(b"\xab" * 32, body, "the reference took the environment's digest")
        self.assertEqual(ids[0], ids[1], "the environment's digest moved the tag-id")

    def _hex(self, build):
        (path,) = glob.glob(os.path.join(build, "atmega2560", "uccs-v3", "*",
                                         "trusted-firmware.hex"))
        with open(path, "rb") as f:
            return f.read()

    def test_the_hex_follows_its_conversion_flags(self):
        # Review #1645 round 7: the HEX depends on a stamp of objcopy and
        # FW_HEX_FLAGS on every claims version, so changing only the
        # conversion's flags converts the ELF again.
        padded = "FW_HEX_FLAGS=-O ihex -R .eeprom --pad-to 0xFF80"
        for v3 in ("0", "1"):
            with self.subTest(v3=v3):
                v = "ALIAS_UCCS_V3=" + v3
                hex_path = os.path.join(self._make("firmware-dir", _BOARD, v).stdout.strip(),
                                        "trusted-firmware.hex")
                seen = []
                for flags in ((), (padded,), ()):
                    self._make("firmware", _BOARD, v, *flags)
                    with open(hex_path) as f:
                        seen.append(f.read())
                self.assertNotEqual(seen[0], seen[1], "the new flags left the old conversion")
                self.assertEqual(seen[0], seen[2], "the old flags left the new conversion")

    def test_the_hex_follows_objcopy_replaced_in_place(self):
        # Review #1661: the HEX's stamp holds the digest of the objcopy the
        # command resolves to, so one replaced at the same path, with the
        # compiler and the ELF unchanged, converts the ELF again. Review
        # #1659: so does one a launcher runs (a multiword command, env TOOL):
        # the stamp digests the program the command runs, not the launcher.
        tool = os.path.join(self.build, "bin", "objcopy")
        os.makedirs(os.path.dirname(tool))
        real = shutil.which("avr-objcopy")
        for v3, cmd in (("0", tool), ("1", tool), ("0", "env " + tool), ("1", "env " + tool)):
            with self.subTest(v3=v3, cmd=cmd.split()[0]):
                v = ("ALIAS_UCCS_V3=" + v3, "ARCH_OBJCOPY=" + cmd)
                hex_path = os.path.join(self._make("firmware-dir", _BOARD, *v).stdout.strip(),
                                        "trusted-firmware.hex")
                seen = []
                for extra in ("", "--pad-to 0xFF80 ", ""):
                    with open(tool + ".new", "w") as f:
                        f.write('#!/bin/sh\nexec %s %s"$@"\n' % (real, extra))
                    os.chmod(tool + ".new", 0o755)
                    os.replace(tool + ".new", tool)
                    self._make("firmware", _BOARD, *v)
                    with open(hex_path) as f:
                        seen.append(f.read())
                self.assertNotEqual(seen[0], seen[1], "the new objcopy left the old conversion")
                self.assertEqual(seen[0], seen[2], "the old objcopy left the new conversion")

    def test_the_hex_follows_the_files_its_flags_name(self):
        # Review #1659 round 12: objcopy reads --add-section's FILE and an
        # @FILE's options, so an edit to either, with the flags' text the
        # same, converts the ELF again.
        data = os.path.join(self.build, "extra.bin")
        resp = os.path.join(self.build, "hex.rsp")
        flags = ("FW_HEX_FLAGS=-O ihex -R .eeprom --add-section .tfwx=%s "
                 "--set-section-flags .tfwx=alloc,load,contents "
                 "--change-section-address .tfwx=0xff00 @%s" % (data, resp))
        hex_path = os.path.join(self._make("firmware-dir", _BOARD).stdout.strip(),
                                "trusted-firmware.hex")
        seen = []
        for body, opts in (("one", ""), ("two", ""), ("two", "--gap-fill 0x11")):
            with open(data, "w") as f:
                f.write(body)
            with open(resp, "w") as f:
                f.write(opts + "\n")
            self._make("firmware", _BOARD, flags)
            with open(hex_path) as f:
                seen.append(f.read())
        self.assertNotEqual(seen[0], seen[1], "an edited --add-section file left the old conversion")
        self.assertNotEqual(seen[1], seen[2], "an edited response file left the old conversion")

    def test_the_hex_follows_a_file_behind_a_launchers_terminator(self):
        # Review #1682: "env -- objcopy" ended the option scan at env's "--",
        # so an edited payload left the old conversion.
        data = os.path.join(self.build, "extra.bin")
        args = ("ARCH_OBJCOPY=env -- " + shutil.which("avr-objcopy"),
                "FW_HEX_FLAGS=-O ihex -R .eeprom --add-section .tfwx=%s "
                "--set-section-flags .tfwx=alloc,load,contents "
                "--change-section-address .tfwx=0xff00" % data)
        hex_path = os.path.join(self._make("firmware-dir", _BOARD).stdout.strip(),
                                "trusted-firmware.hex")
        seen = []
        for body in ("one", "two"):
            with open(data, "w") as f:
                f.write(body)
            self._make("firmware", _BOARD, *args)
            with open(hex_path) as f:
                seen.append(f.read())
        self.assertNotEqual(seen[0], seen[1], "an edited payload left the old conversion")

    def test_the_hex_follows_a_quoted_file_in_a_response_file(self):
        # Review #1659 round 13: objcopy splits an @FILE's text as binutils
        # does, quotes and backslashes included, so a payload whose name
        # holds a space is one file; an edit to it alone, the response file
        # the same, converts the ELF again.
        data = os.path.join(self.build, "extra payload.bin")
        resp = os.path.join(self.build, "hex.rsp")
        with open(resp, "w") as f:
            f.write("--add-section '.tfwx=%s' --set-section-flags .tfwx=alloc,load,contents "
                    "--change-section-address .tfwx=0xff00\n" % data)
        flags = "FW_HEX_FLAGS=-O ihex -R .eeprom @%s" % resp
        hex_path = os.path.join(self._make("firmware-dir", _BOARD).stdout.strip(),
                                "trusted-firmware.hex")
        seen = []
        for body in ("one", "two"):
            with open(data, "w") as f:
                f.write(body)
            self._make("firmware", _BOARD, flags)
            with open(hex_path) as f:
                seen.append(f.read())
        self.assertNotEqual(seen[0], seen[1], "an edited quoted payload left the old conversion")

    def test_an_edited_conversion_input_moves_the_tag_id(self):
        # Review #1659 round 13: a payload objcopy adds inside the slot is
        # in the image, so an edit to it, the flags' text the same, gives
        # the image another tag-id, embedded and in its header; the first
        # payload again gives the first tag-id again.
        flags = ("FW_HEX_FLAGS=-O ihex -R .eeprom --add-section .tfwx=%s "
                 "--set-section-flags .tfwx=alloc,load,contents "
                 "--change-section-address .tfwx=0xff00")
        data = os.path.join(self.build, "extra.bin")
        d = self._make("firmware-dir", _BOARD, "ALIAS_UCCS_V3=1", flags % data).stdout.strip()
        ids = []
        for path, body in ((data, "one"), (data, "two"), (data, "one")):
            with open(path, "w") as f:
                f.write(body)
            self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1", flags % path)
            tag_id = self._embedded_tag_id(d)
            self.assertEqual(ref_coswid.read_id_header(self._header(d))[0], tag_id)
            ids.append(tag_id)
        self.assertNotEqual(ids[0], ids[1], "an edited in-slot payload kept the tag-id")
        self.assertEqual(ids[0], ids[2], "the first payload again moved the tag-id")

    def test_size_check_refuses_a_hex_past_the_application_slot(self):
        # Review #1659 round 12: the conversion can extend the HEX past the
        # slot while the ELF's reading is within budget; size-check reads
        # the HEX too, so neither flash nor provenance-one takes it. Round
        # 13: the slot is the board's application region, the Mega's A/B
        # primary [0, 0x10000), not the part. Round 14: the Mega has a
        # tfw-boot row, whose trailer is the slot's last TFW_BOOT_TRAILER_LEN
        # (128) bytes, so the application ends at 0xFF80: its last byte
        # passes, and the first trailer byte and the first byte past the
        # slot, where the secondary slot begins, are refused.
        flashed = os.path.join(self.build, "flashed")
        self._make("size-check", _BOARD, "FW_HEX_FLAGS=-O ihex -R .eeprom --pad-to 0xFF80")
        for end in ("0xFF81", "0x10000", "0x10001"):
            past = "FW_HEX_FLAGS=-O ihex -R .eeprom --pad-to " + end
            for goal in ("size-check", "flash"):
                with self.subTest(end=end, goal=goal):
                    p = self._make(goal, _BOARD, past, "ARCH_FLASH=touch " + flashed, ok=False)
                    self.assertNotEqual(0, p.returncode)
                    self.assertIn("does not fit the application slot", p.stdout + p.stderr)
                    self.assertFalse(os.path.exists(flashed))
        self._make("size-check", _BOARD)

    def test_provenance_and_the_reference_hold_the_image_to_the_slot(self):
        # Review #1682: provenance-one bounded its snapshot, and coswid-ref
        # its measurement, by FWHASH_SIZE, the whole slot with the boot
        # trailer, so a HEX with a byte in the trailer that size-check refuses
        # was published (here size-check not run, -o) and described. Both now
        # read the HEX within the Mega's slot less its 128-byte trailer: the
        # 65408 bytes [0, 0xFF80).
        trailer = "FW_HEX_FLAGS=-O ihex -R .eeprom --pad-to 0xFF81"
        rel = self._release("ALIAS_UCCS_V3=0", trailer)
        for ext in (".bin", ".json"):
            if os.path.exists(rel + ext):
                os.remove(rel + ext)
        p = self._make("provenance-one", "-o", "size-check", _BOARD, trailer,
                       "SOURCE_COMMIT=" + "1" * 40, ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertIn("past the 65408-byte application", p.stdout + p.stderr)
        self.assertFalse(os.path.exists(rel + ".json"), "an image past the slot was published")
        p = self._make("coswid-ref", _BOARD, "ALIAS_UCCS_V3=1", trailer, ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertIn("past the 65408-byte application", p.stdout + p.stderr)
        self._make("coswid-ref", _BOARD, "ALIAS_UCCS_V3=1", "FW_HEX_FLAGS=-O ihex -R .eeprom --pad-to 0xFF80")

    def test_size_check_holds_the_flashed_hex_to_the_flash_budget(self):
        # #1663: the budget holds the bytes the programmer writes, the HEX's
        # [base, last byte] as fwhash.py measures it, not the ELF's text +
        # data alone. Padding the HEX to 0xFF00 inside the slot leaves the
        # ELF's reading as it was; a budget one byte short of the HEX is
        # refused, flash programs nothing, and the HEX's length passes.
        flashed = os.path.join(self.build, "flashed")
        padded = "FW_HEX_FLAGS=-O ihex -R .eeprom --pad-to 0xFF00"
        for goal in ("size-check", "flash"):
            with self.subTest(goal=goal):
                p = self._make(goal, _BOARD, padded, "FLASH_BUDGET=65279",
                               "ARCH_FLASH=touch " + flashed, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn("FLASH BUDGET EXCEEDED for atmega2560", p.stdout + p.stderr)
                self.assertIn(" 65280 / 65279", p.stdout)
                self.assertFalse(os.path.exists(flashed))
        p = self._make("size-check", _BOARD, padded, "FLASH_BUDGET=65280")
        self.assertIn(" 65280 / 65280", p.stdout)
        p = self._make("size-check", _BOARD, "FLASH_BUDGET=65279")
        self.assertNotIn("FLASH BUDGET EXCEEDED", p.stdout)

    def test_an_incremental_build_equals_a_clean_one(self):
        # Review #1645 item 2: each object depends on a stamp of the flags it
        # is really compiled with, so a changed F_CPU (every object) or a
        # changed micro-ecc option (uECC.o's own flags only) recompiles what
        # it reaches, and the incremental image is the clean one's.
        base = (_BOARD, "ALIAS_UCCS_V3=1", "SOURCE_COMMIT=" + "1" * 40)
        inc = os.path.join(self.build, "inc")
        self._make("firmware", *base, build=inc)
        old = self._hex(inc)
        old_id = self._built_tag_id(inc)
        for n, change in enumerate((
                "F_CPU=8000000",
                "ARCH_UECC_CFLAGS=-DuECC_WORD_SIZE=1 -DuECC_SQUARE_FUNC=1")):
            with self.subTest(change=change):
                self._make("firmware", *base, change, build=inc)
                clean = os.path.join(self.build, "clean%d" % n)
                self._make("firmware", *base, change, build=clean)
                self.assertNotEqual(old, self._hex(inc), change + " left the image as it was")
                self.assertEqual(self._hex(clean), self._hex(inc),
                                 "the incremental build is not the clean one after " + change)
                # Item 1: the objects changed, so the tag-id did, and the
                # incremental and the clean build agree on it.
                self.assertNotEqual(old_id, self._built_tag_id(inc),
                                    change + " left the tag-id as it was")
                self.assertEqual(self._built_tag_id(clean), self._built_tag_id(inc))

    def test_one_build_at_a_time_in_an_image_directory(self):
        # Review #1645 item 3: make firmware waits for the image directory's
        # lock and holds it through the HEX and its reference, so a build
        # with another VERSION cannot pair its header with this one's image.
        # Round 3 item 3: so does every other target that reaches the image
        # (size-check, provenance-one, flash, the simavr runs) and the
        # image's files asked for by name; each leaves the pair behind.
        import fcntl
        d = self._make("firmware-dir", _BOARD, "ALIAS_UCCS_V3=1").stdout.strip()
        hexfile = os.path.join(d, "trusted-firmware.hex")
        for goal in ("firmware", "size-check", "provenance-one", hexfile):
            with self.subTest(goal=goal):
                shutil.rmtree(d, ignore_errors=True)
                os.makedirs(d)
                with open(os.path.join(d, "build.lock"), "w") as lock:
                    fcntl.flock(lock, fcntl.LOCK_EX)
                    p = subprocess.Popen(
                        [_MAKE, "-s", "--no-print-directory", "-C", _REPO,
                         "BUILD_DIR=" + self.build, goal, _BOARD, "ALIAS_UCCS_V3=1",
                         "SOURCE_COMMIT=" + "1" * 40],
                        env=_env(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                    self.addCleanup(lambda p=p: p.poll() is None and p.kill())
                    with self.assertRaises(subprocess.TimeoutExpired):
                        p.wait(timeout=5)
                    self.assertFalse(os.path.exists(self._header(d)),
                                     goal + " ran beside the lock's holder")
                    self.assertFalse(glob.glob(os.path.join(d, "**", "*.o"), recursive=True),
                                     goal + " compiled beside the lock's holder")
                out, _ = p.communicate(timeout=900)
                self.assertEqual(0, p.returncode, out)
                for name in ("trusted-firmware.hex", "trusted-firmware.coswid"):
                    self.assertTrue(os.path.exists(os.path.join(d, name)), goal + ": " + name)

    def test_the_image_lock_is_held_while_the_image_is_read(self):
        # Review #1645 round 5: flash, provenance-one and size-check read the
        # image's files after they are built; outside the lock each runs
        # under it, so another build cannot replace a file between the reads.
        # The tool each one runs (the programmer, the measurement, the size
        # reader) is wrapped in a check that the image directory's lock is
        # held by another process while it runs, and refuses otherwise.
        self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1")
        (d,) = self._v3_dirs()
        lockfile = os.path.join(d, "build.lock")
        check = os.path.join(self.build, "lockcheck.py")
        with open(check, "w") as f:
            f.write("import fcntl, os, sys\n"
                    "with open(sys.argv[1]) as f:\n"
                    "    try:\n"
                    "        fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)\n"
                    "    except BlockingIOError:\n"
                    "        os.execvp(sys.argv[2], sys.argv[2:])\n"
                    "sys.exit('lockcheck: run outside the image lock')\n")
        held = sys.executable + " -B " + check + " " + lockfile + " "
        p = subprocess.run(held.split() + ["true"], capture_output=True, text=True)
        self.assertNotEqual(0, p.returncode, "the check passed with no lock held")
        flashed = os.path.join(self.build, "flashed")
        for goal, var, want in (
                ("flash", "ARCH_FLASH=" + held + "touch " + flashed, flashed),
                ("provenance-one", "FWHASH=" + held + "python3 -B scripts/fwhash.py",
                 self._release("ALIAS_UCCS_V3=1") + ".json"),
                ("size-check", "ARCH_SIZE=" + held + "avr-size", None)):
            with self.subTest(goal=goal):
                p = self._make(goal, _BOARD, "ALIAS_UCCS_V3=1", var, "SOURCE_COMMIT=" + "1" * 40)
                self.assertNotIn("lockcheck", p.stdout + p.stderr)
                if want:
                    self.assertTrue(os.path.exists(want), want)

    def test_flash_and_provenance_refuse_an_image_over_budget(self):
        # Review #1645 round 6: flash and provenance-one run size-check
        # first, on version 1 and under version 3's lock, so an image over
        # its board's RAM budget is neither programmed nor published. The
        # programmer is a stub that leaves a file when it runs.
        flashed = os.path.join(self.build, "flashed")
        manifest = os.path.join(self.build, "release", "atmega2560-auto.json")
        for v3 in ("0", "1"):
            published = self._release("ALIAS_UCCS_V3=" + v3) + ".json"
            for goal, out in (("flash", flashed), ("provenance-one", published)):
                with self.subTest(v3=v3, goal=goal):
                    p = self._make(goal, _BOARD, "ALIAS_UCCS_V3=" + v3, "RAM_BUDGET=1",
                                   "ARCH_FLASH=touch " + flashed,
                                   "SOURCE_COMMIT=" + "1" * 40, ok=False)
                    self.assertNotEqual(0, p.returncode)
                    self.assertIn("RAM BUDGET EXCEEDED", p.stdout + p.stderr)
                    self.assertFalse(os.path.exists(out), out)
        # Within the budget the same stub programs and the manifest is written.
        for goal, out in (("flash", flashed), ("provenance-one", manifest)):
            self._make(goal, _BOARD, "ARCH_FLASH=touch " + flashed, "SOURCE_COMMIT=" + "1" * 40)
            self.assertTrue(os.path.exists(out), out)

    def test_each_variant_publishes_and_signs_its_own_release_files(self):
        # Review #1645 round 7: a version 3 image's release files name its
        # claims version and its variant, so a v1 build, a v3 build and a
        # second v3 variant of one board and tier never overwrite one
        # another's manifest or .bin, and suit-tbs signs the .bin of the
        # variant it was asked for. A version 1 image keeps its path.
        # Review #1661: each .bin is checked against its own manifest, not a
        # pool of all of them. Its SUIT manifest names its digest, and its
        # .suit-tbs the manifest's. image-tbs's trailer bytes measure it too.
        builds = (("ALIAS_UCCS_V3=0",), ("ALIAS_UCCS_V3=1",),
                  ("ALIAS_UCCS_V3=1", "FW_UECC_OPT=0"))
        names = [self._release(*args) for args in builds]
        self.assertEqual(os.path.join(self.build, "release", "atmega2560-auto"), names[0])
        self.assertIn("-uccs-v3-", names[1])
        self.assertEqual(3, len(set(names)), names)
        for args, name in zip(builds, names):
            with self.subTest(args=args):
                for goal in ("suit-tbs", "image-tbs"):
                    self._make(goal, _BOARD, *args, "IMAGE_VERSION=1",
                               "SOURCE_COMMIT=" + "1" * 40)
                for ext in (".json", ".bin", ".suit-manifest", ".suit-tbs", ".tbs"):
                    self.assertTrue(os.path.exists(name + ext), name + ext)
        digests = set()
        for name in names:
            with self.subTest(name=name):
                def read(ext):
                    with open(name + ext, "rb") as f:
                        return f.read()
                image = read(".bin")
                digest = hashlib.sha256(image).digest()
                manifest = json.loads(read(".json"))
                self.assertEqual(digest.hex(), manifest["fwhash_sha256"])
                self.assertEqual(len(image), manifest["image_len"])
                suit = read(".suit-manifest")
                self.assertIn(digest, suit)
                self.assertIn(hashlib.sha256(suit).digest(), read(".suit-tbs"))
                self.assertIn(digest, read(".tbs"))
                digests.add(digest)
        self.assertEqual(3, len(digests), "two variants published one image")

    def _app(self, name):
        # The example application under another APP_NAME, in a directory of its own.
        src = os.path.join(_REPO, "test", "app", "example")
        dst = os.path.join(self.build, "apps", name)
        shutil.copytree(src, dst)
        with open(os.path.join(dst, "app.mk")) as f:
            text = f.read().replace("APP_NAME := heartbeat", "APP_NAME := " + name)
        with open(os.path.join(dst, "app.mk"), "w") as f:
            f.write(text)
        return "APP_DIR=" + dst

    def test_an_app_name_spelling_an_option_is_its_own_variant(self):
        # Review #1659: an application named demo-uecc0 at the board's level
        # and one named demo at FW_UECC_OPT=0 are two images, so they have
        # two directories and two release names; the application's name is
        # the variant's last component.
        builds = ((self._app("demo-uecc0"),), (self._app("demo"), "FW_UECC_OPT=0"))
        dirs = [self._make("firmware-dir", _BOARD, "ALIAS_UCCS_V3=1", *b).stdout.strip()
                for b in builds]
        names = [self._release("ALIAS_UCCS_V3=1", *b) for b in builds]
        self.assertNotEqual(dirs[0], dirs[1])
        self.assertNotEqual(names[0], names[1])
        self.assertTrue(names[0].endswith("-app-demo-uecc0"), names[0])
        self.assertTrue(names[1].endswith("-uecc0-app-demo"), names[1])

    def test_the_event_record_names_the_variant(self):
        # HSM=1 and HSM=0 are two version 3 images of one board and tier, one
        # with the security-event record's digest and one without: they share
        # neither a build directory nor a release name. HSM is the board's own
        # default here (0 on the ATmega2560, 1 on the MPS2) or the command line's.
        app = "APP_DIR=" + os.path.join(_REPO, "test", "app", "example")
        mega = (_BOARD, "MEASURE_SOFT_CSR=1")
        for (board, *flags), without, with_record in (
                (mega, (), ("HSM=1",)), (mega, ("HSM=0",), ("HSM=1",)),
                (("BOARD=mps2-an505",), ("HSM=0",), ())):
            for extra in ((), (app,)):
                with self.subTest(board=board, without=without, app=bool(extra)):
                    args = ("CRYPTO=soft", *flags, *extra)
                    dirs, names = [], []
                    for hsm in (without, with_record):
                        dirs.append(self._make("firmware-dir", board, *args, *hsm,
                                               "ALIAS_UCCS_V3=1").stdout.strip())
                        names.append(self._release(*args, *hsm, "ALIAS_UCCS_V3=1", board=board))
                    for plain, record in (dirs, names):
                        self.assertNotIn("-hsm", plain)
                        self.assertIn("-hsm", record)
                        self.assertEqual(plain, record.replace("-hsm", ""))

    def test_the_event_record_is_named_only_where_it_is_linked(self):
        def name(*args):
            return os.path.basename(self._make("firmware-dir", *args).stdout.strip())
        # A tier without the engine is one image under either value.
        self.assertEqual(name(_BOARD, "CRYPTO=auto", "ALIAS_UCCS_V3=1"),
                         name(_BOARD, "CRYPTO=auto", "ALIAS_UCCS_V3=1", "HSM=1"))
        # An image without version 3 keeps the name it has.
        for hsm in ("HSM=0", "HSM=1"):
            self.assertEqual("soft", name("BOARD=mps2-an505", hsm))

    @unittest.skipUnless(shutil.which("go"), "no Go toolchain: platform-bake's block is tfwprov's")
    def test_the_bake_image_is_flashed_under_the_lock(self):
        # Review #1645 round 7: outside the lock platform-bake-flash runs
        # whole under it, so the image it programs is the one its own make
        # built for its SERIAL, never one another build for other inputs
        # wrote between the two. The programmer is wrapped in a check that
        # the image directory's lock is held by another process.
        args = (_BOARD, "ALIAS_UCCS_V3=1", "SERIAL=000102030405060708090a0b0c0d0e0f")
        p = self._make(*args, "--eval", "tfw-lock: ; @echo '$(ALIAS_V3_LOCK)'", "tfw-lock")
        lockfile = p.stdout.strip().splitlines()[-1]
        check = os.path.join(self.build, "lockcheck.py")
        with open(check, "w") as f:
            f.write("import fcntl, os, sys\n"
                    "os.makedirs(os.path.dirname(sys.argv[1]), exist_ok=True)\n"
                    "with open(sys.argv[1], 'a') as f:\n"
                    "    try:\n"
                    "        fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)\n"
                    "    except BlockingIOError:\n"
                    "        os.execvp(sys.argv[2], sys.argv[2:])\n"
                    "sys.exit('lockcheck: run outside the image lock')\n")
        held = sys.executable + " -B " + check + " " + lockfile + " "
        flashed = os.path.join(self.build, "flashed")
        p = self._make("platform-bake-flash", *args, "ARCH_FLASH=" + held + "touch " + flashed)
        self.assertNotIn("lockcheck", p.stdout + p.stderr)
        self.assertTrue(os.path.exists(flashed), flashed)
        # Review #1659 round 13: the generated block and the bake objects
        # asked for by name are built under the same lock, so a competing
        # make of block.c for another SERIAL cannot replace the source
        # between a locked bake's generation and its compile. The block's
        # HEX-to-bytes step is wrapped in the same check.
        other = (_BOARD, "ALIAS_UCCS_V3=1", "SERIAL=f0e0d0c0b0a090807060504030201000")
        gen = self._make(*other, "--eval", "tfw-gen: ; @echo '$(PLATBAKE_GEN)'",
                         "tfw-gen").stdout.strip().splitlines()[-1]
        for goal in ("block.c", "block.o"):
            with self.subTest(goal=goal):
                os.remove(os.path.join(gen, "block.c"))
                p = self._make(os.path.join(gen, goal), *other,
                               "PLATBAKE_HEX2BIN=" + held + "objcopy")
                self.assertNotIn("lockcheck", p.stdout + p.stderr)
                with open(os.path.join(gen, "block.c")) as f:
                    self.assertIn("0xf0,", f.read())

    def test_the_manifest_carries_the_builds_version(self):
        # Review #1645 round 7: the manifest's version is the VERSION the
        # build used, the command line's when it names one, not the VERSION
        # file read again; under version 3 it is checked against the version
        # the id header carries, and a header that disagrees is refused.
        for v3 in ("0", "1"):
            manifest = self._release("ALIAS_UCCS_V3=" + v3) + ".json"
            with self.subTest(v3=v3):
                self._make("provenance-one", _BOARD, "ALIAS_UCCS_V3=" + v3,
                           "VERSION=9.9.9-test", "SOURCE_COMMIT=" + "1" * 40)
                with open(manifest) as f:
                    self.assertEqual("9.9.9-test", json.load(f)["version"])
                os.unlink(manifest)
        other = os.path.join(self.build, "other_version.py")
        with open(other, "w") as f:
            f.write("print('0.0.1')\n")
        p = self._make("provenance-one", _BOARD, "ALIAS_UCCS_V3=1", "VERSION=9.9.9-test",
                       "ID_HEADER_VERSION=" + sys.executable + " -B " + other,
                       "SOURCE_COMMIT=" + "1" * 40, ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertIn("carries version 0.0.1, not VERSION 9.9.9-test", p.stdout + p.stderr)
        self.assertFalse(os.path.exists(manifest), manifest)

    def test_size_check_refuses_a_failed_reading(self):
        # Review #1645 round 7: each reading is checked on its own and a
        # size tool that fails fails it, so a missing RAM reading beside the
        # flash's digits is refused, and flash programs nothing.
        flashed = os.path.join(self.build, "flashed")
        for v3 in ("0", "1"):
            for ram in ("false", "sh -c 'echo 5; exit 1'"):
                for goal in ("size-check", "flash"):
                    with self.subTest(v3=v3, ram=ram, goal=goal):
                        p = self._make(goal, _BOARD, "ALIAS_UCCS_V3=" + v3,
                                       "ARCH_RAM_USED=" + ram, "ARCH_FLASH=touch " + flashed,
                                       ok=False)
                        self.assertNotEqual(0, p.returncode)
                        self.assertIn("size-check: cannot measure the RAM", p.stdout + p.stderr)
                        self.assertFalse(os.path.exists(flashed))
        p = self._make("size-check", _BOARD, "ARCH_SIZE=false", ok=False)
        self.assertIn("size-check: cannot measure the flash", p.stdout + p.stderr)
        self._make("size-check", _BOARD)

    def test_size_readings_refuse_a_malformed_output(self):
        # Review #1661: a size tool that exits 0 but prints a blank output,
        # a header alone or a row that is not numbers is refused by
        # size-check and by provenance-one, never recorded as 0 or as an
        # empty sum; a well-formed output is summed as before.
        berkeley_hdr = "   text\t   data\t    bss\t    dec\t    hex\tfilename"
        good_flash = berkeley_hdr + "\n    100\t     20\t      3\t    123\t     7b\tx.elf"
        sysv_hdr = "x.elf  :\nsection   size      addr"
        good_ram = (sysv_hdr + "\n.data       20   8388864\n.text      100         0"
                    "\n.bss         3   8388884\nTotal      123\n\n")
        fake = os.path.join(self.build, "fake-size")
        manifest = self._release("ALIAS_UCCS_V3=0") + ".json"

        def tool(flash, ram):
            with open(fake, "w") as f:
                f.write("#!/bin/sh\ncase \"$1\" in -A) cat <<'EOF'\n%s\nEOF\n;; "
                        "*) cat <<'EOF'\n%s\nEOF\n;; esac\n" % (ram, flash))
            os.chmod(fake, 0o755)

        cases = []
        for what in ("blank", "header alone", "words for numbers"):
            cases.append(("flash", what, {"blank": "", "header alone": berkeley_hdr,
                                          "words for numbers": berkeley_hdr
                                          + "\n    abc\t     20\t      3\t    123\t     7b\tx.elf"}[what],
                          good_ram))
            cases.append(("RAM", what, good_flash,
                          {"blank": "", "header alone": sysv_hdr + "\nTotal      0\n",
                           "words for numbers": sysv_hdr
                           + "\n.data       ab   8388864\nTotal      123\n"}[what]))
        # Review #1659 round 12: a table missing a row its Total counts.
        cases.append(("RAM", "a row short of its Total", good_flash,
                      sysv_hdr + "\n.data       20   8388864\n.bss         3   8388884"
                      "\nTotal      123\n"))
        # Review #1667: a row after the Total, which the Total does not count.
        cases.append(("RAM", "a row after its Total", good_flash,
                      good_ram.rstrip("\n") + "\n.noinit      5   8388900\n\n"))
        for kind, what, flash, ram in cases:
            tool(flash, ram)
            with self.subTest(kind=kind, output=what):
                p = self._make("size-check", _BOARD, "ARCH_SIZE=" + fake, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn("size-check: cannot measure the " + kind, p.stdout + p.stderr)
                if os.path.exists(manifest):
                    os.unlink(manifest)
                # provenance-one runs size-check first and reads with the
                # same parsers, so it records no manifest.
                p = self._make("provenance-one", _BOARD, "ARCH_SIZE=" + fake,
                               "SOURCE_COMMIT=" + "1" * 40, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertFalse(os.path.exists(manifest), manifest)
        tool(good_flash, good_ram)
        self._make("provenance-one", _BOARD, "ARCH_SIZE=" + fake, "SOURCE_COMMIT=" + "1" * 40)
        with open(manifest) as f:
            got = json.load(f)
        self.assertEqual((120, 23), (got["flash_bytes"], got["ram_bytes"]))

    def test_a_failed_provenance_run_keeps_the_pair_it_found(self):
        # Review #1661: provenance-one stages the .bin and the manifest and
        # renames both only when every reading succeeded, so a RAM reading
        # that fails after size-check's (the second one) leaves the old
        # pair as it was, and no staged file behind.
        counter = os.path.join(self.build, "ram-readings")
        ram = ("sh -c 'if [ -e %s ]; then exit 1; fi; : > %s; echo 5'" % (counter, counter))
        for v3 in ("0", "1"):
            rel = self._release("ALIAS_UCCS_V3=" + v3)
            with self.subTest(v3=v3):
                self._make("provenance-one", _BOARD, "ALIAS_UCCS_V3=" + v3,
                           "SOURCE_COMMIT=" + "1" * 40)
                for ext, old in ((".bin", b"old image\n"), (".json", b'{"old": 1}\n')):
                    with open(rel + ext, "wb") as f:
                        f.write(old)
                if os.path.exists(counter):
                    os.unlink(counter)
                p = self._make("provenance-one", _BOARD, "ALIAS_UCCS_V3=" + v3,
                               "SOURCE_COMMIT=" + "1" * 40, "ARCH_RAM_USED=" + ram, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertTrue(os.path.exists(counter), "size-check never read the RAM")
                self.assertIn("provenance: cannot measure", p.stdout + p.stderr)
                for ext, old in ((".bin", b"old image\n"), (".json", b'{"old": 1}\n')):
                    with open(rel + ext, "rb") as f:
                        self.assertEqual(old, f.read(), ext)
                d, base = os.path.split(rel)
                self.assertEqual(sorted([base + ".bin", base + ".json"]),
                                 sorted(n for n in os.listdir(d) if n.startswith(base + ".")))

    def _shim(self, name, body):
        # A command of that name first on PATH, the real one reachable as
        # $REAL: the test's way to make one reading fail.
        d = os.path.join(self.build, "shim")
        os.makedirs(d, exist_ok=True)
        path = os.path.join(d, name)
        with open(path, "w") as f:
            f.write("#!/bin/sh\nREAL=%s\n%s\n" % (shutil.which(name), body))
        os.chmod(path, 0o755)
        return {"PATH": d + os.pathsep + os.environ["PATH"]}

    def _old_pair(self, rel):
        for ext, old in ((".bin", b"old image\n"), (".json", b'{"old": 1}\n')):
            with open(rel + ext, "wb") as f:
                f.write(old)

    def _staged(self, rel):
        d, base = os.path.split(rel)
        return sorted(n for n in os.listdir(d)
                      if n.startswith(base + ".") and n not in (base + ".bin", base + ".json"))

    # FW_HEX_FLAGS that add a payload inside the slot.
    _PAYLOAD = ("-O ihex -R .eeprom --add-section .tfwx=%s "
                "--set-section-flags .tfwx=alloc,load,contents "
                "--change-section-address .tfwx=0xff00")

    def test_the_hex_rules_own_flags_publish(self):
        # Review #1705: FW_HEX_FLAGS set for the HEX alone is what converted
        # it; provenance-one takes the pair, though the variable reads
        # otherwise in its own recipe, and the image is the one built.
        data = os.path.join(self.build, "extra.bin")
        with open(data, "w") as f:
            f.write("target-specific payload")
        for v3 in ("0", "1"):
            with self.subTest(v3=v3):
                v = "ALIAS_UCCS_V3=" + v3
                rel = self._release(v)
                self._make("provenance-one", _BOARD, v, "SOURCE_COMMIT=" + "1" * 40, "--eval",
                           "%.hex: FW_HEX_FLAGS = " + self._PAYLOAD % data)
                with open(rel + ".bin", "rb") as f:
                    self.assertIn(b"target-specific payload", f.read())

    def test_provenance_never_writes_a_dumped_section_again(self):
        # Review #1705: --dump-section's file is the conversion's output; one
        # changed since the build is left as it is, and still publishes.
        dump = os.path.join(self.build, "text.bin")
        for v3 in ("0", "1"):
            with self.subTest(v3=v3):
                args = (_BOARD, "ALIAS_UCCS_V3=" + v3, "SOURCE_COMMIT=" + "1" * 40,
                        "FW_HEX_FLAGS=-O ihex -R .eeprom --dump-section .text=" + dump)
                rel = self._release("ALIAS_UCCS_V3=" + v3)
                self._make("firmware", *args)
                self.assertTrue(os.path.getsize(dump), "the conversion dumped nothing")
                with open(dump, "w") as f:
                    f.write("signed since")
                self._make("provenance-one", *args)
                with open(dump) as f:
                    self.assertEqual("signed since", f.read())
                self.assertTrue(os.path.exists(rel + ".json"))

    def test_another_builds_elf_or_hex_publishes_nothing_until_rebuilt(self):
        # Review #1705: another build's ELF that converts to the same HEX, or
        # its HEX, is not the recorded pair, whatever the files' times say.
        # The refusal removes the record, so the next make converts the ELF
        # that is there and publishes that pair.
        args = (_BOARD, "ALIAS_UCCS_V3=0", "SOURCE_COMMIT=" + "1" * 40)
        rel = self._release("ALIAS_UCCS_V3=0")
        d = self._make("firmware-dir", *args).stdout.strip()
        elf, hex_ = (os.path.join(d, "trusted-firmware" + e) for e in (".elf", ".hex"))
        for path, extra in ((elf, b"\0"), (hex_, b"\n")):
            with self.subTest(path=os.path.basename(path)):
                self._make("firmware", *args)
                st = os.stat(path)
                with open(path, "ab") as f:
                    f.write(extra)
                os.utime(path, ns=(st.st_atime_ns, st.st_mtime_ns))
                p = self._make("provenance-one", *args, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn("are not one build's image", p.stdout + p.stderr)
                self.assertFalse(os.path.exists(rel + ".json"))
                self._make("provenance-one", *args)
                with open(rel + ".json") as f:
                    got = json.load(f)
                for name, field in ((elf, "elf_sha256"), (hex_, "hex_sha256")):
                    with open(name, "rb") as f:
                        self.assertEqual(hashlib.sha256(f.read()).hexdigest(), got[field])
                os.remove(rel + ".json")
        self.assertEqual([], [n for n in os.listdir(d) if n.startswith("trusted-firmware.hex.")])

    def test_a_failed_or_malformed_digest_publishes_nothing(self):
        # Review #1661 round 9: a digest reading that fails, or gives
        # anything but 64 hex digits, fails the run before anything is
        # renamed, so no manifest is published with an empty or a wrong
        # digest field and the old pair stays as it was.
        sha = self._shim("sha256sum", 'case "$*" in *trusted-firmware.elf*)\n'
                         '  [ "$TFW_TEST_SHA" = fail ] && exit 1\n'
                         '  echo "abc  $1"; exit 0;;\nesac\nexec "$REAL" "$@"')
        cases = (("fail", [], "provenance: cannot hash"),
                 ("short", [], "provenance: elf_sha256 is not a SHA-256 digest"),
                 ("", ["FWHASH=echo nothex 10"],
                  "provenance: fwhash_sha256 is not a SHA-256 digest"))
        for v3 in ("0", "1"):
            rel = self._release("ALIAS_UCCS_V3=" + v3)
            self._make("provenance-one", _BOARD, "ALIAS_UCCS_V3=" + v3,
                       "SOURCE_COMMIT=" + "1" * 40)
            for mode, args, want in cases:
                if args and v3 == "1":
                    continue  # version 3's reference refuses the digest first
                with self.subTest(v3=v3, mode=mode or args[0]):
                    self._old_pair(rel)
                    env = dict(sha, TFW_TEST_SHA=mode) if mode else None
                    p = self._make("provenance-one", _BOARD, "ALIAS_UCCS_V3=" + v3,
                                   "SOURCE_COMMIT=" + "1" * 40, *args, env=env, ok=False)
                    self.assertNotEqual(0, p.returncode)
                    self.assertIn(want, p.stdout + p.stderr)
                    for ext, old in ((".bin", b"old image\n"), (".json", b'{"old": 1}\n')):
                        with open(rel + ext, "rb") as f:
                            self.assertEqual(old, f.read(), ext)
                    self.assertEqual([], self._staged(rel))

    def test_a_failure_between_the_renames_leaves_no_manifest(self):
        # Review #1661 round 9: the old manifest is removed before the .bin
        # is replaced and the new one renamed last, so a run that fails
        # between the renames leaves the new .bin with no manifest, never
        # beside the old build's.
        rel = self._release("ALIAS_UCCS_V3=1")
        self._make("provenance-one", _BOARD, "ALIAS_UCCS_V3=1", "SOURCE_COMMIT=" + "1" * 40)
        self._old_pair(rel)
        env = dict(self._shim("mv", 'for a; do last=$a; done\n'
                              '[ "$last" = "$TFW_TEST_FAIL_MV" ] && exit 1\nexec "$REAL" "$@"'),
                   TFW_TEST_FAIL_MV=rel + ".json")
        p = self._make("provenance-one", _BOARD, "ALIAS_UCCS_V3=1",
                       "SOURCE_COMMIT=" + "1" * 40, env=env, ok=False)
        self.assertNotEqual(0, p.returncode)
        with open(rel + ".bin", "rb") as f:
            self.assertNotEqual(b"old image\n", f.read(), "the new .bin was not renamed")
        self.assertFalse(os.path.exists(rel + ".json"), "the old manifest beside a new .bin")
        self.assertEqual([], self._staged(rel))

    def test_the_publication_renames_under_the_release_names_lock(self):
        # Review #1661 round 9: two builds of one release name publish one
        # after the other: each rename of the pair runs while the run holds
        # the release name's lock (a second taker cannot get it), the .bin
        # first and the manifest last.
        rel = self._release("ALIAS_UCCS_V3=0")
        self._make("provenance-one", _BOARD, "ALIAS_UCCS_V3=0", "SOURCE_COMMIT=" + "1" * 40)
        d, base = os.path.split(rel)
        log = os.path.join(self.build, "renames")
        probe = ("import fcntl, sys\nf = open(sys.argv[1], 'a')\ntry:\n"
                 "    fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)\n"
                 "except BlockingIOError:\n    sys.exit(0)\nsys.exit(1)\n")
        with open(os.path.join(self.build, "probe.py"), "w") as f:
            f.write(probe)
        env = dict(self._shim("mv", 'for a; do last=$a; done\n'
                              'case "$last" in "$TFW_TEST_REL".bin|"$TFW_TEST_REL".json)\n'
                              '  python3 -B "$TFW_TEST_PROBE" "$TFW_TEST_LOCK" || '
                              'echo unlocked >> "$TFW_TEST_LOG"\n'
                              '  echo "$last" >> "$TFW_TEST_LOG";;\nesac\nexec "$REAL" "$@"'),
                   TFW_TEST_REL=rel, TFW_TEST_LOG=log,
                   TFW_TEST_PROBE=os.path.join(self.build, "probe.py"),
                   TFW_TEST_LOCK=os.path.join(d, "." + base + ".lock"))
        self._make("provenance-one", _BOARD, "ALIAS_UCCS_V3=0", "SOURCE_COMMIT=" + "1" * 40,
                   env=env)
        with open(log) as f:
            self.assertEqual([rel + ".bin", rel + ".json"], f.read().splitlines())
        self.assertEqual([], self._staged(rel))

    def test_a_republished_file_keeps_its_mode(self):
        # Review #1661 round 9: a new .bin or manifest gets 0666 less the
        # umask; a replaced one keeps its permission bits.
        rel = self._release("ALIAS_UCCS_V3=0")
        old = os.umask(0o027)
        try:
            self._make("provenance-one", _BOARD, "ALIAS_UCCS_V3=0", "SOURCE_COMMIT=" + "1" * 40)
            for ext in (".bin", ".json"):
                self.assertEqual(0o640, stat.S_IMODE(os.stat(rel + ext).st_mode), ext)
            os.chmod(rel + ".bin", 0o600)
            os.chmod(rel + ".json", 0o604)
            self._make("provenance-one", _BOARD, "ALIAS_UCCS_V3=0", "SOURCE_COMMIT=" + "1" * 40)
        finally:
            os.umask(old)
        self.assertEqual(0o600, stat.S_IMODE(os.stat(rel + ".bin").st_mode))
        self.assertEqual(0o604, stat.S_IMODE(os.stat(rel + ".json").st_mode))

    def _fwhash_shim(self):
        # The real fwhash.py, run through a wrapper that, as TFW_TEST_IMG
        # says, empties or alters the image it wrote after reporting it, or,
        # for a signing step's own copy, publishes another build's .bin at
        # TFW_TEST_REL first: the make argument that selects it.
        path = os.path.join(self.build, "fwhash_shim.py")
        with open(path, "w") as f:
            f.write(
                "import os, subprocess, sys\n"
                "r = subprocess.run([sys.executable, '-B', %r] + sys.argv[1:],\n"
                "                   capture_output=True, text=True)\n"
                "sys.stderr.write(r.stderr)\n"
                "if r.returncode:\n    sys.exit(r.returncode)\n"
                "mode = os.environ.get('TFW_TEST_IMG', '')\n"
                "if '--write-image' in sys.argv:\n"
                "    p = sys.argv[sys.argv.index('--write-image') + 1]\n"
                "    data = open(p, 'rb').read()\n"
                "    if mode == 'empty':\n        data = b''\n"
                "    elif mode == 'short':\n        data = data[:-1]\n"
                "    elif mode == 'flip':\n        data = bytes([data[0] ^ 1]) + data[1:]\n"
                "    open(p, 'wb').write(data)\n"
                "sys.stdout.write(r.stdout)\n" % os.path.join(_REPO, "scripts", "fwhash.py"))
        return "FWHASH=python3 -B " + path

    def test_an_image_that_disagrees_with_its_reported_fields_publishes_nothing(self):
        # Review #1659: the image the measurement tool wrote is held to the
        # length and the digest it printed, so a tool that reports good
        # fields over an empty, a partial or an altered file fails the run
        # and the old pair stays.
        fw = self._fwhash_shim()
        cases = (("empty", "bytes, not the"), ("short", "bytes, not the"),
                 ("flip", "hashes to"))
        for v3 in ("0", "1"):
            rel = self._release("ALIAS_UCCS_V3=" + v3)
            args = ("provenance-one", _BOARD, "ALIAS_UCCS_V3=" + v3, "SOURCE_COMMIT=" + "1" * 40, fw)
            self._make(*args)
            for mode, want in cases:
                with self.subTest(v3=v3, mode=mode):
                    self._old_pair(rel)
                    p = self._make(*args, env={"TFW_TEST_IMG": mode}, ok=False)
                    self.assertNotEqual(0, p.returncode)
                    self.assertIn("provenance: the image fwhash.py wrote", p.stdout + p.stderr)
                    self.assertIn(want, p.stdout + p.stderr)
                    for ext, old in ((".bin", b"old image\n"), (".json", b'{"old": 1}\n')):
                        with open(rel + ext, "rb") as f:
                            self.assertEqual(old, f.read(), ext)
                    self.assertEqual([], self._staged(rel))

    def test_a_release_path_that_is_not_a_regular_file_publishes_nothing(self):
        # Review #1659: a directory, or a symbolic link, at the .bin's or the
        # manifest's path fails the run before the old manifest is removed;
        # nothing is moved into the directory.
        rel = self._release("ALIAS_UCCS_V3=0")
        args = ("provenance-one", _BOARD, "ALIAS_UCCS_V3=0", "SOURCE_COMMIT=" + "1" * 40)
        self._make(*args)
        target = os.path.join(self.build, "elsewhere")
        os.makedirs(target)
        for ext, kind in ((".bin", "dir"), (".bin", "link"), (".json", "dir")):
            with self.subTest(ext=ext, kind=kind):
                self._old_pair(rel)
                os.remove(rel + ext)
                if kind == "dir":
                    os.makedirs(rel + ext)
                else:
                    os.symlink(target, rel + ext)
                p = self._make(*args, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn("is not a regular file", p.stdout + p.stderr)
                self.assertEqual([], os.listdir(rel + ext))
                other = ".json" if ext == ".bin" else ".bin"
                self.assertTrue(os.path.isfile(rel + other), "the old " + other + " was removed")
                self.assertEqual([], self._staged(rel))
                if kind == "dir":
                    os.rmdir(rel + ext)
                else:
                    os.remove(rel + ext)

    def test_an_empty_image_publishes_nothing(self):
        # Review #1659: a measurement tool that reports a self-consistent
        # empty image (length 0, the SHA-256 of no bytes) and writes nothing
        # fails the run: tfw-boot refuses an empty image, so no manifest
        # names one, and the old pair stays.
        empty = hashlib.sha256(b"").hexdigest()
        for v3 in ("0", "1"):
            with self.subTest(v3=v3):
                rel = self._release("ALIAS_UCCS_V3=" + v3)
                args = ("provenance-one", _BOARD, "ALIAS_UCCS_V3=" + v3,
                        "SOURCE_COMMIT=" + "1" * 40)
                self._make(*args)
                self._old_pair(rel)
                p = self._make(*args, "FWHASH=echo %s 0" % empty, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn("provenance: fwhash.py measured an empty image", p.stdout + p.stderr)
                for ext, old in ((".bin", b"old image\n"), (".json", b'{"old": 1}\n')):
                    with open(rel + ext, "rb") as f:
                        self.assertEqual(old, f.read(), ext)
                self.assertEqual([], self._staged(rel))

    def test_a_colon_in_the_release_directory_publishes_there(self):
        # Review #1659: with REL_DIR=<dir>:nightly the permission step sets
        # the staged files' modes, never the mode of <dir>, and the pair is
        # published in the directory named, with the umask's mode.
        base = os.path.join(self.build, "srv")
        os.makedirs(base)
        os.chmod(base, 0o700)
        rel_dir = base + ":nightly"
        for v3 in ("0", "1"):
            with self.subTest(v3=v3):
                rel = os.path.join(rel_dir, os.path.basename(self._release("ALIAS_UCCS_V3=" + v3)))
                self._make("provenance-one", _BOARD, "ALIAS_UCCS_V3=" + v3,
                           "SOURCE_COMMIT=" + "1" * 40, "REL_DIR=" + rel_dir)
                self.assertEqual(0o700, stat.S_IMODE(os.stat(base).st_mode))
                umask = os.umask(0)
                os.umask(umask)
                for ext in (".bin", ".json"):
                    self.assertEqual(0o666 & ~umask, stat.S_IMODE(os.stat(rel + ext).st_mode), ext)
                with open(rel + ".json") as f:
                    manifest = json.load(f)
                with open(rel + ".bin", "rb") as f:
                    self.assertEqual(manifest["fwhash_sha256"], hashlib.sha256(f.read()).hexdigest())
                self.assertEqual([], self._staged(rel))

    def test_signing_refuses_a_bin_another_build_published(self):
        # Review #1659: a build with another BUILD_DIR that publishes the
        # same release name between this build's provenance-one and its
        # signing step fails the step, which writes no signing bytes for the
        # other build's image; with no such publication it signs. Round 13:
        # so does a version 1 or 2 build with other flags that replaces the
        # HEX itself and publishes its image: the step compares the .bin with
        # the bytes this run's provenance-one published, never with an image
        # read again from the HEX. The swap runs where the signing tool is
        # compiled, after provenance-one and before the step's comparison.
        other = b"other build\n"
        rec = bytes([len(other), 0, 0, 0]) + other
        other_hex = ":%s%02X\n:00000001FF\n" % (rec.hex().upper(), (-sum(rec)) & 0xFF)
        cc = os.path.join(self.build, "swap-cc")
        with open(cc, "w") as f:
            f.write("#!/bin/sh\n"
                    "case \"$TFW_TEST_SWAP\" in *hex*) printf '%s' \"$TFW_TEST_HEXTEXT\" > \"$TFW_TEST_HEX\";; esac\n"
                    "case \"$TFW_TEST_SWAP\" in ?*) printf 'other build\\n' > \"$TFW_TEST_REL.bin\";; esac\n"
                    "exec cc \"$@\"\n")
        os.chmod(cc, 0o755)
        tools = os.path.join(self.build, "tools")
        for v3 in ("0", "1"):
            v = "ALIAS_UCCS_V3=" + v3
            rel = self._release(v)
            hex_path = os.path.join(self._make("firmware-dir", _BOARD, v).stdout.strip(),
                                    "trusted-firmware.hex")
            for goal, ext in (("suit-tbs", ".suit-tbs"), ("image-tbs", ".tbs")):
                for swap in ("bin", "bin+hex"):
                    with self.subTest(v3=v3, goal=goal, swap=swap):
                        args = (goal, _BOARD, v, "IMAGE_VERSION=1", "SOURCE_COMMIT=" + "1" * 40,
                                "HOST_CC=" + cc)
                        for p in (rel + ext, hex_path):
                            if os.path.exists(p):
                                os.remove(p)
                        shutil.rmtree(tools, ignore_errors=True)
                        p = self._make(*args, ok=False, env={
                            "TFW_TEST_SWAP": swap, "TFW_TEST_REL": rel, "TFW_TEST_HEX": hex_path,
                            "TFW_TEST_HEXTEXT": other_hex})
                        self.assertNotEqual(0, p.returncode)
                        self.assertIn("is not this build's image", p.stdout + p.stderr)
                        self.assertFalse(os.path.exists(rel + ext), "signing bytes were written")
                        self.assertEqual([], self._leftovers(os.path.dirname(hex_path), rel))
                        os.remove(hex_path)
                        self._make(*args)
                        with open(rel + ".bin", "rb") as f:
                            digest = hashlib.sha256(f.read()).digest()
                        with open(rel + (ext if ext == ".tbs" else ".suit-manifest"), "rb") as f:
                            self.assertIn(digest, f.read())

    def test_both_signing_steps_sign_in_one_make(self):
        # Review #1659 round 14: provenance-one runs once in a make, and both
        # steps sign its publication. A step that fails leaves nothing behind.
        for v3 in ("0", "1"):
            v = "ALIAS_UCCS_V3=" + v3
            with self.subTest(v3=v3):
                rel = self._release(v)
                fw = self._make("firmware-dir", _BOARD, v).stdout.strip()
                for ext in (".suit-tbs", ".tbs"):
                    if os.path.exists(rel + ext):
                        os.remove(rel + ext)
                self._make("suit-tbs", "image-tbs", _BOARD, v, "IMAGE_VERSION=1",
                           "SOURCE_COMMIT=" + "1" * 40)
                with open(rel + ".bin", "rb") as f:
                    digest = hashlib.sha256(f.read()).digest()
                for out in (".suit-manifest", ".tbs"):
                    with open(rel + out, "rb") as f:
                        self.assertIn(digest, f.read(), out)
                self.assertEqual([], self._leftovers(fw, rel))
                p = self._make("suit-tbs", "image-tbs", _BOARD, v, "SOURCE_COMMIT=" + "1" * 40,
                               ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertEqual([], self._leftovers(fw, rel))

    def test_provenance_one_asked_for_first_keeps_the_signing_image(self):
        # Review #1669: provenance-one named as a goal before a signing step
        # runs first, as a goal of its own, and `make provenance-one
        # suit-tbs` signs the bytes it published.
        for v3 in ("0", "1"):
            v = "ALIAS_UCCS_V3=" + v3
            with self.subTest(v3=v3):
                rel = self._release(v)
                fw = self._make("firmware-dir", _BOARD, v).stdout.strip()
                if os.path.exists(rel + ".suit-manifest"):
                    os.remove(rel + ".suit-manifest")
                self._make("provenance-one", "suit-tbs", _BOARD, v, "IMAGE_VERSION=1",
                           "SOURCE_COMMIT=" + "1" * 40)
                with open(rel + ".bin", "rb") as f:
                    digest = hashlib.sha256(f.read()).digest()
                with open(rel + ".suit-manifest", "rb") as f:
                    self.assertIn(digest, f.read())
                self.assertEqual([], self._leftovers(fw, rel))

    def test_provenance_one_and_a_signing_step_publish_once(self):
        # Review #1685: under ALIAS_UCCS_V3=1 the release goals asked for run
        # in one make under the lock, so `make provenance-one suit-tbs`
        # publishes once and the step signs that publication; one make each
        # ran provenance-one a second time for the step.
        log = os.path.join(self.build, "fwhash.log")
        shim = os.path.join(self.build, "fwhash_count.py")
        with open(shim, "w") as f:
            f.write("import os, subprocess, sys\n"
                    "if '--write-image' in sys.argv:\n"
                    "    open(%r, 'a').write('measured\\n')\n"
                    "sys.exit(subprocess.run([sys.executable, '-B', %r] + sys.argv[1:]).returncode)\n"
                    % (log, os.path.join(_REPO, "scripts", "fwhash.py")))
        for v3 in ("0", "1"):
            v = "ALIAS_UCCS_V3=" + v3
            with self.subTest(v3=v3):
                rel = self._release(v)
                fw = self._make("firmware-dir", _BOARD, v).stdout.strip()
                self._make("firmware", _BOARD, v)
                if os.path.exists(log):
                    os.remove(log)
                self._make("provenance-one", "suit-tbs", _BOARD, v, "IMAGE_VERSION=1",
                           "SOURCE_COMMIT=" + "1" * 40, "FWHASH=python3 -B " + shim)
                with open(log) as f:
                    self.assertEqual(1, len(f.read().splitlines()), "the image was published twice")
                with open(rel + ".bin", "rb") as f:
                    digest = hashlib.sha256(f.read()).digest()
                with open(rel + ".suit-manifest", "rb") as f:
                    self.assertIn(digest, f.read())
                self.assertEqual([], self._leftovers(fw, rel))

    def _leftovers(self, fw, rel):
        """A step's kept image (#1659 to #1686's *.sign-*) in the image
        directory, or a temporary file of provenance-one's beside the
        release files: none outlives a make, whatever its result."""
        names = glob.glob(os.path.join(fw, "*.sign-*"))
        for kind in ("bin", "json", "pub", "src", "stage"):
            names += glob.glob(rel + "." + kind + ".*")
        return names

    def test_a_failed_signing_step_leaves_the_other_its_image(self):
        # Review #1686: with `make -k suit-tbs image-tbs`, a failed compile of
        # suit-tbs's tool removed the image image-tbs signs. No step owns
        # anything another reads now: image-tbs signs provenance-one's
        # publication, and the failure leaves nothing behind.
        cc = os.path.join(self.build, "fail-cc")
        with open(cc, "w") as f:
            f.write("#!/bin/sh\n"
                    "case \"$*\" in *suit-emit*) echo 'no tool' >&2; exit 1;; esac\n"
                    "exec cc \"$@\"\n")
        os.chmod(cc, 0o755)
        for v3 in ("0", "1"):
            v = "ALIAS_UCCS_V3=" + v3
            with self.subTest(v3=v3):
                rel = self._release(v)
                fw = self._make("firmware-dir", _BOARD, v).stdout.strip()
                self._make("firmware", _BOARD, v)
                shutil.rmtree(os.path.join(self.build, "tools"), ignore_errors=True)
                if os.path.exists(rel + ".tbs"):
                    os.remove(rel + ".tbs")
                p = self._make("-k", "suit-tbs", "image-tbs", _BOARD, v, "IMAGE_VERSION=1",
                               "SOURCE_COMMIT=" + "1" * 40, "HOST_CC=" + cc, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn("no tool", p.stderr)
                with open(rel + ".bin", "rb") as f:
                    digest = hashlib.sha256(f.read()).digest()
                with open(rel + ".tbs", "rb") as f:
                    self.assertIn(digest, f.read(), "image-tbs did not sign")
                self.assertEqual([], self._leftovers(fw, rel))

    def test_a_failure_after_provenance_one_leaves_nothing_behind(self):
        # Review #1686: a signing tool's compile, the second of two kept
        # copies, or image-seal-row's refusal failing after provenance-one
        # published left a kept image behind. Nothing is kept for a step now.
        cc = os.path.join(self.build, "fail-cc")
        with open(cc, "w") as f:
            f.write("#!/bin/sh\n"
                    "case \"$*\" in *suit-emit*|*image-seal*) echo 'no tool' >&2; exit 1;; esac\n"
                    "exec cc \"$@\"\n")
        os.chmod(cc, 0o755)
        for v3 in ("0", "1"):
            v = "ALIAS_UCCS_V3=" + v3
            rel = self._release(v)
            fw = self._make("firmware-dir", _BOARD, v).stdout.strip()
            self._make("firmware", _BOARD, v)
            for goals, extra, why in (
                    (("suit-tbs",), ["HOST_CC=" + cc], "no tool"),
                    (("image-tbs",), ["HOST_CC=" + cc], "no tool"),
                    (("suit-tbs", "image-tbs"), ["HOST_CC=" + cc], "no tool"),
                    (("suit-tbs", "image-tbs"), [], "IMAGE_VERSION"),
                    (("image-tbs",), ["IMAGE_SEAL_ROW="], "has no tfw-boot row")):
                with self.subTest(v3=v3, goals=goals, why=why):
                    shutil.rmtree(os.path.join(self.build, "tools"), ignore_errors=True)
                    if os.path.exists(rel + ".bin"):
                        os.remove(rel + ".bin")
                    version = [] if why == "IMAGE_VERSION" else ["IMAGE_VERSION=1"]
                    p = self._make("provenance-one", *goals, _BOARD, v, *version, *extra,
                                   "SOURCE_COMMIT=" + "1" * 40, ok=False)
                    self.assertNotEqual(0, p.returncode)
                    self.assertIn(why, p.stdout + p.stderr)
                    self.assertTrue(os.path.exists(rel + ".bin"), "provenance-one did not publish")
                    self.assertEqual([], self._leftovers(fw, rel))

    def test_a_step_signs_only_its_own_makes_publication(self):
        # Review #1686: the step signs the published .bin only while the
        # release name's publisher file, kept in the image's build directory
        # (review #1688), names this make and the .bin's
        # digest. Another make's publication of the same bytes (here the
        # signing tool's compile, after provenance-one, writes another make's
        # id with the .bin's digest) is refused, and a symbolic link at the
        # publisher file is replaced, never written through.
        victim = os.path.join(self.build, "victim")
        cc = os.path.join(self.build, "other-make-cc")
        with open(cc, "w") as f:
            f.write("#!/bin/sh\n"
                    "sum=$(sha256sum < \"$TFW_TEST_REL.bin\")\n"
                    "printf 'another-make %s\\n' \"${sum%% *}\" > \"$TFW_TEST_PUB\"\n"
                    "exec cc \"$@\"\n")
        os.chmod(cc, 0o755)
        for v3 in ("0", "1"):
            v = "ALIAS_UCCS_V3=" + v3
            with self.subTest(v3=v3):
                rel = self._release(v)
                fw = self._make("firmware-dir", _BOARD, v).stdout.strip()
                pub = os.path.join(fw, "." + os.path.basename(rel) + ".publisher")
                shutil.rmtree(os.path.join(self.build, "tools"), ignore_errors=True)
                if os.path.exists(rel + ".suit-tbs"):
                    os.remove(rel + ".suit-tbs")
                p = self._make("suit-tbs", _BOARD, v, "IMAGE_VERSION=1", "HOST_CC=" + cc,
                               "SOURCE_COMMIT=" + "1" * 40, ok=False,
                               env={"TFW_TEST_REL": rel, "TFW_TEST_PUB": pub})
                self.assertNotEqual(0, p.returncode)
                self.assertIn("is not this build's image", p.stdout + p.stderr)
                self.assertFalse(os.path.exists(rel + ".suit-tbs"))
                with open(victim, "wb") as f:
                    f.write(b"not the publisher")
                os.remove(pub)
                os.symlink(victim, pub)
                self._make("suit-tbs", _BOARD, v, "IMAGE_VERSION=1", "SOURCE_COMMIT=" + "1" * 40)
                with open(victim, "rb") as f:
                    self.assertEqual(b"not the publisher", f.read())
                self.assertFalse(os.path.islink(pub))

    def test_a_release_directory_writer_cannot_reset_the_expected_digest(self):
        # Review #1688: the digest a signing step expects sat in REL_DIR
        # beside the .bin, so a writer of REL_DIR alone (here the signing
        # tool's compile, after provenance-one) could replace the .bin and
        # rewrite every publisher file there with its make id and the new
        # digest. The expected digest is kept in the image's build
        # directory: the step refuses the replaced .bin.
        cc = os.path.join(self.build, "reldir-cc")
        with open(cc, "w") as f:
            f.write("#!/bin/sh\n"
                    "printf 'other build\\n' > \"$TFW_TEST_REL.bin\"\n"
                    "sum=$(sha256sum < \"$TFW_TEST_REL.bin\"); sum=${sum%% *}\n"
                    "for p in \"$(dirname \"$TFW_TEST_REL\")\"/.*.publisher; do\n"
                    "  [ -f \"$p\" ] || continue; id=$(cut -d ' ' -f 1 \"$p\")\n"
                    "  printf '%s %s\\n' \"$id\" \"$sum\" > \"$p\"\n"
                    "done\n"
                    "exec cc \"$@\"\n")
        os.chmod(cc, 0o755)
        for v3 in ("0", "1"):
            v = "ALIAS_UCCS_V3=" + v3
            with self.subTest(v3=v3):
                rel = self._release(v)
                shutil.rmtree(os.path.join(self.build, "tools"), ignore_errors=True)
                if os.path.exists(rel + ".suit-tbs"):
                    os.remove(rel + ".suit-tbs")
                p = self._make("suit-tbs", _BOARD, v, "IMAGE_VERSION=1", "HOST_CC=" + cc,
                               "SOURCE_COMMIT=" + "1" * 40, ok=False, env={"TFW_TEST_REL": rel})
                self.assertNotEqual(0, p.returncode)
                self.assertIn("is not this build's image", p.stdout + p.stderr)
                self.assertFalse(os.path.exists(rel + ".suit-tbs"), "the replaced .bin was signed")

    def test_release_goals_keep_their_order_under_j(self):
        # Review #1688: under -j the two signing steps, which depend only on
        # provenance-one and their tools, signed in the order their tools
        # finished building (here suit-emit's compile is the slower), and a
        # goal asked for before the release goals could still be running
        # when provenance-one published. Each runs in the order asked for.
        cc = os.path.join(self.build, "slow-cc")
        with open(cc, "w") as f:
            f.write("#!/bin/sh\ncase \"$*\" in *suit-emit*) sleep 3;; esac\nexec cc \"$@\"\n")
        os.chmod(cc, 0o755)
        mark = os.path.join(self.build, "before")
        for v3 in ("0", "1"):
            v = "ALIAS_UCCS_V3=" + v3
            with self.subTest(v3=v3):
                rel = self._release(v)
                self._make("firmware", _BOARD, v)
                shutil.rmtree(os.path.join(self.build, "tools"), ignore_errors=True)
                for path in (rel + ".suit-tbs", rel + ".tbs", mark):
                    if os.path.exists(path):
                        os.remove(path)
                self._make("-j4", "--eval", "tfw-before: ; @sleep 2; touch '%s'" % mark, "tfw-before",
                           "provenance-one", "suit-tbs", "image-tbs", _BOARD, v, "IMAGE_VERSION=1",
                           "SOURCE_COMMIT=" + "1" * 40, "HOST_CC=" + cc)
                t = {p: os.stat(p).st_mtime_ns for p in (mark, rel + ".json", rel + ".suit-tbs", rel + ".tbs")}
                self.assertLess(t[mark], t[rel + ".json"], "provenance-one published before the goal before it")
                self.assertLess(t[rel + ".suit-tbs"], t[rel + ".tbs"], "image-tbs signed before suit-tbs")

    def test_a_skipped_first_release_goal_fails_the_others(self):
        # Review #1688: only the first v3 release goal asked for has a
        # recipe; with `-o suit-tbs suit-tbs image-tbs` make took suit-tbs
        # as made, and image-tbs reported success without a .tbs. A goal
        # whose make did not run fails.
        v = "ALIAS_UCCS_V3=1"
        rel = self._release(v)
        if os.path.exists(rel + ".tbs"):
            os.remove(rel + ".tbs")
        p = self._make("-o", "suit-tbs", "suit-tbs", "image-tbs", _BOARD, v, "IMAGE_VERSION=1",
                       "SOURCE_COMMIT=" + "1" * 40, ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertIn("image-tbs: not made", p.stderr)
        self.assertFalse(os.path.exists(rel + ".tbs"))

    def test_a_publisher_that_cannot_be_removed_keeps_the_old_manifest(self):
        # Review #1688: `rm -f publisher manifest` with a directory at the
        # publisher path failed on it, removed the manifest anyway, and the
        # run stopped before the renames: the old .bin was left without its
        # manifest. The publisher is removed in a command of its own first.
        for v3 in ("0", "1"):
            v = "ALIAS_UCCS_V3=" + v3
            with self.subTest(v3=v3):
                rel = self._release(v)
                fw = self._make("firmware-dir", _BOARD, v).stdout.strip()
                self._make("firmware", _BOARD, v)
                name = "." + os.path.basename(rel) + ".publisher"
                pubs = [os.path.join(fw, name), os.path.join(os.path.dirname(rel), name)]
                for pub in pubs:
                    if os.path.lexists(pub):
                        os.remove(pub)
                    os.makedirs(os.path.join(pub, "inside"))
                self._old_pair(rel)
                p = self._make("provenance-one", _BOARD, v, "SOURCE_COMMIT=" + "1" * 40, ok=False)
                for pub in pubs:
                    shutil.rmtree(pub)
                self.assertNotEqual(0, p.returncode)
                with open(rel + ".json", "rb") as f:
                    self.assertEqual(b'{"old": 1}\n', f.read())
                with open(rel + ".bin", "rb") as f:
                    self.assertEqual(b"old image\n", f.read())

    def test_a_staging_allocation_that_fails_leaves_nothing(self):
        # Review #1688: provenance-one set its cleanup after four mktemp
        # calls, so one that failed left the earlier temporaries beside the
        # release. Its files are staged in one directory, whose removal is
        # set the moment it is made.
        for v3 in ("0", "1"):
            v = "ALIAS_UCCS_V3=" + v3
            with self.subTest(v3=v3):
                rel = self._release(v)
                fw = self._make("firmware-dir", _BOARD, v).stdout.strip()
                self._make("firmware", _BOARD, v)
                for kinds in ("pub|src", "stage"):
                    env = self._shim("mktemp", "for a; do case \"$a\" in %s) exit 1;; esac; done\n"
                                     "exec \"$REAL\" \"$@\"" % "|".join("*.%s.*" % k for k in kinds.split("|")))
                    self._make("provenance-one", _BOARD, v, "SOURCE_COMMIT=" + "1" * 40, ok=False, env=env)
                    self.assertEqual([], self._leftovers(fw, rel), kinds)

    def test_v3_release_goals_are_asked_for_together(self):
        # Review #1686: under ALIAS_UCCS_V3=1 the release goals run in one
        # locked make, so a goal asked for between two of them would run
        # after both: such a make is refused before anything runs, and the
        # goals keep the order they were asked for.
        rel = self._release("ALIAS_UCCS_V3=1")
        for ext in (".bin", ".suit-manifest"):
            if os.path.exists(rel + ext):
                os.remove(rel + ext)
        p = self._make("provenance-one", "firmware-dir", "suit-tbs", _BOARD, "ALIAS_UCCS_V3=1",
                       "IMAGE_VERSION=1", "SOURCE_COMMIT=" + "1" * 40, ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertIn('"provenance-one firmware-dir suit-tbs" has firmware-dir between them', p.stderr)
        self.assertFalse(os.path.exists(rel + ".bin"), "a release file was written")
        p = self._make("firmware-dir", "provenance-one", "suit-tbs", _BOARD, "ALIAS_UCCS_V3=1",
                       "IMAGE_VERSION=1", "SOURCE_COMMIT=" + "1" * 40)
        self.assertTrue(os.path.exists(rel + ".suit-manifest"))

    def test_v3_adds_no_release_goal(self):
        # Review #1686: the v3 release goals share one locked make without a
        # make target of their own that a command line could ask for.
        p = self._make("alias-v3-release-goals", _BOARD, "ALIAS_UCCS_V3=1", ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertIn("No rule to make target 'alias-v3-release-goals'", p.stderr)

    def test_coswid_ref_checks_its_inputs_on_every_run(self):
        # The reference is up to date; a measurement the generator refuses
        # (the all-zero digest) still fails the run and removes it.
        self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1")
        (d,) = self._v3_dirs()
        ref = os.path.join(d, "trusted-firmware.coswid")
        self.assertTrue(os.path.exists(ref))
        p = self._make("coswid-ref", _BOARD, "ALIAS_UCCS_V3=1",
                       "FWHASH=sh -c 'echo " + "00" * 32 + " 100' fwhash", ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertFalse(os.path.exists(ref), "a refused reference was left in place")

    def test_build_identity_separates_tag_ids(self):
        # The Ethernet and serial-only ATmega2560 images share board, tier,
        # application and version, and must not share a tag-id.
        ids = []
        for eth in ("ETH=1", "ETH=0"):
            h, _ = self._id_header(_BOARD, "ALIAS_UCCS_V3=1", eth)
            ids.append(ref_coswid.read_id_header(h)[0])
        self.assertNotEqual(ids[0], ids[1])

    def test_version_text_a_shell_or_comment_misreads_is_refused_first(self):
        # Review #1644 item 6: make refuses it while it parses, before any
        # recipe's shell or the generator runs, so nothing is built.
        for bad in ('1"2', "1*/2", "1$(id)2", "1\n2", "1 2", ""):
            with self.subTest(version=bad):
                p = self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1", "VERSION=" + bad,
                               ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn("VERSION ", p.stderr)
                self.assertEqual([], self._v3_dirs(), "a recipe ran on a refused version")

    def test_a_make_function_in_version_or_app_reference_is_not_run(self):
        # Review #1645 item 4 and #1650: VERSION and APP_EVIDENCE_REF from the
        # command line are taken as literal text before the first $(shell)
        # or export, then refused; the function in them never runs.
        app = "APP_DIR=" + os.path.join(_REPO, "test", "app", "example")
        for name, extra in (("VERSION", ()), ("APP_EVIDENCE_REF", (app,))):
            ran = os.path.join(self.build, "ran-" + name)
            with self.subTest(variable=name):
                p = self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1", *extra,
                               name + "=1$(shell touch " + ran + ")2", ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn(name + " ", p.stderr)
                self.assertFalse(os.path.exists(ran), name + "'s make function ran")
                self.assertEqual([], self._v3_dirs(), "a recipe ran on a refused " + name)
        p = self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1", app, "APP_EVIDENCE_REF=" + "ab" * 31,
                       ok=False)
        self.assertIn("APP_EVIDENCE_REF must be 64 hex digits", p.stderr)

    def test_a_make_function_from_the_environment_under_make_e_is_not_run(self):
        # Review #1655: under make -e the environment outranks a plain
        # assignment, so VERSION and APP_EVIDENCE_REF are pinned with
        # override; the function in the environment's value never runs.
        # VERSION from the environment is replaced by the file's, as without -e.
        with open(os.path.join(_REPO, "VERSION")) as f:
            version = f.read().strip()
        ran = os.path.join(self.build, "ran-VERSION")
        p = self._make("-e", "version", env={"VERSION": "1$(shell touch " + ran + ")2"})
        self.assertEqual(version, p.stdout.strip())
        self.assertFalse(os.path.exists(ran), "VERSION's make function ran under make -e")
        ran = os.path.join(self.build, "ran-APP_EVIDENCE_REF")
        p = self._make("-e", "firmware", _BOARD, "ALIAS_UCCS_V3=1",
                       "APP_DIR=" + os.path.join(_REPO, "test", "app", "example"),
                       env={"APP_EVIDENCE_REF": "1$(shell touch " + ran + ")2"}, ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertIn("APP_EVIDENCE_REF must be 64 hex digits", p.stderr)
        self.assertIn("it holds others", p.stderr)
        self.assertFalse(os.path.exists(ran), "APP_EVIDENCE_REF's make function ran under make -e")
        self.assertEqual([], self._v3_dirs(), "a recipe ran on a refused APP_EVIDENCE_REF")

    def test_a_longer_version_widens_the_heads_and_builds(self):
        # 60 characters: the claims set stays under 256 bytes, the extensions
        # [3] and SEQUENCE OF pass 255 and take the 82 form. 120: the claims
        # set itself passes 255 (ADR decision 4's uint16 length) and every
        # head takes the 82 form. The template compiles each (its asserts
        # hold each head to its length) and the reference carries the version.
        for extra, claims, ext in ((34, 1, 1), (94, 2, 2)):
            version = "0.5.1-rc.1+build.20261217." + "x" * extra
            with self.subTest(version=len(version)):
                before = set(self._v3_dirs())
                self._make("firmware", _BOARD, "ALIAS_UCCS_V3=1", "VERSION=" + version)
                (d,) = (set(self._v3_dirs()) - before) or self._v3_dirs()
                with open(self._layout(d), encoding="ascii") as f:
                    text = f.read()
                self.assertIn(f"#define TFW_ALIAS_V3_SW_VERSION_LEN {len(version)}u", text)
                self.assertIn("#define TFW_ALIAS_V3_FW_F_EXTS_TAG 2", text)
                self.assertIn(f"#define TFW_ALIAS_V3_FW_F_EVID_EXT {ext}", text)
                self.assertIn(f"#define TFW_ALIAS_V3_FW_F_CLAIMS {claims}", text)
                with open(os.path.join(d, "trusted-firmware.coswid"), "rb") as f:
                    self.assertIn(version.encode(), f.read())

    def test_an_image_with_the_event_record_builds_version_3(self):
        # HSM=1 keeps the security-event record, whose digest version 3
        # carries. The ATmega2560's RAM holds no HSM=1 image, so its objects
        # are built by name; the test below links the MPS2's.
        hsm = (_BOARD, "CRYPTO=soft", "MEASURE_SOFT_CSR=1", "HSM=1", "VERSION=0.5.1")
        example = "APP_DIR=" + os.path.join(_REPO, "test", "app", "example")
        for app in ((), (example,)):
            with self.subTest(app=bool(app)):
                d = self._make("firmware-dir", *hsm, "ALIAS_UCCS_V3=1", *app).stdout.strip()
                objs = [os.path.join(d, "src", *n) for n in (
                    ("caps", "alias_tmpl_v3.o"), ("caps", "uccs_v3.o"), ("caps", "alias.o"),
                    ("caps", "csr.o"), ("core", "hsm_digest.o"))]
                self._make(*hsm, "ALIAS_UCCS_V3=1", *app, *objs)
                with open(self._layout(d), encoding="ascii") as f:
                    self.assertEqual(
                        ref_coswid.layout_header("0.5.1", bool(app), has_hsm=True), f.read())
                # The objects hold link-time code, which gcc's own nm reads.
                syms = subprocess.run(["avr-gcc-nm", "-u", objs[0]], capture_output=True, text=True,
                                      check=True).stdout.split()
                self.assertIn("tfw_hsm_claims_dsd", syms, "the mint takes no record digest")
        # The sources each image links: one template, and the record's digest.
        for v3, tmpl, other in (("1", "v3", "v2"), ("0", "v2", "v3")):
            with self.subTest(ALIAS_UCCS_V3=v3):
                srcs = self._make(*hsm, "ALIAS_UCCS_V3=" + v3,
                                  "--eval", "tfw-srcs: ; @echo '$(FW_SRCS)'", "tfw-srcs").stdout.split()
                self.assertEqual(1, srcs.count(f"src/caps/alias_tmpl_{tmpl}.c"))
                self.assertEqual(1, srcs.count("src/core/hsm_digest.c"))
                self.assertNotIn(f"src/caps/alias_tmpl_{other}.c", srcs)
                self.assertNotIn("src/caps/alias_tmpl_v1.c", srcs)

    def test_the_mps2_image_with_the_event_record_links_version_3(self):
        _need(_ARM_TOOLS)
        example = "APP_DIR=" + os.path.join(_REPO, "test", "app", "example")
        for app in ((), (example,)):
            with self.subTest(app=bool(app)):
                args = ("BOARD=mps2-an505", "CRYPTO=soft", "ALIAS_UCCS_V3=1", "VERSION=0.5.1", *app)
                d = self._make("firmware-dir", *args).stdout.strip()
                self._make("firmware", *args)
                with open(self._layout(d), encoding="ascii") as f:
                    self.assertEqual(
                        ref_coswid.layout_header("0.5.1", bool(app), has_hsm=True), f.read())
                obj = os.path.join(d, "src", "caps", "alias_tmpl_v3.o")
                syms = subprocess.run(["arm-none-eabi-gcc-nm", "-u", obj], capture_output=True,
                                      text=True, check=True).stdout.split()
                self.assertIn("tfw_hsm_claims_dsd", syms, "the mint takes no record digest")
                tag_id, version = ref_coswid.read_id_header(self._header(d))
                self.assertEqual("0.5.1", version)
                with open(os.path.join(d, "trusted-firmware.elf"), "rb") as f:
                    self.assertIn(tag_id, f.read(), "the image does not carry its tag-id")
                with open(os.path.join(d, "trusted-firmware.coswid"), "rb") as f:
                    self.assertIn(tag_id, f.read())

    def test_a_version_the_template_cannot_carry_is_refused(self):
        # 256 characters pass the claims set's text string's 255; 31 put the
        # software root's [3] in another form than the element's.
        for version in ("v" * 256, "v" * 31):
            h, p = self._id_header(_BOARD, "ALIAS_UCCS_V3=1", "VERSION=" + version, ok=False)
            self.assertNotEqual(0, p.returncode, version)
            self.assertFalse(os.path.exists(h))
            self.assertEqual([], os.listdir(os.path.dirname(h)),
                             "a refused generator left a temporary file")
            for d in self._v3_dirs():
                self.assertFalse(os.path.exists(self._header(d)))

    def test_images_that_cannot_carry_v3_are_refused(self):
        p = self._make("coswid-ref", _BOARD, ok=False)
        self.assertNotEqual(0, p.returncode)
        self.assertIn("ALIAS_UCCS_V3=1", p.stdout + p.stderr)
        for args, why in ((("BOARD=esp32-qemu", "CRYPTO=none"), "no alias certificate builder"),
                          # Review #1644 item 7: refused while make parses, so
                          # no Cortex-M toolchain is needed to see it.
                          (("BOARD=nucleo-h563zi", "TZ=1"), "the TZ=1 split build"),
                          (("BOARD=atmega2560", "CRYPTO=soft"), "no alias certificate builder")):
            with self.subTest(args=args):
                p = self._make("-n", "firmware", "ALIAS_UCCS_V3=1", *args, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn(why, p.stderr)
        # Review #1645 round 7: the split images' entry points refuse it too,
        # without TZ=1, on a board and tier whose firmware carries version 3.
        tz = ("BOARD=mps2-an505", "CRYPTO=atecc608a", "I2C=1")
        self._make("-n", "firmware", "ALIAS_UCCS_V3=1", *tz)
        for goal in ("tz-firmware", "tz-size-check"):
            with self.subTest(goal=goal):
                p = self._make("-n", goal, "ALIAS_UCCS_V3=1", *tz, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn("tz-firmware: ALIAS_UCCS_V3=1: the TZ split build", p.stderr)
                # Without it the guard passes (the ELFs then need the
                # Cortex-M toolchain, which this host may not have).
                p = self._make("-n", goal, *tz, ok=False)
                self.assertNotIn("ALIAS_UCCS_V3", p.stdout + p.stderr)

    def test_the_secure_images_build_takes_the_boards_claims_set(self):
        # The board's default tier links no alias builder of its own: the
        # partition mints, so only the board's own firmware is refused there.
        board = "BOARD=stm32h573i-dk"
        for goal in ("tfm-secure", "tfm-secure-dev"):
            with self.subTest(goal=goal):
                self.assertIn(' --uccs-v3 "stm32h573i-dk" ',
                              self._make("-n", goal, "ALIAS_UCCS_V3=1", board).stdout)
                self.assertNotIn("--uccs-v3", self._make("-n", goal, board).stdout)
                # The script reads the image's version from the environment.
                say = self._make("-n", goal, "ALIAS_UCCS_V3=1", board, "VERSION=9.8.7",
                                 "--eval", "tfw-say: ; +@echo version=$$TFW_ALIAS_V3_VERSION",
                                 "--eval", goal + ": tfw-say")
                self.assertIn("version=9.8.7\n", say.stdout)
                p = self._make("-n", goal, "firmware", "ALIAS_UCCS_V3=1", board, ok=False)
                self.assertNotEqual(0, p.returncode)
                self.assertIn("no alias certificate builder", p.stderr)

    def _non_secure(self, goal, *args, work="work", out=None, ok=True):
        """make -n of the non-secure image's own build, as tfm-ns-bin runs it
        under the image directory's lock, with stand-in cross tools."""
        include, tools = os.path.join(self.build, "inc"), os.path.join(self.build, "tools")
        if not os.path.isdir(tools):
            os.makedirs(os.path.join(include, "psa"))
            open(os.path.join(include, "psa", "client.h"), "w").close()
            os.makedirs(tools)
            for tool in ("gcc", "objcopy", "size"):
                os.symlink("/bin/true", os.path.join(tools, "arm-none-eabi-" + tool))
        work = os.path.join(self.build, work)
        out = os.path.join(work, out or "tfw-ns")
        args = ("BOARD=mps2-an505", "TFM_NS=1", "TFM_NS_INCLUDE=" + include, "TFM_NS_CODE_START=0x00100000",
                "TFM_NS_CODE_SIZE=0x00080000", "TFM_NS_DATA_START=0x28100000", "TFM_NS_DATA_SIZE=0x00040000",
                "TFM_WORK=" + work, "TFM_NS_OUT=" + out,
                "TFM_NS_LIBS=%s/veneers.o %s/api.o" % (work, out), *args)
        env = {"PATH": tools + os.pathsep + os.environ["PATH"]}
        target = self._make("tfm-ns-target", *args, env=env).stdout.strip()
        env["TFW_ALIAS_V3_LOCKED"] = os.path.join(os.path.dirname(target), "build.lock")
        return self._make("-n", goal, *args, ok=ok, env=env), target

    def test_the_non_secure_image_gets_an_id_header_and_mints_nothing(self):
        p, target = self._non_secure("firmware", "ALIAS_UCCS_V3=1")
        self.assertIn(self._header(os.path.dirname(target)), p.stdout)
        self.assertNotIn("alias_tmpl_v3", p.stdout)
        self.assertNotIn("TFW_ALIAS_TMPL_HEADER", p.stdout)
        # Its reference is the signed image's, which this build does not see.
        self.assertNotIn("--from-header", p.stdout)
        p, _ = self._non_secure("coswid-ref", "ALIAS_UCCS_V3=1")
        self.assertIn("run make tfm-ns-image", p.stdout)
        self.assertNotIn("--from-header", p.stdout)

    def test_the_non_secure_images_identity_names_no_work_directory(self):
        show = ("ALIAS_UCCS_V3=1", "--eval", "tfw-id: ; $(info $(ALIAS_V3_IDENTITY))", )
        texts = [self._non_secure("tfw-id", *show, work=w, out=o)[0].stdout
                 for w, o in (("work", None), ("other", None), ("work", ".update.a1b2c3"))]
        self.assertIn(" tfm/veneers.o tfm-ns/api.o", texts[0])
        self.assertEqual([texts[0]] * 2, texts[1:])


class AliasV3ToolsTest(unittest.TestCase):
    """AliasV3BuildTest where a tool is absent: CI fails, and a host skips
    (#1555). The class, or the one test named, runs in its own interpreter on
    a PATH holding only the tools a row names; _need ends it before any build."""

    _ARM_TEST = ".test_the_mps2_image_with_the_event_record_links_version_3"

    def _run(self, tools, ci, test=""):
        with tempfile.TemporaryDirectory() as path:
            for name in tools:
                os.symlink("/bin/true", os.path.join(path, name))
            env = dict(_env(), PATH=path)
            env.pop("CI", None)
            if ci is not None:
                env["CI"] = ci
            return subprocess.run(
                [sys.executable, "-B", "-m", "unittest",
                 "test_alias_v3_build.AliasV3BuildTest" + test],
                cwd=os.path.dirname(os.path.abspath(__file__)), env=env,
                capture_output=True, text=True, timeout=120)

    def test_a_missing_tool_fails_in_ci(self):
        for tools, missing in ((("make",), "avr-gcc"), (("avr-gcc",), "make"),
                               ((), "make, avr-gcc")):
            with self.subTest(missing=missing):
                p = self._run(tools, "true")
                self.assertNotEqual(0, p.returncode, p.stderr)
                self.assertIn("not on PATH: " + missing + "\n", p.stderr)

    def test_a_missing_tool_skips_outside_ci(self):
        # in-toolchain-image.sh passes CI on as "" where the host has none.
        for ci in (None, ""):
            with self.subTest(ci=ci):
                p = self._run(("make",), ci)
                self.assertEqual(0, p.returncode, p.stderr)
                self.assertIn("OK (skipped=", p.stderr)

    def test_a_missing_arm_tool_follows_the_same_rule(self):
        for tools, missing in ((_TOOLS, ", ".join(_ARM_TOOLS)),
                               (_TOOLS + _ARM_TOOLS[:1], _ARM_TOOLS[1])):
            with self.subTest(missing=missing):
                p = self._run(tools, "true", self._ARM_TEST)
                self.assertNotEqual(0, p.returncode, p.stderr)
                self.assertIn("not on PATH: " + missing + "\n", p.stderr)
                p = self._run(tools, None, self._ARM_TEST)
                self.assertEqual(0, p.returncode, p.stderr)
                self.assertIn("OK (skipped=1)", p.stderr)


if __name__ == "__main__":
    unittest.main()
