# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Tests of the wire suite's round of version 3's claims set under TF-M (make
scripts-test): scripts/tfm-wire-layers.sh, which builds the two images, changes
one byte of the secure one and boots both pairs, and
test/tfm/change_secure_byte.py, which makes that change and checks it. A stub
make and a stub cmake stand in for TF-M's build and the boots; the images are
built here in MCUboot's layout. No Arm compiler, no TF-M, no QEMU."""

import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
SCRIPT = os.path.join(HERE, "tfm-wire-layers.sh")
CHANGE = os.path.join(REPO, "test", "tfm", "change_secure_byte.py")
MARKER_SOURCE = os.path.join(REPO, "src", "tz", "tfm", "dice_inputs_dev.c")
MARKER = b"tfw-dice-dev-inputs\0"
CHANGED = b"tfw-dice-dev-inputS\0"
BODY = b"code" * 9 + MARKER + b"more"

sys.path.insert(0, HERE)
from test_tfm_image_hash import signed_image, tih  # noqa: E402 (found beside this file)


class Dir(unittest.TestCase):
    def setUp(self):
        self.dir = os.path.realpath(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.dir)

    def path(self, name):
        return os.path.join(self.dir, name)

    def write(self, name, data, mode=0o644):
        os.makedirs(os.path.dirname(self.path(name)), exist_ok=True)
        with open(self.path(name), "wb") as f:
            f.write(data)
        os.chmod(self.path(name), mode)
        return self.path(name)

    def read(self, name):
        with open(self.path(name), "rb") as f:
            return f.read()


class ChangeSecureByte(Dir):
    def run_it(self, *args):
        return subprocess.run([CHANGE, *args], capture_output=True, text=True, timeout=60)

    def refused(self, reason, *args):
        got = self.run_it(*args)
        self.assertEqual(got.returncode, 1, got.stderr)
        self.assertIn(reason, got.stderr)
        self.assertNotIn("Traceback", got.stderr)

    def test_it_changes_the_markers_last_character_alone(self):
        image = self.write("tfm_s.bin", BODY)
        self.assertEqual(self.run_it(image).returncode, 0)
        self.assertEqual(self.read("tfm_s.bin"), BODY.replace(MARKER, CHANGED))
        # A second change would undo the first.
        self.refused("0 times", image)

    def test_the_marker_is_the_development_inputs(self):
        with open(MARKER_SOURCE, encoding="utf-8") as f:
            text = re.search(r'tfw_dice_dev_inputs_marker\[\]\s*=\s*"([^"]*)"', f.read())
        self.assertEqual(text.group(1).encode() + b"\0", MARKER)

    def test_an_image_without_exactly_one_marker_is_left_as_it_is(self):
        for body, count in ((b"production", "0 times"), (BODY + BODY, "2 times"), (MARKER[:-1], "0 times")):
            with self.subTest(body=body):
                image = self.write("tfm_s.bin", body)
                self.refused(count, image)
                self.assertEqual(self.read("tfm_s.bin"), body)
        self.refused("No such file", self.path("none.bin"))

    def test_the_signed_pair_differs_in_that_byte_alone(self):
        before = self.write("before", signed_image(BODY))
        changed = BODY.replace(MARKER, CHANGED)
        after = self.write("after", signed_image(changed))
        self.assertEqual(self.run_it("--signed", before, after).returncode, 0)
        for name, image in (("the same image", signed_image(BODY)),
                            ("a second byte", signed_image(b"C" + changed[1:])),
                            ("another byte", signed_image(b"C" + BODY[1:])),
                            ("another length", signed_image(changed + b"x")),
                            ("another header", signed_image(changed, header=0x80))):
            with self.subTest(name):
                self.refused("one byte changed", "--signed", before, self.write("other", image))
        self.refused("no MCUboot header", "--signed", before, self.write("other", b"\0" * 64))
        self.refused("ends before its body", "--signed", before, self.write("other", signed_image(changed)[:0x50]))

    def test_other_arguments_end_at_the_usage_line(self):
        for args in ((), ("a", "b"), ("--signed", "a"), ("--signed", "a", "b", "c")):
            with self.subTest(args=args):
                self.refused("usage: ", *args)


