# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The ESP32 port (SPEC row esp32), held on the host. CI has no ESP-IDF, so
# nothing in `make ci` compiles or links src/hal/esp32/ or boot/hal/esp32/ for
# a part: a function added to include/tfw/hal.h that the mock and the AVR HAL
# implement passes every gate and breaks only `make esp32-build`, on a bench.
# These tests read the port's two object lists as the build hands them over
# and check, as text, what the link would:
#
#   - the image: mk/firmware.mk's FW_SRCS plus ARCH_EXTRA_SRCS, which
#     esp32-build passes to ESP-IDF as TFW_SRCS, taken from `make -n`
#     for every ESP32 board, target and provisioning image;
#   - layer 0: the bootloader component's SRCS, in
#     boot/hal/esp32/bootloader_components/main/CMakeLists.txt.
#
# Each list names only files that exist, together they name every file of the
# port, and every tfw_ function a listed file calls is defined by a listed
# file or inline in a header. And ESP-IDF stays behind the HAL, the boot HAL
# and the ESP32 board profiles: no other file includes an ESP-IDF header or
# names an ESP-IDF type, which `make lint-arch-leak` enforces and these tests
# drive. Each check also runs on a plant in a throwaway tree,
# so a check that finds nothing is known to be able to find something.

import glob
import hashlib
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

HAL_DIR = "src/hal/esp32"
BOOT_HAL_DIR = "boot/hal/esp32"
L0_CMAKE = BOOT_HAL_DIR + "/bootloader_components/main/CMakeLists.txt"
ARCH_MK = "mk/arch/esp32.mk"
# Layer 0's floor record parser and its read of the eFuse secure version, the
# two boot/hal files the application links (ARCH_OTA_SRCS): they read the
# floors; the writer stays layer 0's.
L0_FLOOR_READERS = (BOOT_HAL_DIR + "/l0_floor.c", BOOT_HAL_DIR + "/l0_floor_fuse.c")

# The layer-0 verify each board's ESP_L0_VERIFY selects, and the generated key
# slot, which esp32-build writes from boot/verify/p256_key_slot.c's.
L0_VERIFY = {
    "p256-rom": ["boot/hal/esp32/verify_p256_rom.c"],
    "p256-soft": ["boot/verify/verify_p256_soft.c", "boot/hal/esp32/verify_digest_soft.c"],
}
L0_KEY_SLOT = "boot/verify/p256_key_slot.c"

# ESP-IDF's headers, by the prefix of the name the port includes them by: the
# prefixes of ARCH_LEAK_ESP_INC in mk/host.mk, each planted below.
ESP_IDF_HEADERS = ("esp_", "driver/", "freertos/", "lwip/", "bootloader_", "soc/",
                   "rom/", "hal/", "sdkconfig.h")
# The C library's, which every architecture has.
LIBC_HEADERS = {"stdint.h", "stddef.h", "stdbool.h", "string.h", "errno.h", "fcntl.h",
                "sys/reent.h"}

INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*[<"]([^>"]+)[>"]', re.M)
DEFINITION = re.compile(r"^(?![#\s])[^;{}()\n]*?\b(tfw_\w+)\s*\([^;{}]*?\)\s*\{", re.M)
CALL = re.compile(r"\b(tfw_\w+)\s*\(")
MACRO = re.compile(r"^[ \t]*#[ \t]*define[ \t]+(tfw_\w+)", re.M)
ARCH_LINE = re.compile(r"^ARCH\s*:?=\s*esp32\s*$", re.M)
TARGETS_LINE = re.compile(r"^ESP_TARGETS\s*:?=\s*(.+?)\s*$", re.M)


def read(root, path):
    with open(os.path.join(root, path), encoding="utf-8") as f:
        return f.read()


def strip_c(text):
    """Comments and string literals blanked, line numbers kept."""
    text = re.sub(r"/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m.group(0)), text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return re.sub(r'"(?:\\.|[^"\\\n])*"', '""', text)


def file_scope_lines(text):
    """Declaration lines: at column 0 and not a preprocessor line."""
    return [l for l in text.splitlines() if l[:1] and not l[:1].isspace() and l[0] != "#"]


def body_lines(text):
    return [l for l in text.splitlines() if not l[:1] or l[:1].isspace() or l[0] == "#"]


def c_files(root, top):
    out = []
    for path in glob.glob(os.path.join(root, top, "**", "*.[ch]"), recursive=True):
        out.append(os.path.relpath(path, root))
    return sorted(out)


def esp32_boards(root):
    """{board: [target, ...]} for every boards/*/profile.mk that says ARCH := esp32."""
    boards = {}
    for prof in sorted(glob.glob(os.path.join(root, "boards", "*", "profile.mk"))):
        with open(prof, encoding="utf-8") as f:
            text = f.read()
        if ARCH_LINE.search(text):
            m = TARGETS_LINE.search(text)
            boards[os.path.basename(os.path.dirname(prof))] = m.group(1).split() if m else []
    return boards


def make_env():
    env = dict(os.environ)
    for k in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES"):
        env.pop(k, None)
    return env


def image_srcs(board, target, provision):
    """(tier, sources) esp32-build hands ESP-IDF, from a dry run that needs no ESP-IDF."""
    args = ["make", "--no-print-directory", "-n", "esp32-build", "BOARD=" + board,
            "ESP_TARGET=" + target]
    if provision:
        args.append("PROVISION=1")
    run = subprocess.run(args, cwd=ROOT, env=make_env(), capture_output=True, text=True)
    if run.returncode != 0:
        raise AssertionError("%s: rc %d\n%s" % (" ".join(args), run.returncode, run.stderr[-2000:]))
    srcs = re.search(r'-DTFW_SRCS="([^"]*)"', run.stdout)
    out = re.search(r"/esp32/%s-%s-([a-z0-9-]+?)(-prov)?/idf\b" % (re.escape(board), re.escape(target)),
                    run.stdout)
    if not srcs or not out:
        raise AssertionError("%s printed no TFW_SRCS or build directory" % " ".join(args))
    return out.group(1), [os.path.relpath(p, ROOT) for p in srcs.group(1).split(";")]


def provisioning_tiers(root):
    return set(re.findall(r"^ARCH_PROV_SRCS_([a-z0-9-]+)\s*:?=", read(root, ARCH_MK), re.M))


def l0_listed(root):
    return re.findall(r'"\$\{TFW_ROOT\}/([^"]+\.c)"', read(root, L0_CMAKE))


def l0_srcs(root, verify):
    every_verify = {f for files in L0_VERIFY.values() for f in files}
    return [f for f in l0_listed(root) if f not in every_verify] + L0_VERIFY[verify] + [L0_KEY_SLOT]


def headers(root):
    out = c_files(root, "include") + c_files(root, "boot") + c_files(root, "src")
    return [h for h in out if h.endswith(".h") and "/third_party/" not in h]


def unresolved_calls(root, srcs):
    """tfw_ functions declared in a header and called in srcs that no file of srcs defines."""
    declared, inline, macros = set(), set(), set()
    for h in headers(root):
        raw = read(root, h)
        text = strip_c(raw)
        for line in file_scope_lines(text):
            declared.update(CALL.findall(line))
        inline.update(DEFINITION.findall(text))
        macros.update(MACRO.findall(raw))
    called, defined = set(), set()
    for f in srcs:
        text = strip_c(read(root, f))
        for line in body_lines(text):
            called.update(CALL.findall(line))
        defined.update(DEFINITION.findall(text))
    return sorted((called & declared) - macros - defined - inline)


def arch_leak_files(root):
    """The files `make lint-arch-leak` reports as ESP-IDF leaks in the tree at root."""
    run = subprocess.run(["make", "--no-print-directory", "lint-arch-leak", "ARCH_LEAK_ROOT=" + root],
                         cwd=ROOT, env=make_env(), capture_output=True, text=True)
    files = sorted({l.split(":")[0] for l in run.stdout.splitlines() if l.endswith(": arch-leak (ESP-IDF)")})
    if run.returncode != 0 and not files:
        # A failure that names no ESP-IDF file failed for another reason; say which.
        raise AssertionError("make lint-arch-leak exited %d\n--- stdout\n%s--- stderr\n%s"
                             % (run.returncode, run.stdout, run.stderr))
    return run.returncode, files


class ImageObjectList(unittest.TestCase):
    """The application image's sources, as esp32-build passes them to ESP-IDF."""

    @classmethod
    def setUpClass(cls):
        cls.images = {}
        prov = provisioning_tiers(ROOT)
        for board, targets in esp32_boards(ROOT).items():
            for target in targets:
                tier, srcs = image_srcs(board, target, False)
                cls.images[(board, target, tier)] = srcs
                if tier in prov:
                    cls.images[(board, target, tier + "-prov")] = image_srcs(board, target, True)[1]

    def test_both_isas_have_an_image(self):
        # The row's parts: Xtensa (the ESP32) and RISC-V (the C3, the P4).
        targets = {t for (_, t, _) in self.images}
        self.assertIn("esp32", targets)
        self.assertTrue(targets & {"esp32c3", "esp32p4"}, targets)

    def test_every_listed_file_exists(self):
        for image, srcs in self.images.items():
            for f in srcs:
                self.assertTrue(os.path.isfile(os.path.join(ROOT, f)), "%s lists %s" % (image, f))

    def test_every_hal_file_is_in_an_image(self):
        listed = {f for srcs in self.images.values() for f in srcs}
        for f in c_files(ROOT, HAL_DIR):
            if f.endswith(".c"):
                self.assertIn(f, listed, "no ESP32 image links " + f)

    def test_no_image_links_another_hal_or_a_test_file(self):
        for image, srcs in self.images.items():
            for f in srcs:
                self.assertFalse(f.startswith("src/hal/") and not f.startswith(HAL_DIR + "/"),
                                 "%s links %s" % (image, f))
                # Layer 0's two floor reads are shared with the
                # application (#52, mk/arch/esp32.mk); its flash writer,
                # l0_floor_store.c, and every other boot/hal file stay out.
                if f in L0_FLOOR_READERS:
                    continue
                self.assertFalse(f.startswith(("test/", "boot/hal/")), "%s links %s" % (image, f))

    def test_the_application_links_no_floor_writer(self):
        for image, srcs in self.images.items():
            self.assertNotIn("boot/hal/esp32/l0_floor_store.c", srcs, image)

    def test_every_called_function_is_defined(self):
        for image, srcs in self.images.items():
            self.assertEqual([], unresolved_calls(ROOT, srcs), "%s would not link" % (image,))

    def test_a_dropped_hal_file_is_found(self):
        srcs = next(iter(self.images.values()))
        dropped = [f for f in srcs if f != HAL_DIR + "/hal_gpio.c"]
        self.assertNotEqual(srcs, dropped)
        self.assertIn("tfw_hal_gpio_write", unresolved_calls(ROOT, dropped))

    def test_a_hal_function_the_port_lacks_is_found(self):
        # src/core/ota_prev.c reads the AVR's program flash, which this port
        # does not implement; an image that linked it would not link.
        srcs = next(iter(self.images.values())) + ["src/core/ota_prev.c"]
        self.assertIn("tfw_hal_flash_read", unresolved_calls(ROOT, srcs))


class LayerZeroObjectList(unittest.TestCase):
    """The bootloader component's sources, in its CMakeLists.txt."""

    def test_every_listed_file_exists(self):
        for f in l0_listed(ROOT) + [L0_KEY_SLOT]:
            self.assertTrue(os.path.isfile(os.path.join(ROOT, f)), L0_CMAKE + " lists " + f)

    def test_every_verify_is_listed(self):
        listed = set(l0_listed(ROOT))
        for verify, files in L0_VERIFY.items():
            for f in files:
                self.assertIn(f, listed, "%s: %s's %s" % (L0_CMAKE, verify, f))

    def test_every_boot_hal_file_is_listed(self):
        listed = set(l0_listed(ROOT))
        for f in c_files(ROOT, BOOT_HAL_DIR):
            if f.endswith(".c") and "/bootloader_components/" not in f:
                self.assertIn(f, listed, L0_CMAKE + " does not list " + f)

    def test_every_board_selects_a_known_verify(self):
        for board in esp32_boards(ROOT):
            prof = read(ROOT, "boards/%s/profile.mk" % board)
            m = re.search(r"^ESP_L0_VERIFY\s*:?=\s*(\S+)", prof, re.M)
            self.assertTrue(m, board + " sets no ESP_L0_VERIFY")
            self.assertIn(m.group(1), L0_VERIFY, board)

    def test_every_called_function_is_defined(self):
        for verify in L0_VERIFY:
            self.assertEqual([], unresolved_calls(ROOT, l0_srcs(ROOT, verify)),
                             "layer 0 with %s would not link" % verify)

    def test_a_dropped_boot_hal_file_is_found(self):
        srcs = [f for f in l0_srcs(ROOT, "p256-soft") if f != BOOT_HAL_DIR + "/boot_hal_esp32.c"]
        self.assertTrue(unresolved_calls(ROOT, srcs))


class EspIdfStaysBehindTheHal(unittest.TestCase):
    """Per-architecture code lives only behind the HAL, the boot HAL and the board profiles."""

    # `make lint-arch-leak` (mk/host.mk) is the check; these tests prove it
    # finds what it must, and passes what it must not find, in a throwaway tree.

    def plant_tree(self):
        tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, tmp)
        for d in ("src", "boot", "include", "tools", "test", "boards"):
            os.makedirs(os.path.join(tmp, d), exist_ok=True)

        def plant(path, text):
            os.makedirs(os.path.join(tmp, os.path.dirname(path)), exist_ok=True)
            with open(os.path.join(tmp, path), "w", encoding="utf-8") as f:
                f.write(text)
        return tmp, plant

    def tracked_tree(self):
        # The gate finds its files and then reads them one by one, so a file
        # unlinked in between (a checkout, a merge, an editor's save) fails it
        # with "cannot strip comments". It reads a copy of the tree's files,
        # tracked or not yet added (not ignored), which nothing else writes; a
        # file deleted in the working tree is not in the tree and is not copied.
        tmp, _ = self.plant_tree()
        ls = ["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard",
              "--", "src", "boot", "include", "tools", "test", "boards"]
        names = subprocess.run(ls, cwd=ROOT, check=True, capture_output=True, text=True).stdout.split("\0")
        for path in names:
            if not path.endswith((".c", ".h", "/profile.mk")):
                continue
            os.makedirs(os.path.join(tmp, os.path.dirname(path)), exist_ok=True)
            try:
                shutil.copyfile(os.path.join(ROOT, path), os.path.join(tmp, path))
            except FileNotFoundError:
                continue
        return tmp

    def test_this_tree(self):
        self.assertEqual((0, []), arch_leak_files(self.tracked_tree()))

    def test_the_header_list_covers_what_the_port_includes(self):
        # Every header the port includes is ours, the C library's or matches
        # ESP_IDF_HEADERS, so a new ESP-IDF header family cannot slip past the
        # check above by a prefix it does not know.
        ours = ["include", "src", "src/core", "src/proto", "src/crypto", "boot", "boot/verify",
                HAL_DIR, BOOT_HAL_DIR, "src/third_party/micro-ecc"]
        for path in c_files(ROOT, HAL_DIR) + c_files(ROOT, BOOT_HAL_DIR):
            for name in INCLUDE.findall(read(ROOT, path)):
                here = os.path.join(os.path.dirname(path), name)
                if name in LIBC_HEADERS or name.startswith(ESP_IDF_HEADERS):
                    continue
                if os.path.isfile(os.path.join(ROOT, here)):
                    continue
                self.assertTrue(any(os.path.isfile(os.path.join(ROOT, d, name)) for d in ours),
                                "%s includes %s: not ours, not libc, not in ESP_IDF_HEADERS" % (path, name))

    def test_a_plant_is_found(self):
        tmp, plant = self.plant_tree()
        plant("boards/espboard/profile.mk", "ARCH := esp32\nESP_TARGETS := esp32c3\n")
        plant("boards/avrboard/profile.mk", "ARCH := avr\n")
        plant("boards/espboard/board.c", '#include "esp_log.h"\n')
        plant("src/hal/esp32/hal_x.c", '#include "driver/gpio.h"\nesp_err_t x;\n')
        plant("boot/hal/esp32/boot_x.c", '#include "rom/sha.h"\n')
        plant("src/third_party/v/v.c", '#include "esp_log.h"\n')
        plant("src/core/ok.c", '/* esp_err_t, IRAM_ATTR */\n#include "tfw/hal.h"\nconst char *s = "ESP_OK";\n')
        plant("src/core/bad.c", '#include <stdint.h>\n#include "freertos/task.h"\n')
        plant("boot/bad.c", "\nstatic esp_err_t e;\n")
        plant("include/tfw/bad.h", "#  include <sdkconfig.h>\n")
        plant("boards/avrboard/board.c", "IRAM_ATTR void f(void);\n")
        plant("test/mock/esp32/esp_err.h", "typedef int esp_err_t;\n")
        self.assertEqual(arch_leak_files(tmp), (2, [
            "boards/avrboard/board.c",
            "boot/bad.c",
            "include/tfw/bad.h",
            "src/core/bad.c",
        ]))

    def test_every_header_prefix_and_name_is_found(self):
        # One plant at a time, so each prefix of ESP_IDF_HEADERS and each name
        # is shown to fail the gate on its own, naming the file.
        leaks = ['#include "%s"' % (p if p.endswith(".h") else p + "x.h") for p in ESP_IDF_HEADERS]
        leaks += ["%s x;" % n for n in ("esp_err_t", "ESP_OK", "ESP_FAIL", "ESP_ERR_NO_MEM", "IRAM_ATTR",
                                        "DRAM_ATTR", "RTC_NOINIT_ATTR", "EXT_RAM_ATTR", "CONFIG_IDF_TARGET",
                                        "portMAX_DELAY", "xTaskCreatePinnedToCore", "vTaskDelayUntil")]
        for leak in leaks:
            with self.subTest(leak=leak):
                tmp, plant = self.plant_tree()
                plant("src/core/plant.c", "int ok;\n" + leak + "\n")
                self.assertEqual(arch_leak_files(tmp), (2, ["src/core/plant.c"]))

    def test_cortex_m_lwip_is_its_own(self):
        # The Cortex-M Ethernet ports build lwIP themselves: lwip/ there is
        # not ESP-IDF, but every other ESP-IDF prefix still fails, and lwip/
        # outside src/hal/cortex-m/ still fails.
        tmp, plant = self.plant_tree()
        plant("src/hal/cortex-m/stm32h5/net.c", '#include "lwip/tcp.h"\n')
        plant("src/hal/cortex-m/stm32h5/bad.c", '#include "esp_log.h"\n')
        plant("src/core/bad.c", '#include "lwip/tcp.h"\n')
        self.assertEqual(arch_leak_files(tmp), (2, [
            "src/core/bad.c",
            "src/hal/cortex-m/stm32h5/bad.c",
        ]))


DEV_KEY = "test/testdata/keys/DEVELOPMENT-ONLY-esp32-l0-image-key-p256.pem"
DEV_KEY_SHA = "test/testdata/keys/DEVELOPMENT-ONLY-esp32-l0-image-key-p256.pub.sha256"


def build_dry_run(*extra, environ=None):
    """esp32-build's dry run for the QEMU board, `environ` added to its environment: (rc, stdout, stderr)."""
    args = ["make", "--no-print-directory", "-n", "esp32-build", "BOARD=esp32-qemu",
            "ESP_TARGET=esp32c3"] + list(extra)
    env = make_env()
    env.pop("ESP_IMAGE_KEY", None)
    env.pop("ESP_PRODUCTION", None)
    env.pop("ESP_IMAGE_VERSION", None)
    env.pop("ESP_SECURE_VERSION", None)
    env.update(environ or {})
    run = subprocess.run(args, cwd=ROOT, env=env, capture_output=True, text=True)
    return run.returncode, run.stdout, run.stderr


class LayerZeroImageKey(unittest.TestCase):
    """The development-only image key (plan 48 slice 0): the default, never generated, never in production."""

    def test_the_development_key_is_the_default(self):
        rc, out, err = build_dry_run()
        self.assertEqual(0, rc, err[-2000:])
        self.assertRegex(out, r"l0_seal\.py keyslot \S*%s " % re.escape(DEV_KEY))
        self.assertRegex(out, r"--image-key \S*%s " % re.escape(DEV_KEY))
        self.assertNotIn("--scheme ecdsa256", out, "esp32-build still generates an image key")

    def test_the_recorded_digest_is_the_development_keys(self):
        der = subprocess.run(["openssl", "pkey", "-in", os.path.join(ROOT, DEV_KEY), "-pubout",
                              "-outform", "DER"], check=True, capture_output=True).stdout
        self.assertEqual(hashlib.sha256(der).hexdigest(), read(ROOT, DEV_KEY_SHA).split()[0])

    def test_a_missing_named_key_stops_the_build(self):
        missing = os.path.join(tempfile.mkdtemp(), "no-such-key.pem")
        self.addCleanup(shutil.rmtree, os.path.dirname(missing))
        rc, out, err = build_dry_run("ESP_IMAGE_KEY=" + missing)
        self.assertNotEqual(0, rc, "esp32-build took a missing ESP_IMAGE_KEY")
        self.assertIn(missing, err)
        self.assertFalse(os.path.exists(missing), "esp32-build generated the missing key")

    def test_a_production_build_refuses_the_development_key(self):
        rc, out, err = build_dry_run("ESP_PRODUCTION=1")
        self.assertNotEqual(0, rc, "a production build took the development key")
        self.assertIn("development", err)
        rc, out, err = build_dry_run("ESP_PRODUCTION=1", "ESP_IMAGE_KEY=" + os.path.join(ROOT, DEV_KEY))
        self.assertNotEqual(0, rc, "a production build took the development key by its full path")

    def test_a_production_build_takes_another_key(self):
        tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, tmp)
        key = os.path.join(tmp, "image_key_p256.pem")
        subprocess.run(["openssl", "ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", key],
                       check=True, capture_output=True)
        rc, out, err = build_dry_run("ESP_PRODUCTION=1", "ESP_IMAGE_KEY=" + key)
        self.assertEqual(0, rc, err[-2000:])
        self.assertIn("--image-key " + key, out)

    def new_key(self, name="image_key_p256.pem"):
        tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, tmp)
        key = os.path.join(tmp, name)
        subprocess.run(["openssl", "ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", key],
                       check=True, capture_output=True)
        return key

    def test_a_production_build_with_no_recorded_digest_refuses_every_key(self):
        # Fail closed (#1403 finding 1): with the digest beside the development
        # key missing or empty, the development key cannot be recognised, so a
        # production build takes no key at all; a development build is unchanged.
        tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, tmp)
        empty = os.path.join(tmp, "empty.sha256")
        open(empty, "w").close()
        other = self.new_key()
        for digest in (os.path.join(tmp, "missing.sha256"), empty):
            for key in (os.path.join(ROOT, DEV_KEY), other):
                with self.subTest(digest=os.path.basename(digest), key=key):
                    rc, out, err = build_dry_run("ESP_PRODUCTION=1", "ESP_DEV_IMAGE_KEY_DIGEST=" + digest,
                                                 "ESP_IMAGE_KEY=" + key)
                    self.assertNotEqual(0, rc, "a production build with no recorded digest took " + key)
                    self.assertIn(digest + " is missing or empty", err)
            rc, out, err = build_dry_run("ESP_DEV_IMAGE_KEY_DIGEST=" + digest)
            self.assertEqual(0, rc, err[-2000:])

    def test_a_key_path_with_a_quote_is_read(self):
        # #1403 finding 3: the key's path reaches the shell quoted, so a path
        # with a single quote in it is read and judged like any other.
        key = self.new_key("it's_key.pem")
        rc, out, err = build_dry_run("ESP_PRODUCTION=1", "ESP_IMAGE_KEY=" + key)
        self.assertEqual(0, rc, err[-2000:])
        dev = os.path.join(os.path.dirname(key), "dev'key.pem")
        shutil.copyfile(os.path.join(ROOT, DEV_KEY), dev)
        rc, out, err = build_dry_run("ESP_PRODUCTION=1", "ESP_IMAGE_KEY=" + dev)
        self.assertNotEqual(0, rc, "a production build took the development key under a quoted path")
        self.assertIn("the development-only key", err)


