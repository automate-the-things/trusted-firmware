# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for scripts/tfm-measure.sh's footprint table and stops (make scripts-test).

The script fetches TF-M, builds two secure trees (base, and dice with the DICE
partition of src/tz/tfm) and prints each image's flash (text + data) and RAM
(data + bss) from arm-none-eabi-size, and the partition's own input sections
from the dice tree's link map. Each run here gives it a work directory whose
checkout and venv already exist, a fixture link map, and a PATH whose git,
cmake, arm-none-eabi-gcc and arm-none-eabi-size are stubs: git reports the
HEAD the case chose, cmake logs its calls and fails for the build directory
the case names, and arm-none-eabi-size prints the sizes the case wrote. No
network, no TF-M, no CMake, no Arm toolchain.

TFM_MEASURE_SCRIPT runs the suite against another copy of the script (a
mutation check); it is not needed otherwise.
"""

import os
import re
import stat
import subprocess
import tempfile
import unittest

from test_tfm_build import write_tfm_manifests

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
SCRIPT = os.environ.get("TFM_MEASURE_SCRIPT") or os.path.join(REPO, "scripts", "tfm-measure.sh")
# The pins the script sources (scripts/tfm-pins.sh beside it), so the suite
# follows a re-pin and a mutated copy reads its own pins.
PINS = os.path.join(os.path.dirname(os.path.abspath(SCRIPT)), "tfm-pins.sh")
# The partition the script hands TF-M: src/tz/tfm beside the script's directory.
PARTITION = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(SCRIPT))), "src", "tz", "tfm")

LIB = "libtfm_app_rot_partition_tfw_dice.a"
MAP = "build-dice/bin/tfm_s.map"


def pin(name):
    """The value of NAME=... in the pins the script sources, so the test follows a re-pin."""
    with open(PINS, encoding="utf-8") as f:
        m = re.search(r"^%s=(\S+)$" % name, f.read(), re.M)
    if not m:
        raise AssertionError("%s not found in %s" % (name, PINS))
    return m.group(1)


TFM_COMMIT = pin("TFM_COMMIT")

# The sizes the stub arm-none-eabi-size reports, as text, data, bss.
SIZES = {
    "build-base/bin/bl2.axf": (30000, 1000, 20000),
    "build-base/bin/tfm_s.axf": (90000, 2000, 60000),
    "build-dice/bin/tfm_s.axf": (101000, 2100, 66000),
}

# A GNU ld map in the shape arm-none-eabi-ld writes. The partition's input
# sections under "Linker script and memory map" add up to
# text 0x1000 + 0x200 + 0x8 + 0x40 = 4680, data 0x10 = 16,
# bss 0x400 + 0x20 = 1056. Its discarded sections, another library's sections,
# output section headers, symbol lines, fill and debug sections do not count.
PART = "/w/build-dice/secure_fw/partitions/tfw_dice/%s(dice_partition.c.obj)" % LIB
CORE = "/w/build-dice/secure_fw/partitions/tfw_dice/%s(dice_core.c.obj)" % LIB
OTHER = "/w/build-dice/secure_fw/partitions/crypto/libtfm_psa_rot_partition_crypto.a(crypto_init.o)"
MAP_TEXT = """Archive member included to satisfy reference by file (symbol)

{part}
                              tfm_s.o (tfw_dice_partition_dispatch)

Discarded input sections

 .text.tfw_unused
                0x00000000      0x800 {part}
 .bss.unused    0x00000000      0x100 {core}

Memory Configuration

Name             Origin             Length             Attributes
FLASH            0x0c014000         0x00060000         xr

Linker script and memory map

LOAD {lib_path}
.TFM_APP_ROT_LINKER
                0x0c030000     0x2000
 .text.tfw_dice_partition_dispatch
                0x0c030000     0x1000 {part}
                0x0c030000                tfw_dice_partition_dispatch
 .rodata        0x0c031000      0x200 {core}
 *fill*         0x0c031200        0x4
 .ARM.exidx.text.x
                0x0c031204        0x8 {core}
 .text          0x0c03120c       0x40 {core}
 .text.crypto_init
                0x0c031300     0x3000 {other}
.TFM_APP_ROT_LINKER_DATA
                0x30010000      0x420
 .data.tfw_state
                0x30010000       0x10 {part}
 .bss           0x30010010      0x400 {part}
 COMMON         0x30010410       0x20 {core}
 .bss.crypto    0x30010430      0x100 {other}
.debug_info     0x00000000     0x9000
 .debug_info    0x00000000     0x5000 {part}
 .comment       0x00000000       0x30 {core}
