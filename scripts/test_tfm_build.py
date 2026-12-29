# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for scripts/tfm-build.sh, make tfm-secure's build (make scripts-test).

The script fetches TF-M at the pins scripts/tfm-pins.sh holds and builds BL2
and the secure image with the DICE partition (src/tz/tfm) and without TF-M's
Initial Attestation service, then checks the secure image's symbols. Each run
here gives it a PATH whose git, cmake, arm-none-eabi-gcc and arm-none-eabi-nm
are stubs, as scripts/test_tfm_measure.py does: git reports the HEAD the case
chose, cmake logs its calls, and arm-none-eabi-nm prints the symbols the case
wrote. The map of the link names the inputs the case chose, for the real
scripts/sbom_firmware.py, and cyclonedx is a stub too.
The build tree holds the api_ns export scripts/test_tfm_fwu_facts.py
writes, which the script hands to the real scripts/tfm-fwu-facts.sh, and the
compile record of the one file that uses BL2's option-byte switches, which the
real scripts/tfm-build-sets-ob.py preprocesses again with the host's cc. No
network, no TF-M, no CMake, no Arm toolchain.
"""

import json
import os
import re
import stat
import subprocess
import tempfile
import unittest

from test_tfm_fwu_facts import SPE_CONFIG, write_export

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
SCRIPT = os.path.join(REPO, "scripts", "tfm-build.sh")
PINS = os.path.join(REPO, "scripts", "tfm-pins.sh")
PARTITION = os.path.join(os.path.realpath(REPO), "src", "tz", "tfm")
PLATFORM = "stm/stm32h573i_dk"


def pin(name):
    """The value of NAME=... in scripts/tfm-pins.sh, so the test follows a re-pin."""
    with open(PINS, encoding="utf-8") as f:
        m = re.search(r"^%s=(\S+)$" % name, f.read(), re.M)
    if not m:
        raise AssertionError("%s not found in %s" % (name, PINS))
    return m.group(1)


TFM_COMMIT = pin("TFM_COMMIT")

GIT = """#!/bin/bash
# Logs each call; git -C DIR rev-parse HEAD: the HEAD the case chose.
echo "$*" >>"$STUB/git.log"
[ "$1" = -C ] && [ "$3 $4" = "rev-parse HEAD" ] || exit 99
cat "$STUB/head"
"""

CMAKE = """#!/bin/bash
echo "$*" >>"$STUB/cmake.log"
exit 0
"""

NM = """#!/bin/bash
cat "$STUB/symbols"
"""

OK = "#!/bin/sh\nexit 0\n"

GCC = "#!/bin/sh\necho 13.2.1\n"

CYCLONEDX = """#!/bin/bash
# Logs each call, and answers with the status the case chose.
echo "$*" >>"$STUB/cyclonedx.log"
echo "validated"
exit "$(cat "$STUB/cyclonedx.status")"
"""

# What the secure image's link names: the partition, its load information and TF-M.
LINKED = ["secure_fw/partitions/tfw_dice/libtfm_app_rot_partition_tfw_dice.a(tfw_dice.o)",
          "secure_fw/CMakeFiles/tfm_s.dir/__/generated/load_info_tfw_dice.o",
          "platform/libplatform_s.a(uart_stdout.o)"]

# A secure image with the partition and PSA Crypto in it; an undefined
# symbol's line has no address.
GOOD_SYMBOLS = [
    "0c001000 T tfw_dice_partition_dispatch",
    "0c001200 T tfw_dice_core_attest",
    "0c002000 T psa_hash_compute",
    "         U __aeabi_unwind_cpp_pr0",
]

# The marker a development image (--dev-inputs) carries.
DEV_MARKER = "0c004000 R tfw_dice_dev_inputs_marker"

# TF-M's boot_hal_cfg.h for the STM32H573I-DK turns these on, and one file of
# BL2 reads them; NO_OPTION_BYTES is the header that turns them off again.
OB_MACROS = ("TFM_ENABLE_SET_OB", "TFM_WRP_PROTECT_ENABLE", "TFM_HDP_PROTECT_ENABLE")
NO_OPTION_BYTES = os.path.join(PARTITION, "bl2_no_option_bytes.h")
BOOT_HAL_CFG = """#ifndef BOOT_HAL_CFG_H
#define BOOT_HAL_CFG_H
#define TFM_DEV_MODE
#define TFM_WRP_PROTECT_ENABLE
#define TFM_HDP_PROTECT_ENABLE
#ifdef TFM_DEV_MODE
#define TFM_ENABLE_SET_OB
#endif
#endif
"""
LOW_LEVEL_SECURITY = '#include "boot_hal_cfg.h"\n' + "".join(
    "#ifdef %s\nint uses_%s;\n#endif\n" % (m, m.lower()) for m in OB_MACROS)


def write(path, body, mode=0o644):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(body)
    os.chmod(path, mode)


def write_bl2_record(work, left):
    """The build's compile command of low_level_security.c with the header that
    turns OB_MACROS off, less its #undef of each macro in left."""
    bl2 = os.path.join(work, "bl2")
    write(os.path.join(bl2, "boot_hal_cfg.h"), BOOT_HAL_CFG)
    write(os.path.join(bl2, "low_level_security.c"), LOW_LEVEL_SECURITY)
    with open(NO_OPTION_BYTES, encoding="utf-8") as f:
        header = "".join(l for l in f if l.split() not in [["#undef", m] for m in left])
    write(os.path.join(bl2, "forced.h"), header)
    write(os.path.join(work, "build", "compile_commands.json"), json.dumps([
        {"directory": bl2, "file": "low_level_security.c",
         "command": "cc -include forced.h -I. -o x.o -c low_level_security.c"}]))