class SecureVersion(unittest.TestCase):
    """ESP_SECURE_VERSION, the eFuse's number, apart from ESP_IMAGE_VERSION, the trailer's."""

    def stamped(self, *extra):
        """The secure version and the trailer version the dry run stamps."""
        rc, out, err = build_dry_run(*extra)
        self.assertEqual(0, rc, err[-2000:])
        secure = re.search(r"CONFIG_BOOTLOADER_APP_SECURE_VERSION=%s\\n'[\s\\]+\"(\d+)\"", out)
        image = re.search(r"--board-profile \S+ --version (\d+)\s", out)
        self.assertTrue(secure and image, "the dry run stamps no version")
        return int(secure.group(1)), int(image.group(1))

    def test_a_release_leaves_the_secure_version_as_it_was(self):
        self.assertEqual((1, 1), self.stamped())
        self.assertEqual((1, 40), self.stamped("ESP_IMAGE_VERSION=40"))

    def test_the_secure_version_is_stamped_up_to_both_bounds(self):
        self.assertEqual((3, 3), self.stamped("ESP_IMAGE_VERSION=3", "ESP_SECURE_VERSION=3"))
        self.assertEqual((16, 40), self.stamped("ESP_IMAGE_VERSION=40", "ESP_SECURE_VERSION=16"))

    def test_an_image_version_past_the_trailers_field_stops_the_build(self):
        # The trailer's image_version is a u32 (include/tfw/boot.h).
        self.assertEqual((1, 2**32 - 1), self.stamped("ESP_IMAGE_VERSION=%d" % (2**32 - 1)))
        for value in (2**32, 2**64 + 1, 10**40):
            with self.subTest(value=value):
                rc, out, err = build_dry_run("ESP_IMAGE_VERSION=%d" % value)
                self.assertNotEqual(0, rc, "esp32-build took an image version the trailer cannot hold")
                self.assertIn("ESP_IMAGE_VERSION %d is past the trailer's 32-bit version field" % value,
                              err)

    def test_a_secure_version_past_the_efuse_stops_the_build(self):
        rc, out, err = build_dry_run("ESP_IMAGE_VERSION=40", "ESP_SECURE_VERSION=17")
        self.assertNotEqual(0, rc, "esp32-build took a secure version the eFuse cannot hold")
        self.assertIn("ESP_SECURE_VERSION 17 is past the 16-bit", err)

    def test_a_secure_version_above_the_image_version_stops_the_build(self):
        rc, out, err = build_dry_run("ESP_IMAGE_VERSION=3", "ESP_SECURE_VERSION=4")
        self.assertNotEqual(0, rc, "esp32-build took a secure version above the image version")
        self.assertIn("ESP_SECURE_VERSION 4 is above ESP_IMAGE_VERSION 3", err)

    def test_a_secure_version_that_is_no_number_stops_the_build(self):
        rc, out, err = build_dry_run("ESP_SECURE_VERSION=two")
        self.assertNotEqual(0, rc, "esp32-build took a secure version that is no number")
        self.assertIn("ESP_SECURE_VERSION two is not a number", err)

    def test_a_version_that_is_not_decimal_stops_the_build(self):
        for name in ("ESP_IMAGE_VERSION", "ESP_SECURE_VERSION"):
            for value in ("", "two", "-1", "+1", "0x1", "01", "1 1", "1.0"):
                with self.subTest(name=name, value=value):
                    rc, out, err = build_dry_run("%s=%s" % (name, value))
                    self.assertNotEqual(0, rc, "esp32-build took it")
                    self.assertIn("%s %s is not a number" % (name, value), err)

    def test_no_shell_runs_a_command_in_a_version(self):
        # "$$" is a "$" once make has expanded the value. Each form, run, creates the file.
        forms = ('1" ]; touch %s; [ "1', "1; touch %s", "$$(touch %s)", "`touch %s`")
        with tempfile.TemporaryDirectory() as tmp:
            for name in ("ESP_IMAGE_VERSION", "ESP_SECURE_VERSION"):
                for i, form in enumerate(forms):
                    with self.subTest(name=name, form=form):
                        ran = os.path.join(tmp, "%s-%d" % (name, i))
                        rc, out, err = build_dry_run("%s=%s" % (name, form % ran))
                        self.assertFalse(os.path.exists(ran), "a shell ran the version")
                        self.assertNotEqual(0, rc, "esp32-build took it")
                        self.assertIn("is not a number", err)

    def test_make_runs_no_function_in_a_version(self):
        # Here make itself would run the command, on expanding the value.
        with tempfile.TemporaryDirectory() as tmp:
            for name in ("ESP_IMAGE_VERSION", "ESP_SECURE_VERSION"):
                for source in ("command line", "environment"):
                    with self.subTest(name=name, source=source):
                        ran = os.path.join(tmp, name + "-" + source.replace(" ", "-"))
                        value = "$(shell touch %s)" % ran
                        if source == "environment":
                            rc, out, err = build_dry_run(environ={name: value})
                        else:
                            rc, out, err = build_dry_run("%s=%s" % (name, value))
                        self.assertFalse(os.path.exists(ran), "make ran the version")
                        self.assertNotEqual(0, rc, "esp32-build took it")
                        self.assertIn("%s %s is not a number" % (name, value), err)