# Stands in for make: it records its command line, and writes the images the
# real targets would.
STUB_MAKE = """#!{python} -B
import sys
sys.path[:0] = [{here!r}]
from test_tfm_wire_layers import stub_make
sys.exit(stub_make({dir!r}, sys.argv[1:]))
"""
STUB_CMAKE = """#!{python} -B
import sys
sys.path[:0] = [{here!r}]
from test_tfm_wire_layers import stub_cmake
sys.exit(stub_cmake({dir!r}, sys.argv[1:]))
"""


def note(root, line):
    with open(os.path.join(root, "calls"), "a", encoding="utf-8") as f:
        f.write(line.replace(root, "<dir>") + "\n")


def stub_sign(out):
    """TF-M's build: tfm_s.bin comes from the ELF file when it is missing, and
    tfm_s_signed.bin from tfm_s.bin."""
    plain = os.path.join(out, "tfm_s.bin")
    if not os.path.exists(plain):
        with open(plain, "wb") as f:
            f.write(BODY)
    with open(plain, "rb") as f:
        body = f.read()
    with open(os.path.join(out, "tfm_s_signed.bin"), "wb") as f:
        f.write(signed_image(body))


def stub_make(root, argv):
    note(root, "make " + " ".join(argv))
    given = dict(a.split("=", 1) for a in argv if "=" in a)
    out = os.path.join(given["TFM_WORK"], "build", "bin")
    ns = given["TFM_NS_OUT"]
    fail = os.environ.get("STUB_FAIL", "")
    if "tfm-secure-dev" in argv:
        os.makedirs(out, exist_ok=True)
        stub_sign(out)
    if "tfm-ns-image" in argv:
        os.makedirs(ns, exist_ok=True)
    if "integration-test-tfm-wire" in argv:
        with open(os.path.join(out, "tfm_s_signed.bin"), "rb") as f:
            image = f.read()
        which = "changed" if CHANGED in image else "built"
        note(root, "boot %s %s" % (which, tih.image_hash(image).hex()))
        with open(os.path.join(ns, "wire-tfm.qemu.log"), "w", encoding="utf-8") as f:
            f.write("the log of " + which)
        return fail == which
    return fail in argv


def stub_cmake(root, argv):
    note(root, "cmake " + " ".join(argv))
    out = os.path.join(argv[argv.index("--build") + 1], "bin")
    how = os.environ.get("STUB_SIGN", "")
    if how == "more":
        with open(os.path.join(out, "tfm_s.bin"), "r+b") as f:
            f.write(b"X")
    if how != "nothing":
        stub_sign(out)
    return how == "fails"


