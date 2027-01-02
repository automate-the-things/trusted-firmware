# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for the header dependencies of the make rules (make scripts-test; #1754).

An edit to a header alone must rebuild what was compiled from it. Each test runs
the real rules with a stand-in compiler that logs each output it writes and,
when asked for dependencies as gcc is (-MMD, -MM), names a scratch header of that
output's own in them. Each build is in a scratch BUILD_DIR, so build/ is untouched.
"""

import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)

# The compiler. An output's header is <output>.h, made when a rule names it. -MMD writes the .d beside the output; -MM prints the rule and
# compiles nothing, as mk/ccdeps.sh asks. An output can be run, as a linked one can, and says nothing: image-seal's rule runs suit-emit.
CC = """#!%s
import os, sys
args = sys.argv[1:]
def rule(target):
    header = os.path.abspath(target) + ".h"
    if not os.path.exists(header):
        open(header, "w").close()
        os.utime(header, (1, 1))
    return "%%s: %%s\\n%%s:\\n" %% (target, header, header)
if "-MM" in args:
    sys.stdout.write(rule(args[args.index("-MT") + 1]))
elif "-o" in args:
    out = args[args.index("-o") + 1]
    open(out, "w").close()
    os.chmod(out, 0o755)
    with open(os.environ["STUB_LOG"], "a") as f:
        f.write(out + "\\n")
    if "-MMD" in args:
        with open(os.path.splitext(out)[0] + ".d", "w") as f:
            f.write(rule(out))
""" % sys.executable

# `go build -o <tfwprov>`: a tfwprov that does nothing. The bake image's block
# is then empty, which the stand-in compiler takes.
GO = """#!/bin/sh
while [ "$1" != -o ]; do shift; done
printf '#!/bin/sh\\n' > "$2" && chmod +x "$2"
"""

# `objcopy ... <in> <out>`: an empty output.
OBJCOPY = """#!/bin/sh
for last; do :; done
: > "$last"
"""


class HeaderDeps(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="tfw-header-deps-")
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        self.build = os.path.join(self.dir, "build")
        self.log = os.path.join(self.dir, "log")
        self.env = {k: v for k, v in os.environ.items()
                    if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")}
        self.env.update(STUB_LOG=self.log)
        self.tools = {name: self.tool(name, body)
                      for name, body in (("cc", CC), ("go", GO), ("objcopy", OBJCOPY))}

    def tool(self, name, body):
        path = os.path.join(self.dir, name)
        with open(path, "w", encoding="utf-8") as f:
            f.write(body)
        os.chmod(path, 0o755)
        return path

    def compiled(self, target, *args):
        """Build target, a path under BUILD_DIR; the outputs the compiler wrote."""
        with open(self.log, "w", encoding="utf-8"):
            pass
        p = subprocess.run(
            ["make", "-s", "--no-print-directory", os.path.join(self.build, target),
             "BUILD_DIR=" + self.build, "CC=" + self.tools["cc"],
             "ARCH_CC=" + self.tools["cc"], "GO=" + self.tools["go"],
             "PLATBAKE_HEX2BIN=" + self.tools["objcopy"],
             "SERIAL=000102030405060708090a0b0c0d0e0f", *args],
            cwd=REPO, env=self.env, capture_output=True, text=True, check=False)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        with open(self.log, encoding="utf-8") as f:
            return sorted(f.read().split())

    def edit(self, outputs):
        """Edit the headers of these outputs that a dependency file names."""
        now = time.time_ns()
        for header in (out + ".h" for out in outputs):
            if os.path.exists(header):
                os.utime(header, ns=(now, now))

    def check(self, target, *args):
        shutil.rmtree(self.build, ignore_errors=True)
        path = os.path.join(self.build, target)
        first = self.compiled(target, *args)
        self.assertIn(path, first)
        self.assertEqual([], self.compiled(target, *args), "an unchanged tree was built again")
        self.edit(first)
        self.assertEqual(first, self.compiled(target, *args),
                         "an edit to a header left an output built from the old text")
        # An output linked from objects is built again with them, so its own
        # header is edited alone too. A link of objects only has none.
        if os.path.exists(path + ".h"):
            self.edit([path])
            self.assertEqual([path], self.compiled(target, *args),
                             "an edit to the output's own header did not build it again")

    def check_all(self, targets, *args):
        for target in targets:
            with self.subTest(target=target):
                self.check(target, *args)

    def test_the_benchmark(self):
        self.check_all(("bench/atmega328p/atecc608a/agbench.elf",
                        "bench/atmega328p/atecc608a/bench_harness"), "BOARD=atmega328p")

    def test_the_benchmark_with_both_providers(self):
        self.check("bench/atmega2560/auto/agbench.elf", "BOARD=atmega2560", "ETH=0")

    def test_the_bake_image(self):
        self.check("platform-bake/atmega2560/platform-bake.elf", "BOARD=atmega2560")

    def test_the_probe_image(self):
        self.check("wiznet-probe/atmega2560/wiznet-probe.elf", "BOARD=atmega2560")

    def test_the_vector_image(self):
        self.check("bench/uecc-avr-vectors/uecc_avr_vectors-1.elf", "BOARD=atmega2560")

    def test_the_simulator_harnesses(self):
        self.check_all(("integration/atmega2560/harness",
                        "integration/atmega2560/uECC.o",
                        "integration/atmega2560/boot_harness",
                        "bench/p256-stages-uecc2/p256_stages_harness",
                        "bench/uecc-avr-vectors/uecc_vectors_harness"), "BOARD=atmega2560")

    def test_the_cortex_m_signers(self):
        self.check_all(("integration/mps2-an500/qemu/cm_image",
                        "integration/mps2-an500/qemu/hsm_sets",
                        "integration/mps2-an500/bench/cm_image"), "BOARD=mps2-an500")

    def test_the_manifest_tools(self):
        self.check_all(("tools/suit-emit-atmega2560", "tools/image-seal-atmega2560"),
                       "BOARD=atmega2560")

    def test_the_host_objects(self):
        self.check_all(("host/unity.o", "host/uECC.o", "host/boot/donna.o", "host/boot/uecc.o",
                        "host/tfwsim-auto.o/crypto_soft.o", "host/tfwsim-auto.o/floor_element.o",
                        "host/tfwsim-auto.o/auth_element.o", "host/tfwsim-boot/boot_main.o"))


if __name__ == "__main__":
    unittest.main()
