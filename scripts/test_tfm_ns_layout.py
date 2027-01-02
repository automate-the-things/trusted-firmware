# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""scripts/tfm-ns-layout.sh against a stub preprocessor and a stub TF-M build:
the four non-secure region values printed in hex, the build's definitions
passed to the preprocessor, and a missing macro, checkout or cache refused
by name (#608 slice 9)."""

import os
import stat
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "tfm-ns-layout.sh")
PLATFORM = "arm/mps2/an521"

# The stub cpp records its arguments and its input, then prints STUB_CPP_OUT.
STUB_CPP = """#!/bin/sh
printf '%s\\n' "$@" > "$STUB_DIR/args"
cat > "$STUB_DIR/input"
cat "$STUB_CPP_OUT"
"""

AN521 = (
    "tfw_layout_NS_CODE_START=(0x00000000 + ((0x0 + 0x80000 + 0x80000 + 0x80000)) + (0x400))\n"
    "tfw_layout_NS_CODE_SIZE=((0x80000) - (0x400) - (0x0))\n"
    "tfw_layout_NS_DATA_START=(0x20000000 + ((0x200000 >> 1)))\n"
    "tfw_layout_NS_DATA_SIZE=((0x200000 >> 1))\n"
)


class TfmNsLayoutTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        self.work = os.path.join(self.dir, "work")
        part = os.path.join(self.work, "tf-m", "platform", "ext", "target", PLATFORM, "partition")
        os.makedirs(part)
        with open(os.path.join(part, "region_defs.h"), "w") as f:
            f.write("/* stub */\n")
        self.part = part
        os.makedirs(os.path.join(self.work, "build"))
        self.write_cache("TFM_PLATFORM:STRING=" + PLATFORM + "\nBL2:BOOL=ON\nMCUBOOT_IMAGE_NUMBER:STRING=2\n")
        self.cpp = os.path.join(self.dir, "cpp")
        with open(self.cpp, "w") as f:
            f.write(STUB_CPP)
        os.chmod(self.cpp, os.stat(self.cpp).st_mode | stat.S_IXUSR)
        self.out = os.path.join(self.dir, "cpp.out")
        self.write_out(AN521)

    def tearDown(self):
        self.tmp.cleanup()

    def write_cache(self, text):
        with open(os.path.join(self.work, "build", "CMakeCache.txt"), "w") as f:
            f.write("# This is the CMakeCache file.\n" + text)

    def write_out(self, text):
        with open(self.out, "w") as f:
            f.write(text)

    def run_script(self, *args, work_env=None):
        env = dict(os.environ, TFM_CPP=self.cpp, STUB_DIR=self.dir, STUB_CPP_OUT=self.out)
        env.pop("TFM_WORK", None)
        if work_env is not None:
            env["TFM_WORK"] = work_env
        return subprocess.run(["bash", SCRIPT, *args], env=env, capture_output=True, text=True)

    def args(self):
        with open(os.path.join(self.dir, "args")) as f:
            return f.read().splitlines()

    def test_prints_the_four_values_in_hex(self):
        r = self.run_script(self.work)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(r.stdout.splitlines(), [
            "NS_CODE_START=0x180400",
            "NS_CODE_SIZE=0x7FC00",
            "NS_DATA_START=0x20100000",
            "NS_DATA_SIZE=0x100000",
        ])

    def test_passes_the_builds_definitions_and_the_platforms_partition(self):
        r = self.run_script(self.work)
        self.assertEqual(r.returncode, 0, r.stderr)
        args = self.args()
        self.assertIn("-DBL2", args)
        self.assertIn("-DMCUBOOT_IMAGE_NUMBER=2", args)
        self.assertIn("-I" + self.part, args)
        with open(os.path.join(self.dir, "input")) as f:
            src = f.read()
        self.assertIn('#include "region_defs.h"', src)
        self.assertIn("tfw_layout_NS_DATA_SIZE=NS_DATA_SIZE", src)

    def test_reads_an_stm32_platforms_include_directory(self):
        include = os.path.join(os.path.dirname(self.part), "include")
        os.rename(self.part, include)
        r = self.run_script(self.work)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("-I" + include, self.args())
        self.assertNotIn("-I" + self.part, self.args())

    def test_two_region_headers_stop(self):
        include = os.path.join(os.path.dirname(self.part), "include")
        os.makedirs(include)
        with open(os.path.join(include, "region_defs.h"), "w") as f:
            f.write("/* stub */\n")
        r = self.run_script(self.work)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("two region_defs.h", r.stderr)
        self.assertEqual(r.stdout, "")

    def test_no_bl2_no_definition(self):
        self.write_cache("TFM_PLATFORM:STRING=" + PLATFORM + "\nBL2:BOOL=OFF\n")
        r = self.run_script(self.work)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertNotIn("-DBL2", self.args())
        self.assertFalse([a for a in self.args() if a.startswith("-DMCUBOOT_IMAGE_NUMBER")])

    def test_takes_tfm_work_from_the_environment(self):
        r = self.run_script(work_env=self.work)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("NS_DATA_SIZE=0x100000", r.stdout)

    def test_undefined_macro_stops_with_its_name(self):
        self.write_out(AN521.replace("((0x200000 >> 1))\n", "NS_DATA_SIZE\n"))
        r = self.run_script(self.work)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("NS_DATA_SIZE is not defined", r.stderr)
        self.assertEqual(r.stdout, "")

    def test_a_name_left_in_the_expansion_stops_with_the_macro(self):
        self.write_out(AN521.replace("(0x80000) - (0x400)", "(IMAGE_NS_CODE_SIZE) - (0x400)"))
        r = self.run_script(self.work)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("NS_CODE_SIZE does not expand to a number", r.stderr)

    def test_missing_line_stops_with_the_name(self):
        self.write_out("".join(l + "\n" for l in AN521.splitlines() if "NS_CODE_START" not in l))
        r = self.run_script(self.work)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("NS_CODE_START is not defined", r.stderr)

    def test_missing_checkout_cache_and_platform(self):
        r = self.run_script(os.path.join(self.dir, "nonexistent"))
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("no TF-M checkout", r.stderr)
        os.remove(os.path.join(self.work, "build", "CMakeCache.txt"))
        r = self.run_script(self.work)
        self.assertIn("no TF-M build cache", r.stderr)
        self.write_cache("BL2:BOOL=ON\n")
        r = self.run_script(self.work)
        self.assertIn("TFM_PLATFORM is not in", r.stderr)
        self.write_cache("TFM_PLATFORM:STRING=arm/mps2/an999\n")
        r = self.run_script(self.work)
        self.assertIn("no partition/region_defs.h", r.stderr)

    def test_no_work_is_a_usage_error(self):
        r = self.run_script()
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("usage", r.stderr)


if __name__ == "__main__":
    unittest.main()
