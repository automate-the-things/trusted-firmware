# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Tests for mk/arch/esp32-targets.mk's make logic (make scripts-test).

Through a dry run (make -n) of the targets themselves, so they need no ESP-IDF
and no QEMU: esp32-qemu-test runs esp32-qemu-test-esp32c3 to the end before it
starts esp32-qemu-test-esp32, neither backgrounded, so neither QEMU starves the
other on a shared runner (#319), and the esp32 run still runs when esp32c3's
fails. Each machine's target builds the images its qemu_test.py run boots, and
ESP_QEMU_PART narrows a run to some of its parts: CI's ESP32 QEMU Test legs,
whose union is the whole of esp32-qemu-test (#1535)."""

import os
import re
import shutil
import subprocess
import tempfile
import unittest

from test_ci_workflow_text import load

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CI = os.path.join(REPO, ".github", "workflows", "ci.yml")

QEMU_TEST = "test/integration/esp32/qemu_test.py"
# Every part of qemu_test.py's --part, per machine: the esp32 has no
# provisioning image (none tier).
OTA_PARTS = {"ota", "ota-rounds", "ota-confirm"}
MACHINE_PARTS = {"esp32c3": OTA_PARTS | {"gate", "prov"}, "esp32": OTA_PARTS | {"gate"}}


def make(*args):
    """Run make in the repository, quietly; return (rc, stdout + stderr)."""
    p = subprocess.run(
        ["make", "-s", "--no-print-directory", *args],
        cwd=REPO, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        check=False)
    return p.returncode, p.stdout


def dry_run(target="esp32-qemu-test", *args):
    """The dry run's lines, each shell command on one line."""
    rc, out = make("-n", target, *args)
    if rc != 0:
        raise AssertionError(f"make -n {target} {' '.join(args)}: {out}")
    return out.replace("\\\n", " ").splitlines()


def qemu_commands(target="esp32-qemu-test", *args):
    """Each shell command of the dry run that runs qemu_test.py, in order."""
    return [c for c in dry_run(target, *args) if QEMU_TEST in c]


def qemu_runs(target="esp32-qemu-test", *args):
    """Each qemu_test.py run of the dry run: {machine: [its arguments]}."""
    runs = {}
    for command in qemu_commands(target, *args):
        argv = command.split(QEMU_TEST, 1)[1].split()
        runs[argv[1]] = argv
    return runs


# The operator session's build, in a directory of its own: the board's image
# keeps the open gate, and ESP_OUT does not name the feature.
OPSESS = ("BOARD_FEATURES_ON=AUTH_SESSION "
          "ESP_OUT=build/esp32/esp32-qemu-esp32c3-hmac-p256-auth_session")


def operator_key():
    """The operator public key x||y the provisioning image's block is baked with."""
    with open(os.path.join(REPO, "mk", "arch", "esp32-targets.mk"), encoding="utf-8") as f:
        return re.search(r"^ESP_QEMU_OPERATOR := ([0-9a-f]{128})$", f.read(), re.M).group(1)


def build_lines(target="esp32-qemu-test", *args):
    """The esp32-build sub-make lines of the dry run, their variables split."""
    return [line.split()[3:] for line in dry_run(target, *args)
            if re.match(r"\S*make --no-print-directory esp32-build ", line)]


class Esp32QemuTestRunsOneMachineAtATime(unittest.TestCase):

    def test_esp32c3_runs_before_esp32(self):
        runs = [c.split(QEMU_TEST, 1)[1].split()[1] for c in qemu_commands()]
        self.assertEqual(runs, ["esp32c3", "esp32"])

    def test_each_machine_target_runs_and_each_failure_is_kept(self):
        tops = [c for c in dry_run() if c.startswith("rc=0;")]
        self.assertEqual(len(tops), 1, tops)
        self.assertRegex(
            tops[0],
            r"rc=0; \S*make --no-print-directory esp32-qemu-test-esp32c3 \|\| rc=1; +"
            r"\S*make --no-print-directory esp32-qemu-test-esp32 \|\| rc=1; +exit \$rc$")

    def test_no_run_is_backgrounded(self):
        for command in qemu_commands() + [c for c in dry_run() if "rc=0;" in c]:
            with self.subTest(command=command[:60]):
                self.assertNotRegex(command, r"(?<![&|>])&(?![&>])")
                self.assertNotRegex(command, r"\bwait\b")

    def test_each_machine_target_runs_its_machine_alone(self):
        for machine in MACHINE_PARTS:
            with self.subTest(machine=machine):
                self.assertEqual(list(qemu_runs(f"esp32-qemu-test-{machine}")), [machine])

    def test_each_run_checks_the_qemu_version_first(self):
        for machine in MACHINE_PARTS:
            with self.subTest(machine=machine):
                lines = dry_run(f"esp32-qemu-test-{machine}")
                check = [i for i, c in enumerate(lines) if "qemu-system-riscv32 --version" in c]
                run = [i for i, c in enumerate(lines) if QEMU_TEST in c]
                self.assertEqual(len(check), 1, lines)
                self.assertLess(check[0], run[0])


class Esp32QemuTestBootsTheExampleApplication(unittest.TestCase):
    """The esp32c3 run boots the example application's image (qemu_test.py's
    step 7): its build directory is the sixth argument, and only the plain
    esp32c3 build keeps ESP_APP_EXAMPLE, so that image is built. The
    esp32-qemu-test job runs on no PR, so these hold it on a PR."""

    def test_esp32c3_run_gets_the_example_build_directory(self):
        rc, image = make("app-image", "APP_DIR=test/app/example",
                         "BOARD=esp32-qemu", "ESP_TARGET=esp32c3")
        self.assertEqual(rc, 0, image)
        want = os.path.dirname(os.path.dirname(image.strip()))
        self.assertTrue(want.endswith("-esp32c3-hmac-p256-app-heartbeat"), want)
        args = qemu_runs()["esp32c3"]
        self.assertEqual(len(args), 7, args)
        self.assertEqual(args[5], want)

    def test_esp32c3_run_gets_the_operator_session_build_directory(self):
        self.assertEqual("ESP_OUT=" + qemu_runs()["esp32c3"][6], OPSESS.split()[1])

    def test_the_operator_key_reaches_the_platform_block(self):
        args = ("BOARD=esp32-qemu", "ESP_TARGET=esp32c3", "ESP_APP_EXAMPLE=0")
        bakes = [[c for c in dry_run("esp32-build", *args, *extra) if "--bake-eeprom" in c]
                 for extra in ((), ("OPERATOR_PUBKEY=ab",))]
        self.assertEqual([len(b) for b in bakes], [1, 1], bakes)
        self.assertNotIn("--operator-pubkey", bakes[0][0])
        self.assertIn(" --operator-pubkey ab --out ", bakes[1][0])

    def test_the_image_gets_its_sbom_from_its_own_link(self):
        out = "build/esp32/sbom-test"
        lines = dry_run("esp32-build", "BOARD=esp32-qemu", "ESP_TARGET=esp32c3",
                        "ESP_APP_EXAMPLE=0", "ESP_OUT=" + out)
        steps = [i for i, c in enumerate(lines) if "scripts/sbom_firmware.py" in c]
        self.assertEqual(len(steps), 1, lines)
        step = lines[steps[0]]
        self.assertIn(f'--build esp_idf --map "{out}/idf/trusted-firmware.map" --own libmain.a ', step)
        # The compiler is the one ESP-IDF names in its project description: a toolchain
        # file sets it, so CMakeCache.txt has no line for it.
        path = f"{out}/idf/project_description.json"
        find = re.search(r"cc=\$\((sed .*?" + re.escape(path) + r")\);", step)[1]
        with tempfile.TemporaryDirectory() as d:
            described = os.path.join(d, "project_description.json")
            with open(described, "w") as f:
                f.write('{\n    "target":             "esp32c3",\n'
                        '    "c_compiler":         "/opt/esp/bin/riscv32-esp-elf-gcc",\n'
                        '    "min_rev":            "3"\n}\n')
            cc = subprocess.run(["sh", "-c", find.replace(path, described)],
                                capture_output=True, text=True, check=True).stdout
        self.assertEqual(cc, "/opt/esp/bin/riscv32-esp-elf-gcc\n")
        self.assertRegex(step, rf'mv -fT \S+ "{out}/trusted-firmware\.cdx\.json"')
        # The sources idf.py compiles into libmain.a, a vendored tree's among them.
        built = next(i for i, c in enumerate(lines) if c.startswith("idf.py ") and " build " in c)
        given = re.search(r'-DTFW_SRCS="([^"]*)"', lines[built])[1].split(";")
        self.assertEqual(re.findall(r"--source (\S+)", step), given)
        self.assertTrue([s for s in given if "/third_party/" in s], given)
        # The SBOM of an earlier build goes before the build, so one that fails leaves none.
        stale = [i for i, c in enumerate(lines)
                 if c.startswith("rm -f ") and f"{out}/trusted-firmware.cdx.json" in c]
        self.assertEqual(len(stale), 1, lines)
        self.assertLess(stale[0], built)
        self.assertLess(built, steps[0])

    def test_esp32_run_gets_no_prov_or_app_directory(self):
        args = qemu_runs()["esp32"]
        self.assertEqual(len(args), 4, args)

    def test_only_the_plain_esp32c3_build_keeps_the_example(self):
        builds = {" ".join(v for v in line if v != "ESP_APP_EXAMPLE=0"): line
                  for line in build_lines()}
        operator = operator_key()
        want = {
            "BOARD=esp32-qemu ESP_TARGET=esp32c3": False,
            f"BOARD=esp32-qemu ESP_TARGET=esp32c3 PROVISION=1 OPERATOR_PUBKEY={operator}": True,
            f"BOARD=esp32-qemu ESP_TARGET=esp32c3 {OPSESS}": True,
            "BOARD=esp32-qemu ESP_TARGET=esp32": True,
        }
        self.assertEqual(sorted(builds), sorted(want))
        for key, skips in want.items():
            with self.subTest(build=key):
                self.assertEqual("ESP_APP_EXAMPLE=0" in builds[key], skips)


class Esp32QemuParts(unittest.TestCase):
    """ESP_QEMU_PART: qemu_test.py's --part, and only the images the parts
    boot. With none, every part and every image, as before #1535."""

    def builds(self, machine, part):
        return sorted(" ".join(line) for line in
                      build_lines(f"esp32-qemu-test-{machine}", f"ESP_QEMU_PART={part}"))

    def test_no_part_passes_no_selector(self):
        for command in qemu_commands():
            self.assertNotIn("--part", command)

    def test_the_part_reaches_the_run(self):
        for machine, parts in MACHINE_PARTS.items():
            for part in sorted(parts) + ["ota,gate"]:
                with self.subTest(machine=machine, part=part):
                    args = qemu_runs(f"esp32-qemu-test-{machine}", f"ESP_QEMU_PART={part}")[machine]
                    self.assertEqual(args[-1], f"--part={part}")

    def test_each_part_builds_the_images_it_boots(self):
        c3 = "BOARD=esp32-qemu ESP_TARGET=esp32c3"
        want = {
            ("esp32c3", "ota"): [f"{c3} ESP_APP_EXAMPLE=0"],
            ("esp32c3", "gate"): [c3],
            ("esp32c3", "prov"): [f"{c3} ESP_APP_EXAMPLE=0",
                                  f"{c3} PROVISION=1 ESP_APP_EXAMPLE=0 OPERATOR_PUBKEY={operator_key()}",
                                  f"{c3} {OPSESS.replace(' ', ' ESP_APP_EXAMPLE=0 ', 1)}"],
            ("esp32", "ota"): ["BOARD=esp32-qemu ESP_TARGET=esp32 ESP_APP_EXAMPLE=0"],
            ("esp32c3", "ota-rounds"): [f"{c3} ESP_APP_EXAMPLE=0"],
            ("esp32c3", "ota-confirm"): [f"{c3} ESP_APP_EXAMPLE=0"],
            ("esp32", "ota-rounds"): ["BOARD=esp32-qemu ESP_TARGET=esp32 ESP_APP_EXAMPLE=0"],
            ("esp32", "ota-confirm"): ["BOARD=esp32-qemu ESP_TARGET=esp32 ESP_APP_EXAMPLE=0"],
            ("esp32", "gate"): ["BOARD=esp32-qemu ESP_TARGET=esp32 ESP_APP_EXAMPLE=0"],
        }
        for (machine, part), builds in want.items():
            with self.subTest(machine=machine, part=part):
                self.assertEqual(self.builds(machine, part), sorted(builds))


class Esp32QemuJobLegs(unittest.TestCase):
    """CI's ESP32 QEMU Test job is a matrix of legs (#1535): one machine and
    one part each, whose union runs every part of both machines, so nothing
    make esp32-qemu-test proves is dropped; and one leg's failure leaves the
    others running."""

    def job(self):
        return load(CI)["jobs"]["esp32-qemu-test"]

    def test_the_legs_cover_every_part_of_every_machine_once(self):
        legs = self.job()["strategy"]["matrix"]["include"]
        got = {}
        for leg in legs:
            self.assertIn(leg["target"], MACHINE_PARTS, leg)
            self.assertIn(leg["part"], MACHINE_PARTS[leg["target"]], leg)
            got.setdefault(leg["target"], []).append(leg["part"])
        self.assertEqual({m: sorted(p) for m, p in got.items()},
                         {m: sorted(p) for m, p in MACHINE_PARTS.items()})

    def test_no_leg_stops_another(self):
        self.assertEqual(str(self.job()["strategy"]["fail-fast"]).lower(), "false")

    def test_each_leg_runs_its_machine_and_part(self):
        runs = [s["run"] for s in self.job()["steps"]
                if "esp32-qemu-test" in str(s.get("run", ""))]
        self.assertEqual(len(runs), 1, runs)
        self.assertIn("make esp32-qemu-test-${{ matrix.target }} ESP_QEMU_PART=${{ matrix.part }}",
                      runs[0])

    def test_each_leg_builds_an_image_tag_of_its_own(self):
        bid = self.job()["env"]["IMAGE_BUILD_ID"]
        self.assertIn("${{ matrix.target }}", bid)
        self.assertIn("${{ matrix.part }}", bid)


MAIN_CMAKE = "mk/arch/esp32/main/CMakeLists.txt"
STATIC_IP_IF = "if(CONFIG_TFW_ETH_STATIC_IP)"


def static_address_check():
    """The block of MAIN_CMAKE from STATIC_IP_IF to its matching endif()."""
    with open(os.path.join(REPO, MAIN_CMAKE), encoding="utf-8") as f:
        lines = f.read().splitlines()
    starts = [i for i, line in enumerate(lines) if line.strip() == STATIC_IP_IF]
    if len(starts) != 1:
        raise AssertionError(f"want one {STATIC_IP_IF} in {MAIN_CMAKE}, "
                             f"got {len(starts)}")
    depth = 0
    for i in range(starts[0], len(lines)):
        stripped = lines[i].strip()
        if re.match(r"if\s*\(", stripped):
            depth += 1
        elif re.match(r"endif\s*\(", stripped):
            depth -= 1
            if depth == 0:
                return "\n".join(lines[starts[0]:i + 1]) + "\n"
    raise AssertionError(f"{STATIC_IP_IF} in {MAIN_CMAKE} has no endif()")


def run_static_address_check(ip="192.0.2.10", netmask="255.255.255.0",
                             gateway="192.0.2.1"):
    """Run the check in cmake -P with these knobs; return (rc, output)."""
    with tempfile.TemporaryDirectory() as tmp:
        script = os.path.join(tmp, "check.cmake")
        with open(script, "w", encoding="utf-8") as f:
            f.write(static_address_check())
        p = subprocess.run(
            ["cmake", "-DCONFIG_TFW_ETH_STATIC_IP=1",
             f"-DCONFIG_TFW_ETH_IP_ADDR={ip}",
             f"-DCONFIG_TFW_ETH_NETMASK={netmask}",
             f"-DCONFIG_TFW_ETH_GATEWAY={gateway}", "-P", script],
            cwd=tmp, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            text=True, check=False)
    return p.returncode, p.stdout


@unittest.skipUnless(shutil.which("cmake"), "cmake is not on PATH")
class Esp32StaticAddressIsChecked(unittest.TestCase):
    """The configure-time check of the static address knobs: src/hal/esp32/
    hal_eth.c relies on it to refuse anything lwIP would not read as the
    address the operator wrote."""

    def assert_refused(self, knob, **knobs):
        rc, out = run_static_address_check(**knobs)
        self.assertNotEqual(rc, 0, out)
        self.assertIn(f"CONFIG_{knob}", out)

    def test_dotted_quads_are_accepted(self):
        for ip in ("192.0.2.10", "0.0.0.0", "255.255.255.255"):
            with self.subTest(ip=ip):
                rc, out = run_static_address_check(ip=ip)
                self.assertEqual(rc, 0, out)

    def test_a_value_that_is_not_a_dotted_quad_is_refused(self):
        for ip in ("192.0.2.256", "1.2.3", "192.0.2.x"):
            with self.subTest(ip=ip):
                self.assert_refused("TFW_ETH_IP_ADDR", ip=ip)

    def test_a_leading_zero_in_the_address_is_refused(self):
        # lwIP's ip4addr_aton reads 010 as octal 8 and refuses 08.
        for ip in ("192.0.2.010", "192.0.2.08", "010.0.2.1"):
            with self.subTest(ip=ip):
                self.assert_refused("TFW_ETH_IP_ADDR", ip=ip)

    def test_a_leading_zero_in_the_netmask_is_refused(self):
        self.assert_refused("TFW_ETH_NETMASK", netmask="255.255.255.000")

    def test_a_leading_zero_in_the_gateway_is_refused(self):
        self.assert_refused("TFW_ETH_GATEWAY", gateway="192.0.2.01")


if __name__ == "__main__":
    unittest.main()