""".format(part=PART, core=CORE, other=OTHER, lib_path="/w/" + LIB)
MAP_SIZES = (4680, 16, 1056)

HEADER = "| Image | text | data | bss | flash, bytes | RAM, bytes |"
SEPARATOR = "|---|---|---|---|---|---|"

GIT = """#!/bin/bash
# git -C DIR rev-parse HEAD: the HEAD the case chose for DIR.
[ "$1" = -C ] && [ "$3 $4" = "rev-parse HEAD" ] || exit 99
cat "$STUB/head-$(basename "$2")"
"""

CMAKE = """#!/bin/bash
# Logs each call; fails when an argument is the build directory to fail.
echo "$*" >>"$STUB/cmake.log"
for a in "$@"; do
\t[ -n "${STUB_FAIL:-}" ] && [ "$a" = "$STUB_FAIL" ] && exit 1
done
exit 0
"""

GCC = """#!/bin/bash
echo "arm-none-eabi-gcc (stub) 14.2.1"
"""

SIZE = """#!/bin/bash
# arm-none-eabi-size -B FILE: a header, then FILE's row from the case's table.
[ "$1" = -B ] || exit 99
echo "   text\t   data\t    bss\t    dec\t    hex\tfilename"
while read -r f t d b; do
\tif [ "$f" = "$2" ]; then
\t\techo "$t $d $b $((t + d + b)) $(printf %x $((t + d + b))) $2"
\t\texit 0
\tfi
done <"$STUB/sizes"
exit 1
"""

OK = "#!/bin/sh\nexit 0\n"


def kib(n):
    return "%d.%d" % (n // 1024, (n % 1024) * 10 // 1024)


def row(label, text, data, bss):
    flash, ram = text + data, data + bss
    return "| %s | %d | %d | %d | %d (%s KiB) | %d (%s KiB) |" % (
        label, text, data, bss, flash, kib(flash), ram, kib(ram))


def table(sizes, map_sizes=MAP_SIZES):
    b = sizes["build-base/bin/bl2.axf"]
    s = sizes["build-base/bin/tfm_s.axf"]
    p = sizes["build-dice/bin/tfm_s.axf"]
    return [
        HEADER,
        SEPARATOR,
        row("BL2 (MCUboot)", *b),
        row("secure image, Profile Medium", *s),
        row("secure image with the DICE partition", *p),
        row("the DICE partition and the attestation service (difference)",
            *(x - y for x, y in zip(p, s))),
        row("the DICE partition (link map, %s)" % LIB, *map_sizes),
        row("BL2 + secure image with the DICE partition", *(x + y for x, y in zip(b, p))),
    ]


def write(path, body, mode=0o644):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(body)
    os.chmod(path, mode)


class TfmMeasureTest(unittest.TestCase):
    def run_script(self, sizes=SIZES, tfm_head=TFM_COMMIT, fail=None, map_text=MAP_TEXT,
                   dice_build=None):
        # dice_build: a directory under the work directory, passed as
        # --dice-build; the case's build-dice files are placed there instead.
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        work = os.path.join(tmp.name, "work")
        stub = os.path.join(tmp.name, "stub")
        exe = stat.S_IRWXU
        os.makedirs(os.path.join(work, "tf-m", ".git"))
        write_tfm_manifests(os.path.join(work, "tf-m"))
        write(os.path.join(work, "venv", "bin", "python"), OK, exe)
        write(os.path.join(work, "venv", "bin", "pip"), OK, exe)
        args = [work]
        if dice_build is not None:
            sizes = {re.sub(r"^build-dice/", dice_build + "/", f): v for f, v in sizes.items()}
            os.makedirs(os.path.join(work, dice_build), exist_ok=True)
            args = ["--dice-build", os.path.join(work, dice_build), work]
        if map_text is not None:
            write(os.path.join(work, re.sub(r"^build-dice/", (dice_build or "build-dice") + "/", MAP)),
                  map_text)
        write(os.path.join(stub, "bin", "git"), GIT, exe)
        write(os.path.join(stub, "bin", "cmake"), CMAKE, exe)
        write(os.path.join(stub, "bin", "arm-none-eabi-gcc"), GCC, exe)
        write(os.path.join(stub, "bin", "arm-none-eabi-size"), SIZE, exe)
        write(os.path.join(stub, "head-tf-m"), tfm_head + "\n")
        write(os.path.join(stub, "sizes"), "".join(
            "%s %d %d %d\n" % ((os.path.join(work, f),) + v) for f, v in sizes.items()))
        write(os.path.join(stub, "cmake.log"), "")
        env = dict(os.environ)
        env["PATH"] = os.path.join(stub, "bin") + os.pathsep + env.get("PATH", "")
        env["STUB"] = stub
        env.pop("STUB_FAIL", None)
        if fail:
            env["STUB_FAIL"] = os.path.join(work, fail)
        proc = subprocess.run(["bash", SCRIPT] + args, env=env, capture_output=True,
                              text=True, timeout=60)
        with open(os.path.join(stub, "cmake.log"), encoding="utf-8") as f:
            cmake_calls = f.read().splitlines()
        return proc, work, cmake_calls

    def test_table_rows_add_up(self):
        proc, _, _ = self.run_script()
        self.assertEqual(proc.returncode, 0, proc.stderr)
        lines = proc.stdout.splitlines()
        self.assertIn("| BL2 (MCUboot) | 30000 | 1000 | 20000 | 31000 (30.2 KiB) | 21000 (20.5 KiB) |",
                      lines)
        want = table(SIZES)
        start = lines.index(HEADER)
        self.assertEqual(lines[start:], want)
        self.assertFalse([l for l in lines[:start] if l.startswith("|")])

    def test_link_map_counts_only_the_partition_linked(self):
        proc, _, _ = self.run_script()
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("| the DICE partition (link map, %s) | 4680 | 16 | 1056 | "
                      "4696 (4.5 KiB) | 1072 (1.0 KiB) |" % LIB, proc.stdout.splitlines())

    def test_only_the_dice_tree_has_the_attestation_service_and_the_partition(self):
        proc, work, cmake_calls = self.run_script()
        self.assertEqual(proc.returncode, 0, proc.stderr)
        configure = [c.split() for c in cmake_calls if c.startswith("-S ")]
        self.assertEqual(len(configure), 2, cmake_calls)
        for args, attestation in zip(configure, ("OFF", "ON")):
            self.assertEqual([a for a in args if "INITIAL_ATTESTATION" in a],
                             ["-DTFM_PARTITION_INITIAL_ATTESTATION=" + attestation])
            self.assertIn("-DTFM_DUMMY_PROVISIONING=OFF", args)
        base, dice = configure
        self.assertIn("%s/build-base" % work, base)
        self.assertNotIn("-DTFW_PARTITION_DICE=ON", base)
        self.assertIn("%s/build-dice" % work, dice)
        self.assertIn("-DTFM_MANIFEST_LIST=%s/attest/tfm_manifest_list.yaml" % work, dice)
        self.assertIn("-DTFW_PARTITION_DICE=ON", dice)
        self.assertIn("-DTFW_DICE_DEV_INPUTS=OFF", dice)
        self.assertIn("-DTFM_EXTRA_PARTITION_PATHS=%s" % PARTITION, dice)
        self.assertIn("-DTFM_EXTRA_MANIFEST_LIST_FILES=%s/manifest_list.yaml" % PARTITION, dice)

    def test_dice_no_larger_than_base_stops(self):
        sizes = dict(SIZES)
        sizes["build-dice/bin/tfm_s.axf"] = (89900, 2100, 63000)  # text + data = base's
        proc, _, _ = self.run_script(sizes=sizes)
        self.assertEqual(proc.returncode, 1)
        self.assertIn("no larger than base", proc.stderr)
        self.assertNotIn("|", proc.stdout)

    def test_map_without_the_partition_stops(self):
        proc, _, _ = self.run_script(map_text=MAP_TEXT.replace(LIB, "libother.a"))
        self.assertEqual(proc.returncode, 1)
        self.assertIn("no input sections from %s" % LIB, proc.stderr)
        self.assertNotIn("|", proc.stdout)

    def test_missing_map_stops(self):
        proc, work, _ = self.run_script(map_text=None)
        self.assertEqual(proc.returncode, 1)
        self.assertIn("no %s after the build" % os.path.join(work, MAP), proc.stderr)
        self.assertNotIn("|", proc.stdout)

    def test_wrong_pinned_commit_stops_before_cmake(self):
        other = "1" * 40
        proc, _, cmake_calls = self.run_script(tfm_head=other)
        self.assertEqual(proc.returncode, 1)
        self.assertIn("is %s, pinned %s" % (other, TFM_COMMIT), proc.stderr)
        self.assertEqual(cmake_calls, [])
        self.assertEqual(proc.stdout, "")

    def test_failed_configure_names_its_log(self):
        proc, work, _ = self.run_script(fail="build-dice")
        self.assertEqual(proc.returncode, 1)
        self.assertIn("configure dice failed; see %s/logs/configure-dice.log" % work, proc.stderr)
        self.assertNotIn("|", proc.stdout)

    def test_dice_build_measures_the_given_tree_and_builds_only_base(self):
        # CI's tfm-secure job: make tfm-secure built TFM_WORK/build.
        proc, work, cmake_calls = self.run_script(dice_build="build")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        configure = [c.split() for c in cmake_calls if c.startswith("-S ")]
        self.assertEqual(len(configure), 1, cmake_calls)
        self.assertIn("%s/build-base" % work, configure[0])
        self.assertFalse([c for c in cmake_calls if "build-dice" in c or "%s/build " % work in c + " "])
        lines = proc.stdout.splitlines()
        self.assertEqual(lines[lines.index(HEADER):], table(SIZES))

    def test_dice_build_missing_stops(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        missing = os.path.join(tmp.name, "nope")
        proc = subprocess.run(["bash", SCRIPT, "--dice-build", missing, os.path.join(tmp.name, "w")],
                              capture_output=True, text=True, timeout=60)
        self.assertEqual(proc.returncode, 1)
        self.assertIn("no dice build tree %s" % missing, proc.stderr)
        self.assertEqual(proc.stdout, "")


if __name__ == "__main__":
    unittest.main()