class WireLayers(Dir):
    def setUp(self):
        super().setUp()
        fill = {"python": sys.executable, "here": HERE, "dir": self.dir}
        self.stub = self.write("make", STUB_MAKE.format(**fill).encode(), 0o755)
        self.write("work/venv/bin/cmake", STUB_CMAKE.format(**fill).encode(), 0o755)
        self.write("work/tf-m/marker", b"")
        self.logs = self.path("work/tfw-ns")

    def run_it(self, *args, **env):
        args = args or (self.path("work"), self.logs)
        return subprocess.run([SCRIPT, *args], cwd=REPO, env={**os.environ, "MAKE": self.stub, **env},
                              capture_output=True, text=True, timeout=120)

    def calls(self):
        calls = self.read("calls").decode().splitlines()
        os.remove(self.path("calls"))
        return calls

    def refused(self, reason, **env):
        got = self.run_it(**env)
        self.assertEqual(got.returncode, 1, got.stderr)
        self.assertIn("tfm-wire-layers: " + reason, got.stderr)
        return self.calls()

    def hash_of(self, body):
        return tih.image_hash(signed_image(body)).hex()

    def test_both_images_are_built_once_and_booted_before_and_after_the_change(self):
        tree = "<dir>/work/v3"
        v3 = f"BOARD=mps2-an505 ALIAS_UCCS_V3=1 TFM_WORK={tree} TFM_NS_OUT={tree}/tfw-ns"
        quiet = "make --no-print-directory"
        want = [f"{quiet} tfm-secure-dev TFM_PLATFORM=arm/mps2/an521 {v3}",
                f"{quiet} tfm-ns-image {v3}",
                f"{quiet} integration-test-tfm-wire {v3}",
                "boot built " + self.hash_of(BODY),
                f"cmake --build {tree}/build --target tfm_s_signed_bin",
                f"{quiet} integration-test-tfm-wire {v3}",
                "boot changed " + self.hash_of(BODY.replace(MARKER, CHANGED))]
        # A second round starts from the unchanged image again.
        for run in ("first", "second"):
            with self.subTest(run=run):
                got = self.run_it()
                self.assertEqual(got.returncode, 0, got.stderr)
                self.assertEqual(self.calls(), want)
        for name in ("tf-m", "venv"):
            self.assertEqual(os.readlink(self.path("work/v3/" + name)), self.path("work/" + name))
        self.assertEqual(os.listdir(self.logs), [])

    def test_a_secure_image_signed_without_the_one_change_is_not_booted(self):
        for how, reason in (("nothing", "the two signed secure images do not differ in one byte"),
                            ("more", "the two signed secure images do not differ in one byte"),
                            ("fails", "the changed secure image was not signed")):
            with self.subTest(how=how):
                calls = self.refused(reason, STUB_SIGN=how)
                self.assertEqual([c.split()[1] for c in calls if c.startswith("boot ")], ["built"])

    def test_a_failed_build_ends_the_round(self):
        self.assertEqual(len(self.refused("the secure image's build failed", STUB_FAIL="tfm-secure-dev")), 1)
        self.assertEqual(len(self.refused("the non-secure image's build failed", STUB_FAIL="tfm-ns-image")), 2)

    def test_a_failed_boot_leaves_its_log_beside_the_first_rounds(self):
        # The second run's failure takes the first one's log away.
        for which, boots in (("built", 1), ("changed", 2)):
            with self.subTest(which=which):
                calls = self.refused(f"the boot of the {which} secure image failed", STUB_FAIL=which)
                self.assertEqual(len([c for c in calls if c.startswith("boot ")]), boots)
                self.assertEqual(os.listdir(self.logs), [f"wire-tfm-v3-{which}.qemu.log"])
                self.assertEqual(self.read(f"work/tfw-ns/wire-tfm-v3-{which}.qemu.log").decode(),
                                 "the log of " + which)

    def test_other_arguments_end_at_the_usage_line(self):
        for args in (("one",), ("one", "two", "three")):
            with self.subTest(args=args):
                got = self.run_it(*args)
                self.assertEqual((got.returncode, got.stderr), (2, "usage: tfm-wire-layers.sh WORK LOGS\n"))


class WireTarget(Dir):
    """make integration-test-tfm-wire's recipe: CI calls the target on a build
    that mints version 1, so the target itself runs the version 3 round."""

    def recipe(self, *args):
        env = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")}
        got = subprocess.run(["make", "-n", "--no-print-directory", "integration-test-tfm-wire",
                              "BOARD=mps2-an505", "TFM_WORK=" + self.dir, *args],
                             cwd=REPO, env=env, capture_output=True, text=True, timeout=300)
        self.assertEqual(got.returncode, 0, got.stderr)
        return got.stdout

    def test_the_version_3_round_follows_the_first(self):
        ns = self.path("tfw-ns")
        first = f'"{ns}/tfw_ns_signed.bin@0x10100000"\n'
        out = self.recipe()
        self.assertIn(first + f'scripts/tfm-wire-layers.sh "{self.dir}" "{ns}"\n', out)

    def test_under_version_3_the_target_is_the_boot_alone(self):
        # The header is made for a secure image that mints version 3; -n runs
        # no check of it.
        out = self.recipe("ALIAS_UCCS_V3=1")
        self.assertIn('tfw_ns_signed.bin@0x10100000" v3\n', out)
        self.assertNotIn("tfm-wire-layers.sh", out)


if __name__ == "__main__":
    unittest.main()