# A driver that answers what a compiler is asked before the build runs, its
# programs and archives beside it: enough of a toolchain for the tag-id.
FAKE_CC = """#!/bin/sh
root=$(cd "$(dirname "$0")/.." && pwd)
for a in "$@"; do
  case "$a" in
    --version) echo "fake-elf-gcc (test) 1.0" ;;
    -print-prog-name=cc1plus|-print-file-name=libnosys.a) echo "${a#*=}" ;;
    -print-prog-name=*|-print-file-name=*) echo "$root/lib/${a#*=}" ;;
  esac
done
"""


class Checkout:
    """A small tree as ESP-IDF's configure step leaves it: this repository's
    part, a build directory in it, and an ESP-IDF and a toolchain of its own,
    all under one directory whose name no tag-id may depend on."""

    def __init__(self, top):
        self.top = Path(top)
        self.wt, self.idf, self.cc = self.top / "wt", self.top / "idf", self.top / "tools"
        self.out = self.wt / "build/esp32/b-uccs-v3"
        self.build = self.out / "idf"
        for path, text in {
                "wt/src/a.c": "int a;", "wt/include/tfw/a.h": "#define A 1",
                "wt/src/core/commands.def": "X(1)", "wt/boards/b/board_profile.h": "#define B 1",
                "wt/app/app.c": "int app;", "wt/app/app.h": "#define APP 1",
                "wt/build/esp32/keys/secure_boot_signing_key.pem": "key of " + self.top.name,
                "idf/components/esp_system/start.c": "int s;",
                "idf/components/esp_phy/lib/libphy.a": "archive",
                "idf/components/.git": "gitdir: " + str(self.top),
                "idf/tools/cmake/project.cmake": "project",
                "tools/lib/cc1": "cc1", "tools/lib/collect2": "collect2", "tools/lib/as": "as",
                "tools/lib/ld": "ld", "tools/lib/libc.a": "c", "tools/lib/libm.a": "m",
                "tools/lib/libgcc.a": "gcc", "tools/lib/libstdc++.a": "stdc++",
                "site/esptool-4.9.dist-info/METADATA": "Name: esptool\nVersion: 4.9\n"}.items():
            self.write(path, text)
        self.write("tools/bin/fake-elf-gcc", FAKE_CC)
        (self.cc / "bin/fake-elf-gcc").chmod(0o755)
        self.write("wt/build/esp32/b-uccs-v3/sdkconfig",
                   'CONFIG_SECURE_BOOT_SIGNING_KEY="%s/build/esp32/keys/k.pem"\n'
                   'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="%s/boards/b/partitions.csv"\n'
                   'CONFIG_FREERTOS_HZ=100\n' % (self.wt, self.wt))
        self.commands()
        self.write("wt/build/esp32/b-uccs-v3/idf/build.ninja",
                   "build a.o: C_COMPILER src/a.c\n  FLAGS = -DNOT_THE_LINK\n\n"
                   "build tfw.elf: CXX_EXECUTABLE_LINKER__tfw.2eelf_ a.o\n"
                   "  LINK_FLAGS = -Wl,--gc-sections -Wl,--Map=%s/tfw.map\n"
                   "  LINK_LIBRARIES = -lphy -L%s/components/esp_phy/lib\n" % (self.build, self.idf))

    def write(self, path, text):
        p = self.top / path
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text)

    def commands(self, flags="-O2", launcher=""):
        sources = [self.wt / "src/a.c", self.wt / "app/app.c",
                   self.idf / "components/esp_system/start.c", self.build / "made.c"]
        self.write("wt/build/esp32/b-uccs-v3/idf/compile_commands.json", json.dumps([
            {"directory": str(self.build), "file": str(src),
             "command": "%s%s/bin/fake-elf-gcc -march=x %s -I%s/include -I%s/config "
                        "-fmacro-prefix-map=%s=/IDF -o %s.obj -c %s"
                        % (launcher, self.cc, flags, self.wt, self.build, self.idf, src.name, src)}
            for src in sources]))

    def generate(self):
        header = self.out / "alias-v3/alias_v3_id.h"
        header.parent.mkdir(exist_ok=True)
        env = dict(os.environ, PYTHONPATH=str(self.top / "site"), ID="version=1.2.3 app=")
        p = subprocess.run(
            [sys.executable, "-B", os.path.join(ROOT, "scripts/ref_coswid.py"),
             "--id-header", str(header), "--tag-name", "tfw:b:hmac-p256:none:1.2.3",
             "--version", "1.2.3", "--identity-env", "ID", "--esp-idf-build", str(self.build),
             "--sdkconfig", str(self.out / "sdkconfig"),
             "--input-tree", "include", "--input-tree", "src", "--input-tree", "boards/b",
             "--input-tree", str(self.wt / "app"), "--input-root", "app=%s/app" % self.wt,
             "--input-root", "build=build", "--input-root", "idf=%s" % self.idf],
            cwd=self.wt, env=env, capture_output=True, text=True, stdin=subprocess.DEVNULL)
        return p, header

    def tag_id(self):
        p, header = self.generate()
        if p.returncode != 0:
            raise AssertionError(p.stderr)
        return ref_coswid().read_id_header(header)[0]