class TfmBuildTest(unittest.TestCase):
    def run_script(self, args=None, head=TFM_COMMIT, symbols=GOOD_SYMBOLS, cwd=None,
                   work_rel="work", dev=False, platform=PLATFORM, spe_config=SPE_CONFIG,
                   ob_left=(), linked=LINKED, validated=0):
        """Runs the script with PLATFORM and the case's work directory
        (after --dev-inputs when dev), whose build exported spe_config and
        left the option-byte switches ob_left on (None: no compile record),
        whose link named linked (None: no map), and cyclonedx's status."""
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = os.path.realpath(tmp.name)
        work = os.path.join(root, work_rel)
        stub = os.path.join(root, "stub")
        exe = stat.S_IRWXU
        os.makedirs(os.path.join(work, "tf-m", ".git"))
        write(os.path.join(work, "venv", "bin", "python"), OK, exe)
        write(os.path.join(work, "venv", "bin", "pip"), OK, exe)
        write(os.path.join(work, "build", "bin", "bl2.axf"), "")
        write(os.path.join(work, "build", "bin", "tfm_s.axf"), "")
        # The SBOM an earlier build left.
        write(os.path.join(work, "build", "bin", "tfm_s.cdx.json"), "stale")
        if linked is not None:
            write(os.path.join(work, "build", "bin", "tfm_s.map"), "Linker script and memory map\n\n"
                  + "".join(" .text  0x0c000000  0x10 %s\n" % i for i in linked))
        write_export(work, spe_config=spe_config)
        if ob_left is not None:
            write_bl2_record(work, ob_left)
        write(os.path.join(stub, "bin", "git"), GIT, exe)
        write(os.path.join(stub, "bin", "cmake"), CMAKE, exe)
        write(os.path.join(stub, "bin", "arm-none-eabi-gcc"), GCC, exe)
        write(os.path.join(stub, "bin", "arm-none-eabi-nm"), NM, exe)
        write(os.path.join(stub, "bin", "cyclonedx"), CYCLONEDX, exe)
        write(os.path.join(stub, "cyclonedx.status"), str(validated))
        write(os.path.join(stub, "head"), head + "\n")
        write(os.path.join(stub, "symbols"), "".join(s + "\n" for s in symbols))
        write(os.path.join(stub, "cmake.log"), "")
        write(os.path.join(stub, "git.log"), "")
        env = dict(os.environ)
        env["PATH"] = os.path.join(stub, "bin") + os.pathsep + env.get("PATH", "")
        env["STUB"] = stub
        if args is None:
            args = ["--dev-inputs"] * dev + [platform, work]
        proc = subprocess.run(["bash", SCRIPT] + args, env=env, capture_output=True,
                              text=True, timeout=60, cwd=cwd or root)
        with open(os.path.join(stub, "cmake.log"), encoding="utf-8") as f:
            cmake_calls = f.read().splitlines()
        with open(os.path.join(stub, "git.log"), encoding="utf-8") as f:
            git_calls = f.read().splitlines()
        return proc, work, cmake_calls, git_calls

    def configure(self, cmake_calls):
        """The configure call's arguments (the first cmake call)."""
        self.assertTrue(cmake_calls, "cmake was never run")
        return cmake_calls[0].split(" ")

    def test_builds_with_the_partition_and_without_attestation(self):
        proc, work, cmake_calls, _ = self.run_script()
        self.assertEqual(proc.returncode, 0, proc.stderr)
        args = self.configure(cmake_calls)
        self.assertIn("-DTFM_PLATFORM=%s" % PLATFORM, args)
        self.assertIn("-DTFM_PARTITION_INITIAL_ATTESTATION=OFF", args)
        self.assertIn("-DTFW_PARTITION_DICE=ON", args)
        self.assertIn("-DTFM_EXTRA_MANIFEST_LIST_FILES=%s"
                      % os.path.join(PARTITION, "manifest_list.yaml"), args)
        self.assertIn("-DTFM_EXTRA_PARTITION_PATHS=%s" % PARTITION, args)
        self.assertEqual(args[:4], ["-S", os.path.join(work, "tf-m"),
                                    "-B", os.path.join(work, "build")])
        self.assertEqual(cmake_calls[1:], ["--build %s -- install" % os.path.join(work, "build")])
        self.assertIn("secure image: %s" % os.path.join(work, "build", "bin", "tfm_s.axf"),
                      proc.stdout)

    def test_the_secure_image_gets_its_sbom(self):
        proc, work, _, _ = self.run_script()
        self.assertEqual(proc.returncode, 0, proc.stderr)
        sbom = os.path.join(work, "build", "bin", "tfm_s.cdx.json")
        self.assertIn("SBOM: %s\n" % sbom, proc.stdout)
        with open(sbom, encoding="utf-8") as f:
            bom = json.load(f)
        self.assertEqual([(c["name"], c["version"]) for c in bom["components"]],
                         [("arm-none-eabi-gcc", "13.2.1"), ("TF-M", pin("TFM_TAG"))])
        with open(os.path.join(REPO, "VERSION"), encoding="utf-8") as f:
            self.assertEqual(bom["metadata"]["component"]["version"], f.read().strip())
        with open(os.path.join(os.path.dirname(work), "stub", "cyclonedx.log"), encoding="utf-8") as f:
            self.assertRegex(f.read(), r"^validate .*--fail-on-errors --input-file \S+\n$")

    def test_a_secure_image_without_its_sbom_is_refused(self):
        # No map of the link, a component the table does not name, and an SBOM
        # that does not validate.
        for case, said in (({"linked": None}, "tfm_s.map"),
                           ({"linked": LINKED + ["lib/libother.a(x.o)"]}, "lib/libother.a(x.o)"),
                           ({"validated": 1}, "validated")):
            with self.subTest(case=case):
                proc, work, _, _ = self.run_script(**case)
                self.assertEqual(proc.returncode, 1, proc.stderr)
                self.assertIn(said, proc.stderr)
                self.assertIn("no SBOM of ", proc.stderr)
                self.assertNotIn("secure image:", proc.stdout)
                left = os.listdir(os.path.join(work, "build", "bin"))
                self.assertEqual([n for n in left if "cdx" in n], [])

    def test_every_secure_image_gets_the_deterministic_ecdsa_config(self):
        # #1586: the DICE partition signs ATTEST with deterministic ECDSA,
        # which profile_medium (the STM32H573I-DK's) leaves out.
        flag = "-DTFM_TF_PSA_CRYPTO_PLATFORM_EXTRA_CONFIG_PATH="
        config = os.path.join(PARTITION, "crypto_extra_config.h")
        for platform in (PLATFORM, "arm/mps2/an521"):
            with self.subTest(platform=platform):
                proc, _, cmake_calls, _ = self.run_script(platform=platform)
                self.assertEqual(proc.returncode, 0, proc.stderr)
                self.assertIn(flag + config, self.configure(cmake_calls))
        with open(config, encoding="utf-8") as f:
            self.assertRegex(f.read(), r"(?m)^#define PSA_WANT_ALG_DETERMINISTIC_ECDSA 1$")

    def test_runs_the_fwu_facts_for_a_platform_that_asks_for_firmware_update(self):
        off = SPE_CONFIG.replace(" ON)", " OFF)")
        for platform in (PLATFORM, "arm/mps2/an521"):
            with self.subTest(platform=platform):
                proc, _, _, _ = self.run_script(platform=platform)
                self.assertEqual(proc.returncode, 0, proc.stderr)
                self.assertIn("firmware update: partition on, SWAP_USING_SCRATCH", proc.stdout)
                proc, _, _, _ = self.run_script(platform=platform, spe_config=off)
                self.assertEqual(proc.returncode, 1)
                self.assertIn("TFM_PARTITION_FIRMWARE_UPDATE is OFF", proc.stderr)
                self.assertIn("the %s build cannot carry the update path" % platform, proc.stderr)
                self.assertEqual(proc.stdout, "")
        # A platform the script does not name builds without the facts.
        proc, _, _, _ = self.run_script(platform="arm/mps3/an524", spe_config=None)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertNotIn("firmware update", proc.stdout)

    def test_only_the_an521_is_given_the_firmware_update_arguments(self):
        # stm/stm32h573i_dk's own configuration turns the partition on.
        wanted = ["-DPLATFORM_HAS_FIRMWARE_UPDATE_SUPPORT=ON",
                  "-DTFM_PARTITION_FIRMWARE_UPDATE=ON",
                  "-DTFM_FWU_BOOTLOADER_LIB=mcuboot",
                  "-DTFM_CONFIG_FWU_MAX_WRITE_SIZE=1024",
                  "-DTFM_CONFIG_FWU_MAX_MANIFEST_SIZE=0",
                  "-DMCUBOOT_DATA_SHARING=ON",
                  "-DMCUBOOT_UPGRADE_STRATEGY=SWAP_USING_SCRATCH"]
        for platform, extra in (("arm/mps2/an521", wanted), (PLATFORM, []),
                                ("arm/mps3/an524", [])):
            with self.subTest(platform=platform):
                _, _, cmake_calls, _ = self.run_script(platform=platform)
                got = [a for a in self.configure(cmake_calls)
                       if re.search(r"FWU|FIRMWARE_UPDATE|MCUBOOT", a)]
                self.assertEqual(got, extra)

    def test_the_boards_bl2_programs_no_option_byte(self):
        injected = os.path.join(os.path.realpath(REPO), "scripts", "tfm-bl2-no-option-bytes.cmake")
        for platform, extra in ((PLATFORM, ["-DCMAKE_PROJECT_INCLUDE=" + injected]),
                                ("arm/mps2/an521", []), ("arm/mps3/an524", [])):
            with self.subTest(platform=platform):
                # Only the board's build is asked: the others leave no record.
                proc, _, cmake_calls, _ = self.run_script(
                    platform=platform, ob_left=() if extra else None)
                self.assertEqual(proc.returncode, 0, proc.stderr)
                got = [a for a in self.configure(cmake_calls) if "PROJECT_INCLUDE" in a]
                self.assertEqual(got, extra)
                # Said for that BL2 alone.
                self.assertEqual("DEVELOPMENT BL2: it programs no option byte" in proc.stdout, bool(extra))
        with open(injected, encoding="utf-8") as f:
            self.assertIn(os.path.basename(NO_OPTION_BYTES), f.read())

    def test_a_bl2_with_an_option_byte_switch_left_on_is_refused(self):
        for macro in OB_MACROS:
            with self.subTest(macro=macro):
                proc, _, _, _ = self.run_script(ob_left=(macro,))
                self.assertEqual(proc.returncode, 1)
                self.assertIn("does not show a build without %s\n" % macro, proc.stderr)
                self.assertIn("the %s build's BL2 programs option bytes" % PLATFORM, proc.stderr)
                self.assertNotIn("secure image:", proc.stdout)

    def test_a_bl2_the_build_did_not_record_is_refused(self):
        proc, _, _, _ = self.run_script(ob_left=None)
        self.assertEqual(proc.returncode, 1)
        for macro in OB_MACROS:
            self.assertIn(macro, proc.stderr)
        self.assertIn("the configuration is unknown", proc.stderr)
        self.assertNotIn("secure image:", proc.stdout)

    def test_the_extra_paths_are_the_partition_in_the_tree(self):
        for name in ("manifest_list.yaml", "tfw_dice.yaml", "CMakeLists.txt"):
            self.assertTrue(os.path.isfile(os.path.join(PARTITION, name)), name)

    def test_the_manifests_parse_and_the_list_names_the_manifest(self):
        def load(name):
            # TF-M's manifests: a comment header, then JSON (a YAML subset).
            with open(os.path.join(PARTITION, name), encoding="utf-8") as f:
                return json.loads("".join(l for l in f if not l.startswith("#")))
        entry = load("manifest_list.yaml")["manifest_list"][0]
        self.assertEqual(entry["manifest"], "tfw_dice.yaml")
        self.assertEqual(entry["conditional"], "TFW_PARTITION_DICE")
        self.assertEqual(load("tfw_dice.yaml")["entry_point"], "tfw_dice_partition_main")

    def test_the_manifest_is_dice_psa_hs_service(self):
        with open(os.path.join(REPO, "include", "tfw", "dice_psa.h"), encoding="utf-8") as f:
            header = f.read()
        with open(os.path.join(PARTITION, "tfw_dice.yaml"), encoding="utf-8") as f:
            manifest = f.read()
        sid = re.search(r"#define TFW_DICE_PSA_SID\s+(0x[0-9A-Fa-f]+)u", header).group(1)
        version = re.search(r"#define TFW_DICE_PSA_VERSION\s+(\d+)u", header).group(1)
        self.assertIn('"sid": "%s"' % sid, manifest)
        self.assertIn('"version": %s,' % version, manifest)
        self.assertIn('"type": "APPLICATION-ROT"', manifest)
        deps = re.search(r'"dependencies": \[([^\]]*)\]', manifest).group(1)
        self.assertEqual(re.findall(r'"(\w+)"', deps), ["TFM_CRYPTO"])

    def test_wrong_pinned_commit_stops_before_cmake(self):
        other = "1" * 40
        proc, _, cmake_calls, _ = self.run_script(head=other)
        self.assertEqual(proc.returncode, 1)
        self.assertIn("is %s, pinned %s" % (other, TFM_COMMIT), proc.stderr)
        self.assertEqual(cmake_calls, [])
        self.assertEqual(proc.stdout, "")

    def test_a_work_dir_inside_the_tree_is_refused_and_not_created(self):
        inside = os.path.join(REPO, "build", "tfm-build-test-never-created")
        proc, _, cmake_calls, git_calls = self.run_script(args=[PLATFORM, inside])
        self.assertEqual(proc.returncode, 1)
        self.assertIn("inside the tree", proc.stderr)
        self.assertFalse(os.path.exists(inside))
        self.assertEqual((cmake_calls, git_calls), ([], []))

    def test_a_relative_work_dir_inside_the_tree_is_refused(self):
        proc, _, cmake_calls, _ = self.run_script(args=[PLATFORM, "scripts/../build/x"],
                                                  cwd=REPO)
        self.assertEqual(proc.returncode, 1)
        self.assertIn("inside the tree", proc.stderr)
        self.assertEqual(cmake_calls, [])

    def test_a_relative_work_dir_reaches_git_and_cmake_absolute(self):
        # Run from the temporary root, naming the work directory relatively.
        proc, work, cmake_calls, git_calls = self.run_script(args=[PLATFORM, "rel/work"],
                                                             work_rel="rel/work")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual(git_calls[0], "-C %s rev-parse HEAD" % os.path.join(work, "tf-m"))
        self.assertEqual(self.configure(cmake_calls)[1], os.path.join(work, "tf-m"))

    def test_no_platform_is_a_usage_error(self):
        proc, _, cmake_calls, git_calls = self.run_script(args=[])
        self.assertEqual(proc.returncode, 1)
        self.assertIn("usage", proc.stderr)
        self.assertEqual((cmake_calls, git_calls), ([], []))

    def test_secure_image_without_the_partition_is_refused(self):
        proc, _, _, _ = self.run_script(symbols=GOOD_SYMBOLS[1:])
        self.assertEqual(proc.returncode, 1)
        self.assertIn("the DICE partition is not in", proc.stderr)

    def test_forbidden_symbols_are_refused(self):
        for sym in ["0c003000 T uECC_sign", "0c003000 T tfw_sha256",
                    "0c003000 T tfw_sha256_update", "0c003000 T tfw_hmac_sha256",
                    "0c003000 T tfm_attest_init", "0c003000 T initial_attest_get_token"]:
            with self.subTest(sym=sym):
                proc, _, _, _ = self.run_script(symbols=GOOD_SYMBOLS + [sym])
                self.assertEqual(proc.returncode, 1, proc.stderr)
                self.assertIn("links %s" % sym.split(" ")[2], proc.stderr)
                self.assertEqual(proc.stdout, "")

    def test_a_plain_build_has_no_dev_inputs(self):
        proc, _, cmake_calls, _ = self.run_script()
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("-DTFW_DICE_DEV_INPUTS=OFF", self.configure(cmake_calls))
        self.assertNotIn("DEVELOPMENT IMAGE", proc.stdout)
        self.assertIn("DICE inputs: none", proc.stdout)

    def test_a_plain_build_with_the_dev_marker_is_refused(self):
        proc, _, _, _ = self.run_script(symbols=GOOD_SYMBOLS + [DEV_MARKER])
        self.assertEqual(proc.returncode, 1)
        self.assertIn("carries the fixed test DICE inputs", proc.stderr)
        self.assertEqual(proc.stdout, "")

    def test_a_dev_build_asks_for_dev_inputs_and_says_so(self):
        proc, work, cmake_calls, _ = self.run_script(symbols=GOOD_SYMBOLS + [DEV_MARKER],
                                                     dev=True)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        args = self.configure(cmake_calls)
        self.assertIn("-DTFW_DICE_DEV_INPUTS=ON", args)
        self.assertEqual(args[1], os.path.join(work, "tf-m"))
        self.assertIn("DEVELOPMENT IMAGE", proc.stdout)

    def test_a_dev_build_without_the_dev_marker_is_refused(self):
        proc, _, _, _ = self.run_script(dev=True)
        self.assertEqual(proc.returncode, 1)
        self.assertIn("has no tfw_dice_dev_inputs_marker", proc.stderr)
        self.assertEqual(proc.stdout, "")

    def test_dev_inputs_without_a_platform_is_a_usage_error(self):
        proc, _, cmake_calls, _ = self.run_script(args=["--dev-inputs"])
        self.assertEqual(proc.returncode, 1)
        self.assertIn("usage: tfm-build.sh [--dev-inputs]", proc.stderr)
        self.assertEqual(cmake_calls, [])


if __name__ == "__main__":
    unittest.main()