def ref_coswid():
    with mock.patch.object(sys, "path", [os.path.join(ROOT, "scripts")] + sys.path):
        import ref_coswid as mod
    return mod


class Version3(unittest.TestCase):
    """ALIAS_UCCS_V3=1 on ESP-IDF: what reaches the component, what the
    tag-id is drawn over, and what the reference takes from the sealed
    image. No ESP-IDF runs here; make esp32-qemu-test builds and boots one."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = os.path.realpath(tmp.name)

    def steps(self, *extra):
        """The dry run's commands as argument lists, and each idf.py run's
        cache entries."""
        rc, out, err = build_dry_run("ESP_APP_EXAMPLE=0", *extra)
        self.assertEqual(0, rc, err)
        lines = [shlex.split(l) for l in out.replace("\\\n", " ").splitlines()
                 if l.startswith(("idf.py -C", "python "))]
        runs = [dict(a[2:].split("=", 1) for a in l if a.startswith("-D"))
                for l in lines if l[0] == "idf.py"]
        return out, lines, runs

    def test_version_3_reaches_the_component(self):
        app = "APP_DIR=" + os.path.join(ROOT, "test/app/example")
        for extra, header in (((), "alias_tmpl_v3.h"), ((app,), "alias_tmpl_v3_app.h")):
            with self.subTest(header=header):
                _, lines, runs = self.steps("ALIAS_UCCS_V3=1", *extra)
                self.assertEqual(2, len(runs))
                self.assertEqual(runs[0], runs[1], "the tag-id is drawn over another configuration")
                self.assertIn('-DTFW_ALIAS_TMPL_HEADER="%s"' % header,
                              runs[1]["TFW_DEFS"].split(";"))
                srcs = [os.path.relpath(p, ROOT) for p in runs[1]["TFW_SRCS"].split(";")]
                for src in ("src/caps/alias_tmpl_v3.c", "src/caps/uccs_v3.c", "src/core/writer16.c"):
                    self.assertIn(src, srcs)
                self.assertNotIn("src/caps/alias_tmpl_v1.c", srcs)
                # The headers are written where the component looks for them,
                # the tag-id's after the configuration it is drawn over and
                # before the build that compiles it.
                order = [next(w for w in l if w in ("--layout-header", "reconfigure", "--id-header",
                                                    "build", "keyslot", "seal", "--sealed-image"))
                         for l in lines]
                self.assertEqual(["keyslot", "--layout-header", "reconfigure", "--id-header",
                                  "build", "seal", "--sealed-image"], order)
                for i, name in ((1, "alias_v3_layout.h"), (3, "alias_v3_id.h")):
                    path = lines[i][lines[i].index(order[i]) + 1]
                    self.assertEqual(os.path.join(runs[1]["TFW_ALIAS_V3_DIR"], name),
                                     os.path.join(ROOT, path))
                self.assertEqual("app=$TFW_APP_EVIDENCE_REF" if extra else None,
                                 lines[6][lines[6].index("--layer") + 1] if "--layer" in lines[6]
                                 else None)
        self.assertIn('target_include_directories(${COMPONENT_LIB} PRIVATE "${TFW_ALIAS_V3_DIR}")',
                      read(ROOT, "mk/arch/esp32/main/CMakeLists.txt"))

    def test_an_image_without_the_switch_is_given_nothing_of_version_3(self):
        out, _, runs = self.steps()
        self.assertEqual(1, len(runs))
        self.assertNotIn("TFW_ALIAS_V3_DIR", runs[0])
        for text in ("alias_tmpl_v3", "uccs", "ref_coswid"):
            self.assertNotIn(text, out.replace("src/caps/uccs.c", ""))

    def test_an_application_without_its_reference_is_refused(self):
        app = os.path.join(self.tmp, "app")
        os.mkdir(app)
        for name, text in (("app.mk", "APP_NAME := bare\nAPP_SRCS := app.c\n"), ("app.c", "")):
            Path(app, name).write_text(text)
        out, _, _ = self.steps("ALIAS_UCCS_V3=1", "APP_DIR=" + app)
        refusal = out.index("bare names no APP_EVIDENCE_REF")
        self.assertLess(refusal, out.index("idf.py -C"))

    def test_a_tier_that_mints_no_certificate_is_refused(self):
        rc, _, err = build_dry_run("ALIAS_UCCS_V3=1", "CRYPTO=none")
        self.assertNotEqual(0, rc)
        self.assertIn("CRYPTO=none links no alias certificate builder", err)

    def test_the_tag_id_follows_the_build_inputs(self):
        one = Checkout(os.path.join(self.tmp, "one"))
        two = Checkout(os.path.join(self.tmp, "another-place"))
        want = one.tag_id()
        self.assertEqual(want, two.tag_id(), "two checkouts of one tree disagree")
        self.assertEqual(want, one.tag_id())
        # What the image does not depend on: the key that signs it, a launcher
        # in front of the compiler, and a source the build writes itself.
        two.write("wt/build/esp32/keys/secure_boot_signing_key.pem", "another")
        two.write("wt/build/esp32/b-uccs-v3/idf/made.c", "int made;")
        two.commands(launcher="/usr/bin/ccache ")
        self.assertEqual(want, two.tag_id())
        sdk = "wt/build/esp32/b-uccs-v3/sdkconfig"
        ninja = "wt/build/esp32/b-uccs-v3/idf/build.ninja"
        seen = {want: "the tree itself"}
        for path in ("wt/src/a.c", "wt/include/tfw/a.h", "wt/src/core/commands.def",
                     "wt/boards/b/board_profile.h", "wt/app/app.c", "wt/app/app.h",
                     "idf/components/esp_system/start.c", "idf/components/esp_phy/lib/libphy.a",
                     "idf/tools/cmake/project.cmake", "tools/lib/cc1", "tools/lib/ld",
                     "tools/lib/libc.a", "site/esptool-4.9.dist-info/METADATA", sdk, ninja):
            with self.subTest(path=path):
                was = (one.top / path).read_text()
                changed = {sdk: was.replace("HZ=100", "HZ=1000"),
                           ninja: was.replace("--gc-sections", "--relax")}.get(
                               path, was.replace("4.9", "4.10") + "\n")
                one.write(path, changed)
                got = one.tag_id()
                one.write(path, was)
                self.assertNotIn(got, seen, "%s: as %s" % (path, seen.get(got)))
                seen[got] = path
        one.commands(flags="-Os")
        self.assertNotIn(one.tag_id(), seen)
        one.commands()
        self.assertEqual(want, one.tag_id())

    def test_no_path_enters_the_tag_ids_text(self):
        c = Checkout(os.path.join(self.tmp, "one"))
        roots = [("build", str(c.wt / "build")), ("idf", str(c.idf))]
        cwd = os.getcwd()
        self.addCleanup(os.chdir, cwd)
        os.chdir(c.wt)
        with mock.patch.object(sys, "path", [str(c.top / "site")] + sys.path):
            text = ref_coswid().esp_idf_identity(str(c.build), str(c.out / "sdkconfig"),
                                                 ["include", "src"], roots)
        self.assertNotIn(self.tmp, text)
        self.assertIn("build/esp32/b-uccs-v3/idf/tfw.map", text)
        self.assertNotIn("SIGNING_KEY", text)

    def test_an_input_the_tag_id_cannot_name_or_find_is_refused(self):
        for breaks, why in (
                (lambda c: shutil.rmtree(c.idf / "components"), "is not a directory"),
                (lambda c: (c.wt / "src/a.c").unlink(), "No such file"),
                (lambda c: (c.cc / "bin/fake-elf-gcc").write_text("#!/bin/sh\nexit 1\n"), "failed"),
                (lambda c: (c.build / "build.ninja").write_text(""), "no link"),
                (lambda c: (c.build / "compile_commands.json").write_text("[]"), "no source"),
                (lambda c: (c.build / "compile_commands.json").write_text(json.dumps(
                    [{"directory": "/", "file": __file__, "command": "%s/bin/fake-elf-gcc -c x" % c.cc}])),
                 "outside the checkout")):
            with self.subTest(why=why), tempfile.TemporaryDirectory() as top:
                c = Checkout(os.path.realpath(top))
                breaks(c)
                p, header = c.generate()
                self.assertEqual(2, p.returncode, p.stderr)
                self.assertIn(why, p.stderr)
                self.assertFalse(header.exists())

    def seal(self, tag_id):
        """An ESP-IDF image that carries tag_id, and that image sealed by
        l0_seal.py's own seal, the keys and the signer stood in for."""
        with mock.patch.object(sys, "path", [os.path.join(ROOT, "scripts")] + sys.path):
            import test_l0_seal as t
        img, _, digest = t.image((t.CODE, b"code" + tag_id), (0, bytes(52)))
        out = os.path.join(self.tmp, "sealed.bin")
        with mock.patch.multiple(
                t.l0_seal, ec=mock.DEFAULT, hashes=mock.DEFAULT,
                envelope=lambda image, *_: b"envelope",
                rsa_sign=lambda data, _, path: Path(path).write_bytes(data + b"\xff" * 64)):
            t.l0_seal.seal(img, 5, 1, mock.Mock(), None, out, None)
        return img, digest, out, t._stubs()

    def refer(self, header, image, stubs, *extra):
        out = os.path.join(self.tmp, "ref.coswid")
        with mock.patch.dict(sys.modules, stubs), mock.patch.object(sys, "stderr") as err, \
                mock.patch.object(sys, "dont_write_bytecode", True):
            rc = ref_coswid().main(["--from-header", header, "--sealed-image", image,
                                    "--out", out, *extra])
        said = "".join(c.args[0] for c in err.write.call_args_list)
        return rc, Path(out).read_bytes() if rc == 0 else b"", said

    def test_the_reference_names_the_digest_layer_0_measures(self):
        rc = ref_coswid()
        header = os.path.join(self.tmp, "id.h")
        Path(header).write_text(rc.id_header("tfw:b:1", "1.2.3", True))
        tag_id, _ = rc.read_id_header(header)
        img, digest, sealed, stubs = self.seal(tag_id)
        data = Path(sealed).read_bytes()
        end = data.index(b"TFIM")  # the trailer, right after the SHA-256 layer 0 measures
        measured = data[end - 32:end]
        self.assertEqual(hashlib.sha256(data[:end - 32]).digest(), measured)
        app = hashlib.sha256(b"app").digest()
        status, tag, said = self.refer(header, sealed, stubs, "--layer", "app=" + app.hex())
        self.assertEqual(0, status, said)
        self.assertEqual(rc.reference(tag_id, "1.2.3", [("fw", measured), ("app", app)]), tag)
        self.assertNotIn(img[digest:digest + 32], tag, "the digest of the image before it was sealed")

        # What names no measurement layer 0 takes of this build is refused.
        unsealed, cut, torn = (os.path.join(self.tmp, n) for n in ("idf.bin", "cut.bin", "torn.bin"))
        Path(unsealed).write_bytes(img)
        Path(cut).write_bytes(data[:end])
        Path(torn).write_bytes(data[:32] + b"\x55" + data[33:])
        other = os.path.join(self.tmp, "other.h")
        Path(other).write_text(rc.id_header("tfw:b:2", "1.2.3", True))
        for args, why in (((header, unsealed), "is not a sealed image"),
                          ((header, cut), "is not a sealed image"),
                          ((header, torn), "does not match the image"),
                          ((other, sealed), "it is another build's")):
            with self.subTest(why=why):
                status, _, said = self.refer(*args, stubs)
                self.assertEqual(2, status)
                self.assertIn(why, said)
        status, _, said = self.refer(header, sealed, stubs, "--layer", "fw=" + app.hex())
        self.assertEqual(2, status)

    def test_the_gate_leg_builds_and_boots_the_version_3_example(self):
        def make(*args):
            p = subprocess.run(["make", "-s", "--no-print-directory", *args], cwd=ROOT, env=make_env(),
                               stdin=subprocess.DEVNULL, capture_output=True, text=True, check=False)
            self.assertEqual(0, p.returncode, p.stderr)
            return p.stdout.replace("\\\n", " ").splitlines()

        image = make("app-image", "BOARD=esp32-qemu", "ESP_TARGET=esp32c3", "ALIAS_UCCS_V3=1",
                     "APP_DIR=test/app/example")[-1]
        out = os.path.join(ROOT, os.path.dirname(os.path.dirname(image)))
        for part, builds in (("", True), ("gate", True), ("ota,gate", True), ("prov", False)):
            with self.subTest(part=part):
                lines = make("-n", "esp32-qemu-test-esp32c3", "ESP_QEMU_PART=" + part)
                run = next(i for i, l in enumerate(lines) if "qemu_test.py" in l)
                built = [i for i, l in enumerate(lines)
                         if "app-firmware-check" in l and "ALIAS_UCCS_V3=1" in l]
                self.assertEqual(builds, bool(built))
                self.assertLess(max(built, default=-1), run, "built after the run that boots it")
                self.assertIn("export ESP_QEMU_UCCS_V3='%s'" % out, lines[run])


if __name__ == "__main__":
    unittest.main()
