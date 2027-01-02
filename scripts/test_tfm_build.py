# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Unit tests for scripts/tfm-build.sh, make tfm-secure's build (make scripts-test).

The script fetches TF-M at the pins scripts/tfm-pins.sh holds and builds BL2
and the secure image with the DICE partition (src/tz/tfm) and TF-M's Initial
Attestation service closed to the non-secure side, then checks both. Each run
here gives it a PATH whose git, cmake, arm-none-eabi-gcc and arm-none-eabi-nm
are stubs, as scripts/test_tfm_measure.py does: git reports the HEAD the case
chose, cmake logs its calls, and arm-none-eabi-nm prints the symbols the case
wrote. The map of the link names the inputs the case chose, for the real
scripts/sbom_firmware.py, and cyclonedx is a stub too.
The build tree holds the api_ns export scripts/test_tfm_fwu_facts.py
writes, which the script hands to the real scripts/tfm-fwu-facts.sh, and the
compile record of the one file that uses BL2's option-byte switches, which the
real scripts/tfm-build-sets-ob.py preprocesses again with the host's cc. No
network, no TF-M, no CMake, no Arm toolchain. The checkout holds two manifest
files in TF-M's shape, for the real scripts/tfm-attest-manifest.py, and the
build a signing key, for the real scripts/tfm-dummy-data.py.
"""

import hashlib
import json
import os
import re
import runpy
import stat
import struct
import subprocess
import tempfile
import unittest

import ref_coswid
from test_tfm_fwu_facts import SPE_CONFIG, write_export

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
SCRIPT = os.path.join(REPO, "scripts", "tfm-build.sh")
PINS = os.path.join(REPO, "scripts", "tfm-pins.sh")
ATTEST_MANIFEST = os.path.join(REPO, "scripts", "tfm-attest-manifest.py")
DUMMY_DATA = os.path.join(REPO, "scripts", "tfm-dummy-data.py")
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

# The build writes what the case put in $STUB/secure.body, and the tag-id of
# the header the compile would have read, signed as MCUboot's tool signs it.
CMAKE = """#!/bin/bash
echo "$*" >>"$STUB/cmake.log"
[ "$1" = --build ] && [ -f "$STUB/secure.py" ] || exit 0
exec python3 -B "$STUB/secure.py" "$2"
"""

V3_SECURE = """import re, sys
sys.path.insert(0, %r)
from test_tfm_image_hash import signed_image
build = sys.argv[1]
with open(build + "/../alias-v3/alias_v3_id.h") as f:
    tag = re.search("TAG_ID (.*)", f.read()).group(1)
image = bytearray(signed_image(b"secure" + bytes(int(b, 16) for b in tag.split(","))))
image[0x41] ^= %d
with open(build + "/bin/tfm_s_signed.bin", "wb") as f:
    f.write(image)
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
ATTEST_SYMBOL = "0c003000 T attest_partition_init"
GOOD_SYMBOLS = [
    "0c001000 T tfw_dice_partition_dispatch",
    "0c001200 T tfw_dice_core_attest",
    "0c002000 T psa_hash_compute",
    ATTEST_SYMBOL,
    "         U __aeabi_unwind_cpp_pr0",
]

# What the build leaves in build/bin and the dummy-data check reads.
IMAGES = ("bl2.axf", "bl2.bin", "tfm_s.axf", "tfm_s_signed.bin")

# The marker a development image (--dev-inputs) carries.
DEV_MARKER = "0c004000 R tfw_dice_dev_inputs_marker"

# TF-M's boot_hal_cfg.h for the STM32H573I-DK turns these on, and one file of
# BL2 reads them; NO_OPTION_BYTES is the header that turns them off again.
OB_MACROS = ("TFM_ENABLE_SET_OB", "TFM_WRP_PROTECT_ENABLE", "TFM_HDP_PROTECT_ENABLE")
NO_DUMMY_OTP = os.path.join(os.path.realpath(REPO), "scripts", "tfm-bl2-no-dummy-otp.cmake")
BLANK_OTP = os.path.join(PARTITION, "bl2_blank_otp.c")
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

# TF-M's manifest list and the Initial Attestation manifest in the shape they
# have at the pin: YAML in JSON's style, with the comma JSON refuses. The last
# entry's path holds a variable, which TF-M's own tool expands.
ATTEST_FIELD = '      "non_secure_clients": true,\n'
ATTEST_YAML = """# a comment header
{
  "psa_framework_version": 1.1,
  "name": "TFM_SP_INITIAL_ATTESTATION",
  "type": "PSA-ROT",
  "model": "SFN",
  "services": [
    {
      "name": "TFM_ATTESTATION_SERVICE",
      "sid": "0x00000020",
""" + ATTEST_FIELD + """      "connection_based": false,
      "stateless_handle": 4,
      "version": 1,
    },
  ],
  "dependencies": [
    "TFM_CRYPTO"
  ]
}
"""
ATTEST_PATH = "secure_fw/partitions/initial_attestation/tfm_initial_attestation.yaml"
CRYPTO_PATH = "secure_fw/partitions/crypto/tfm_crypto.yaml"
VARIABLE_PATH = "$TFM_TEST_PATH/tfm_test.yaml"


def list_entry(manifest):
    return """    {
      "description": "one partition",
      "manifest": "%s",
      "output_path": "%s",
      "conditional": "ONE_PARTITION",
      "pid": 261
    },
""" % (manifest, os.path.dirname(manifest))


LIST_HEAD = '# "manifest": "../not/an/entry.yaml"\n{\n  "manifest_list": [\n'
LIST_YAML = (LIST_HEAD + list_entry("../" + CRYPTO_PATH) + list_entry("../" + ATTEST_PATH)
             + list_entry(VARIABLE_PATH) + "  ]\n}\n")


def write(path, body, mode=0o644):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(body)
    os.chmod(path, mode)


def write_tfm_manifests(tfm, listing=LIST_YAML, attest=ATTEST_YAML):
    """The checkout's manifest list and the manifests it names by a path."""
    write(os.path.join(tfm, "tools", "tfm_manifest_list.yaml"), listing)
    write(os.path.join(tfm, ATTEST_PATH), attest)
    write(os.path.join(tfm, CRYPTO_PATH), "{}\n")


def dummy_data():
    """scripts/tfm-dummy-data.py's own table of TF-M's dummy values."""
    return runpy.run_path(DUMMY_DATA)["DUMMY"]


def new_key(path, algorithm=("EC", "-pkeyopt", "ec_paramgen_curve:P-256")):
    """Draws a private key into path; returns the DER of its public half."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    subprocess.run(["openssl", "genpkey", "-algorithm", *algorithm, "-out", path],
                   check=True, capture_output=True, stdin=subprocess.DEVNULL)
    return subprocess.run(["openssl", "pkey", "-in", path, "-pubout", "-outform", "DER"],
                          check=True, capture_output=True, stdin=subprocess.DEVNULL).stdout


def signed_image(body, fields, protected=(), extra=b""):
    """An image as MCUboot's imgtool signs it: header, body and field lists."""
    def listed(magic, entries, more=b""):
        data = b"".join(struct.pack("<HH", kind, len(value)) + value for kind, value in entries) + more
        return struct.pack("<HH", magic, 4 + len(data)) + data
    first = listed(0x6908, protected) if protected else b""
    header = struct.pack("<IIHHI", 0x96F3B83D, 0, 32, len(first), len(body)).ljust(32, b"\0")
    return header + body + first + listed(0x6907, fields, extra)


def boot_record(signer, claim=5, more=b""):
    """The boot record imgtool puts into an image: a CBOR map of claims."""
    return (b"\xa5\x01\x63SPE\x04\x652.3.1" + bytes([claim, 0x58, len(signer)]) + signer +
            b"\x06\x66SHA256\x02\x58\x20" + b"\x33" * 32 + more)


def write_signing_keys(work):
    """The secure key the build's cache names and the non-secure one it
    exports; returns the DER of both public halves."""
    secure = os.path.join(work, "tf-m", "secure.pem")
    keys = [new_key(secure), new_key(os.path.join(
        work, "build", "api_ns", "image_signing", "keys", "non_secure.pem"))]
    write(os.path.join(work, "build", "CMakeCache.txt"), "MCUBOOT_KEY_S:FILEPATH=%s\n" % secure)
    return keys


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


class AttestManifestTest(unittest.TestCase):
    """scripts/tfm-attest-manifest.py on a checkout's two files."""

    def close(self, **files):
        """Runs the script on a checkout with those files; returns the process,
        the checkout and the output directory."""
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = os.path.realpath(tmp.name)
        tfm, out = os.path.join(root, "tf-m"), os.path.join(root, "out")
        write_tfm_manifests(tfm, **files)
        proc = subprocess.run(["python3", "-B", ATTEST_MANIFEST, tfm, out],
                              capture_output=True, text=True, timeout=60)
        return proc, tfm, out

    def test_the_copies_differ_in_the_field_and_the_paths_only(self):
        proc, tfm, out = self.close()
        self.assertEqual(proc.returncode, 0, proc.stderr)
        listing = os.path.join(out, "tfm_manifest_list.yaml")
        closed = os.path.join(out, "tfm_initial_attestation.yaml")
        self.assertEqual(proc.stdout, listing + "\n")
        with open(closed, encoding="utf-8") as f:
            self.assertEqual(f.read(), ATTEST_YAML.replace(
                ATTEST_FIELD, ATTEST_FIELD.replace("true", "false")))
        # TF-M's own tool resolves a relative path from the list's directory,
        # and the copy is in another one.
        with open(listing, encoding="utf-8") as f:
            self.assertEqual(f.read(), LIST_YAML
                             .replace('"manifest": "../' + CRYPTO_PATH,
                                      '"manifest": "' + os.path.join(tfm, CRYPTO_PATH))
                             .replace('"manifest": "../' + ATTEST_PATH,
                                      '"manifest": "' + closed))
        # The checkout stays as it was fetched.
        with open(os.path.join(tfm, ATTEST_PATH), encoding="utf-8") as f:
            self.assertEqual(f.read(), ATTEST_YAML)

    def test_a_path_from_the_root_of_tfm_is_found_there(self):
        proc, tfm, out = self.close(listing=LIST_YAML.replace("../" + CRYPTO_PATH, CRYPTO_PATH))
        self.assertEqual(proc.returncode, 0, proc.stderr)
        with open(os.path.join(out, "tfm_manifest_list.yaml"), encoding="utf-8") as f:
            self.assertIn('"manifest": "%s"' % os.path.join(tfm, CRYPTO_PATH), f.read())

    def test_a_manifest_without_the_one_field_to_change_is_refused(self):
        for name, field in (("no field", ""), ("two fields", ATTEST_FIELD * 2),
                            ("closed already", ATTEST_FIELD.replace("true", "false")),
                            ("one of each", ATTEST_FIELD + ATTEST_FIELD.replace("true", "false")),
                            ("another spelling", ATTEST_FIELD.replace("true", '"yes"')),
                            ("in a comment", "#" + ATTEST_FIELD)):
            with self.subTest(name):
                proc, _, out = self.close(attest=ATTEST_YAML.replace(ATTEST_FIELD, field))
                self.assertEqual((proc.returncode, proc.stdout), (1, ""))
                self.assertIn('does not hold "non_secure_clients": true exactly once', proc.stderr)
                self.assertFalse(os.path.exists(out))

    def test_a_list_that_does_not_name_the_manifest_once_is_refused(self):
        entry = list_entry("../" + ATTEST_PATH)
        for count in (0, 2):
            with self.subTest(count=count):
                proc, _, out = self.close(listing=LIST_YAML.replace(entry, entry * count))
                self.assertEqual((proc.returncode, proc.stdout), (1, ""))
                self.assertIn("%d times, not once" % count, proc.stderr)
                self.assertFalse(os.path.exists(out))


class DummyDataTest(unittest.TestCase):
    """scripts/tfm-dummy-data.py on a build tree and one image."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = os.path.realpath(tmp.name)
        self.image = os.path.join(self.work, "bl2.bin")

    def check(self, body):
        with open(self.image, "wb") as f:
            f.write(body)
        return subprocess.run(["python3", "-B", DUMMY_DATA, os.path.join(self.work, "build"), self.image],
                              capture_output=True, text=True, timeout=60)

    def test_each_dummy_value_is_found_whole(self):
        write_signing_keys(self.work)
        for name, value in dummy_data().items():
            with self.subTest(name):
                # Not aligned, between other bytes.
                proc = self.check(b"\xff" * 33 + value + b"\xff")
                self.assertEqual((proc.returncode, proc.stdout), (1, ""))
                self.assertEqual(proc.stderr, "tfm-dummy-data: %s holds %s\n" % (self.image, name))
                # Part of one is not it: every TF-M build holds 8 bytes of one.
                self.assertEqual(self.check(value[:-1]).returncode, 0)

    def test_only_a_place_that_names_the_signer_may_hold_a_test_keys_hash(self):
        digest = hashlib.sha256(write_signing_keys(self.work)[0]).digest()
        held = "tfm-dummy-data: %s holds the hash of the test key secure.pem\n" % self.image
        image = signed_image(b"\xa5" * 40, [(0x10, b"\x11" * 32), (0x01, digest), (0x22, b"\x30" * 70)])
        protected = signed_image(b"\xa5" * 40, [(0x01, digest)], protected=[(0x50, bytes(4))])
        for what, body in (("signed", image), ("with a protected list", protected),
                           ("padded to its slot", image + b"\xff" * 64),
                           ("signer of the boot record", signed_image(
                               b"\xa5" * 40, [(0x10, b"\x11" * 32)], protected=[(0x60, boot_record(digest))]))):
            with self.subTest(what):
                proc = self.check(body)
                self.assertEqual((proc.returncode, proc.stderr), (0, ""))
        magic = len(protected) - 40

        def recorded(record):
            return signed_image(b"\xa5", [(0x10, b"\x11" * 32)], protected=[(0x60, record)])
        refused = (
            ("in the image too", signed_image(digest, [(0x01, digest)])),
            ("after the last field", image + digest),
            ("in another field", signed_image(b"\xa5", [(0x02, digest)])),
            ("inside a longer field", signed_image(b"\xa5", [(0x01, digest + b"\0")])),
            ("in the protected list", signed_image(b"\xa5", [], protected=[(0x01, digest)])),
            ("no image header", b"\0" + image[1:]),
            ("a list cut short", image[:-1]),
            ("a field past the list's end", signed_image(b"\xa5", [(0x01, digest)], extra=b"\x10\0\x20\0")),
            ("half a field at the end", signed_image(b"\xa5", [(0x01, digest)], extra=b"\x10\0")),
            ("a list of another magic", protected[:magic] + b"\0" + protected[magic + 1:]),
            ("in another claim of the boot record", recorded(boot_record(digest, claim=2))),
            ("inside a longer signer", recorded(boot_record(digest + b"\0"))),
            ("a second signer in the boot record", recorded(
                b"\xa2" + (b"\x05\x58\x20" + digest) * 2)),
            ("a boot record that goes on after its claims", recorded(boot_record(digest, more=b"\0"))),
            ("a boot record cut short", recorded(boot_record(digest)[:-1])),
            ("a boot record that is no map", recorded(b"\x85" + boot_record(digest)[1:])),
            ("a boot record in another field", signed_image(
                b"\xa5", [], protected=[(0x61, boot_record(digest))])),
            ("a boot record in the unprotected list", signed_image(b"\xa5", [(0x60, boot_record(digest))])),
        )
        for what, body in refused:
            with self.subTest(what):
                proc = self.check(body)
                self.assertEqual((proc.returncode, proc.stderr), (1, held))
        # Neither place excuses a dummy value.
        for name, value in dummy_data().items():
            for body in (signed_image(b"\xa5", [(0x01, value)]), recorded(boot_record(value))):
                with self.subTest(name):
                    proc = self.check(body)
                    self.assertEqual(proc.returncode, 1)
                    self.assertIn(" holds %s\n" % name, proc.stderr)

    def test_the_dummy_values_have_the_lengths_tfm_gives_them(self):
        values = list(dummy_data().values())
        self.assertEqual([len(v) for v in values], [32, 32, 64])
        self.assertEqual(values[0], bytes(i % 16 for i in range(32)))
        self.assertEqual(len(set(values)), 3)

    def test_the_hash_of_a_key_the_build_signed_with_is_found(self):
        keys = write_signing_keys(self.work)
        rsa = os.path.join(self.work, "build", "api_ns", "image_signing", "keys", "rsa.pem")
        keys.append(new_key(rsa, ("RSA", "-pkeyopt", "rsa_keygen_bits:2048")))
        # The key inside the SubjectPublicKeyInfo: a P-256 point is its last
        # 65 bytes, and openssl writes an RSAPublicKey by itself.
        inner = [k[-65:] for k in keys[:2]] + [subprocess.run(
            ["openssl", "rsa", "-in", rsa, "-RSAPublicKey_out", "-outform", "DER"],
            check=True, capture_output=True).stdout]
        for pem, der, key in zip(("secure.pem", "non_secure.pem", "rsa.pem"), keys, inner):
            for form in (der, key):
                for h in (hashlib.sha256, hashlib.sha384):
                    with self.subTest(pem, form=len(form), hash=h().name):
                        proc = self.check(b"\xff" + h(form).digest())
                        self.assertEqual(proc.returncode, 1)
                        self.assertIn("holds the hash of the test key %s\n" % pem, proc.stderr)
            # The signed image carries the key itself, for BL2 to hash.
            self.assertEqual(self.check(der).returncode, 0)

    def test_a_public_key_file_is_read_too(self):
        der = write_signing_keys(self.work)[0]
        pub = os.path.join(self.work, "public.pem")
        subprocess.run(["openssl", "pkey", "-in", os.path.join(self.work, "tf-m", "secure.pem"),
                        "-pubout", "-out", pub], check=True, capture_output=True)
        write(os.path.join(self.work, "build", "CMakeCache.txt"), "MCUBOOT_KEY_S:FILEPATH=%s\n" % pub)
        proc = self.check(hashlib.sha256(der).digest())
        self.assertEqual(proc.returncode, 1)
        self.assertIn("holds the hash of the test key public.pem\n", proc.stderr)

    def test_a_build_whose_keys_cannot_be_read_is_refused(self):
        cache = os.path.join(self.work, "build", "CMakeCache.txt")
        for name, body, words in (("no key", "OTHER_KEY:FILEPATH=/x.pem\n", "names no signing key"),
                                  ("no such key", "MCUBOOT_KEY_S:FILEPATH=/none.pem\n",
                                   "cannot read the key /none.pem")):
            with self.subTest(name):
                write(cache, body)
                proc = self.check(b"")
                self.assertEqual((proc.returncode, proc.stdout), (1, ""))
                self.assertIn(words, proc.stderr)


class TfmBuildTest(unittest.TestCase):
    def run_script(self, args=None, head=TFM_COMMIT, symbols=GOOD_SYMBOLS, cwd=None,
                   work_rel="work", dev=False, platform=PLATFORM, spe_config=SPE_CONFIG,
                   ob_left=(), attest=ATTEST_YAML, holds=None, linked=LINKED, validated=0,
                   v3=None, env=None, corrupt=0):
        """Runs the script with PLATFORM and the case's work directory
        (after --dev-inputs when dev), whose build exported spe_config and
        left the option-byte switches ob_left on (None: no compile record).
        attest is the pinned attestation manifest; holds gives an image of
        IMAGES its content (None: that image is not there), or is called with
        the signing keys' public halves for the same. linked is what the secure
        image's link named (None: no map); validated is cyclonedx's status.
        v3 is the board of --uccs-v3, env more of the environment, and corrupt
        what one byte of the built secure image is changed by after its hash."""
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = os.path.realpath(tmp.name)
        work = os.path.join(root, work_rel)
        stub = os.path.join(root, "stub")
        exe = stat.S_IRWXU
        os.makedirs(os.path.join(work, "tf-m", ".git"))
        write(os.path.join(work, "venv", "bin", "python"), OK, exe)
        write(os.path.join(work, "venv", "bin", "pip"), OK, exe)
        write_tfm_manifests(os.path.join(work, "tf-m"), attest=attest)
        keys = write_signing_keys(work)
        contents = dict.fromkeys(IMAGES, b"")
        contents.update(holds(keys) if callable(holds) else holds or {})
        os.makedirs(os.path.join(work, "build", "bin"))
        for image, body in contents.items():
            if body is not None:
                with open(os.path.join(work, "build", "bin", image), "wb") as f:
                    f.write(body)
        # What an earlier build left: the SBOM, and version 3's id header and reference.
        write(os.path.join(work, "build", "bin", "tfm_s.cdx.json"), "stale")
        write(os.path.join(work, "alias-v3", "alias_v3_id.h"), "stale")
        write(os.path.join(work, "build", "bin", "tfm_s.coswid"), "stale")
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
        if v3:
            write(os.path.join(stub, "secure.py"), V3_SECURE % (HERE, corrupt))
            write(os.path.join(work, "build", "build.ninja"),
                  "build bin/tfm_s.axf: C_EXECUTABLE_LINKER__tfm_s_MinSizeRel a.o\n"
                  "  LINK_LIBRARIES = -lgcc\n")
        env = dict(os.environ, **(env or {}))
        env["PATH"] = os.path.join(stub, "bin") + os.pathsep + env.get("PATH", "")
        env["STUB"] = stub
        if args is None:
            args = ["--dev-inputs"] * dev + (["--uccs-v3", v3] if v3 else []) + [platform, work]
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

    def test_builds_with_the_partition_and_the_attestation_service(self):
        proc, work, cmake_calls, _ = self.run_script()
        self.assertEqual(proc.returncode, 0, proc.stderr)
        args = self.configure(cmake_calls)
        self.assertIn("-DTFM_PLATFORM=%s" % PLATFORM, args)
        self.assertIn("-DTFM_PARTITION_INITIAL_ATTESTATION=ON", args)
        self.assertIn("-DTFM_MANIFEST_LIST=%s"
                      % os.path.join(work, "attest", "tfm_manifest_list.yaml"), args)
        self.assertIn("-DTFW_PARTITION_DICE=ON", args)
        self.assertIn("-DTFM_EXTRA_MANIFEST_LIST_FILES=%s"
                      % os.path.join(PARTITION, "manifest_list.yaml"), args)
        self.assertIn("-DTFM_EXTRA_PARTITION_PATHS=%s" % PARTITION, args)
        self.assertEqual(args[:4], ["-S", os.path.join(work, "tf-m"),
                                    "-B", os.path.join(work, "build")])
        self.assertEqual(cmake_calls[1:], ["--build %s -- install" % os.path.join(work, "build")])
        self.assertIn("secure image: %s" % os.path.join(work, "build", "bin", "tfm_s.axf"),
                      proc.stdout)

    def test_version_three_gives_the_secure_image_its_layer_and_reference(self):
        proc, work, cmake_calls, _ = self.run_script(v3="mps2-an505", platform="arm/mps2/an521",
                                                     env={"TFW_ALIAS_V3_VERSION": "9.8.7"})
        self.assertEqual(proc.returncode, 0, proc.stderr)
        ids = os.path.join(work, "alias-v3")
        args = self.configure(cmake_calls)
        for want in ("-DTFW_DICE_UCCS_V3=ON", "-DTFW_HWMODEL_BOARD=0x000Au", "-DTFW_DICE_ID_DIR=" + ids):
            self.assertIn(want, args)
        self.assertEqual(cmake_calls[1:], ["--build %s -- install" % os.path.join(work, "build")])
        # The two headers alias_tmpl_v3.c reads, and the board number for the
        # program that computes the expected certificate.
        with open(os.path.join(ids, "alias_v3_id.h"), encoding="utf-8") as f:
            text = f.read()
        self.assertRegex(text, r"(?m)^ \* tag name tfw:mps2-an505:tfm-s:9\.8\.7:[0-9a-f]{64}$")
        self.assertIn(" * layers fw, s */", text)
        self.assertIn('TFW_ALIAS_V3_SW_VERSION "9.8.7"', text)
        self.assertNotIn(work, text)
        with open(os.path.join(ids, "alias_v3_layout.h"), encoding="utf-8") as f:
            layout = f.read()
        self.assertRegex(layout, r"(?m)^#define TFW_ALIAS_V3_SW_VERSION_LEN +5u$")
        self.assertIn("#define TFW_ALIAS_V3_FW_S_F_CLAIMS ", layout)
        with open(os.path.join(ids, "cflags"), encoding="utf-8") as f:
            self.assertEqual(f.read(), "-DTFW_HWMODEL_BOARD=0x000Au\n")
        # The reference: the header's tag-id, and "s" alone, the signed image's hash.
        tag = bytes(int(b, 16) for b in re.search("TAG_ID (.*)", text).group(1).split(","))
        with open(os.path.join(work, "build", "bin", "tfm_s_signed.bin"), "rb") as f:
            image = f.read()
        reference = os.path.join(work, "build", "bin", "tfm_s.coswid")
        with open(reference, "rb") as f:
            self.assertEqual(f.read(), ref_coswid.reference(
                tag, "9.8.7", [("s", hashlib.sha256(image[:0x40 + 6 + 16]).digest())]))
        self.assertIn("reference: %s\n" % reference, proc.stdout)

    def test_the_platform_and_kind_of_build_are_in_the_secure_tag_id(self):
        tags = set()
        for case in ({}, {"dev": True, "symbols": GOOD_SYMBOLS + [DEV_MARKER]},
                     {"platform": "arm/mps3/an524"}, {"v3": "stm32h573i-dk"}):
            proc, work, _, _ = self.run_script(**{"v3": "mps2-an505", "platform": "arm/mps2/an521", **case})
            self.assertEqual(proc.returncode, 0, proc.stderr)
            with open(os.path.join(work, "alias-v3", "alias_v3_id.h"), encoding="utf-8") as f:
                tags.add(re.search("TAG_ID (.*)", f.read()).group(1))
        self.assertEqual(len(tags), 4)

    def test_a_secure_image_whose_hash_is_not_its_own_gets_no_reference(self):
        proc, work, _, _ = self.run_script(v3="mps2-an505", platform="arm/mps2/an521", corrupt=1)
        self.assertEqual((proc.returncode, "secure image:" in proc.stdout), (1, False))
        self.assertIn("IMAGE_TLV_SHA256 is not the image's SHA-256", proc.stderr)
        self.assertFalse(os.path.exists(os.path.join(work, "build", "bin", "tfm_s.coswid")))

    def test_version_three_needs_a_board_with_a_number_and_a_version(self):
        for v3, env, why in (("no-such-board", {}, "no-such-board states no TFW_HWMODEL_BOARD"),
                             ("../x", {}, "is not a board"),
                             ("mps2-an505", {"TFW_ALIAS_V3_VERSION": "1 2"}, "the software version must be")):
            with self.subTest(v3=v3, env=env):
                proc, _, cmake_calls, _ = self.run_script(v3=v3, platform="arm/mps2/an521", env=env)
                self.assertEqual((proc.returncode, cmake_calls), (1, []))
                self.assertIn(why, proc.stderr)

    def test_a_build_without_version_three_says_nothing_of_it(self):
        proc, work, cmake_calls, _ = self.run_script(env={"TFW_ALIAS_V3_VERSION": "9.8.7"})
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertEqual([a for a in self.configure(cmake_calls) if re.search("UCCS|HWMODEL|ID_DIR", a)],
                         ["-DTFW_DICE_UCCS_V3=OFF"])
        self.assertFalse(os.path.exists(os.path.join(work, "alias-v3")))
        self.assertFalse(os.path.exists(os.path.join(work, "build", "bin", "tfm_s.coswid")))
        self.assertNotIn("reference:", proc.stdout)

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

    def test_the_attestation_service_is_closed_to_the_non_secure_side(self):
        # On every platform, a development build included: what TF-M is handed
        # is a copy of its list whose attestation manifest is closed.
        for platform in (PLATFORM, "arm/mps2/an521", "arm/mps3/an524"):
            for dev in (False, True):
                with self.subTest(platform=platform, dev=dev):
                    proc, work, cmake_calls, _ = self.run_script(
                        platform=platform, dev=dev, symbols=GOOD_SYMBOLS + [DEV_MARKER] * dev)
                    self.assertEqual(proc.returncode, 0, proc.stderr)
                    listing, = [a.partition("=")[2] for a in self.configure(cmake_calls)
                                if a.startswith("-DTFM_MANIFEST_LIST=")]
                    with open(listing, encoding="utf-8") as f:
                        named, = re.findall(r'"manifest": "(.*tfm_initial_attestation\.yaml)"', f.read())
                    self.assertFalse(named.startswith(os.path.join(work, "tf-m")), named)
                    with open(named, encoding="utf-8") as f:
                        self.assertEqual(re.findall(r'"non_secure_clients": (\w+)', f.read()), ["false"])

    def test_an_attestation_manifest_that_cannot_be_closed_stops_before_cmake(self):
        proc, _, cmake_calls, _ = self.run_script(attest=ATTEST_YAML.replace(ATTEST_FIELD, ""))
        self.assertEqual(proc.returncode, 1)
        self.assertIn("cannot close TF-M's attestation service", proc.stderr)
        self.assertEqual((cmake_calls, proc.stdout), ([], ""))

    def test_only_a_development_build_takes_the_dummy_provisioning_data(self):
        for dev, want in ((False, ["-DTFM_DUMMY_PROVISIONING=OFF"]), (True, [])):
            with self.subTest(dev=dev):
                proc, _, cmake_calls, _ = self.run_script(
                    dev=dev, symbols=GOOD_SYMBOLS + [DEV_MARKER] * dev)
                self.assertEqual(proc.returncode, 0, proc.stderr)
                self.assertEqual([a for a in self.configure(cmake_calls) if "PROVISIONING" in a], want)

    def test_a_release_build_that_holds_dummy_provisioning_data_is_refused(self):
        def test_key(keys):
            return {"bl2.bin": hashlib.sha256(keys[0]).digest()}
        cases = [(name, {image: value}) for name, value in dummy_data().items() for image in IMAGES]
        for name, holds in cases + [("the hash of the test key secure.pem", test_key)]:
            with self.subTest(name, holds=holds):
                proc, _, _, _ = self.run_script(holds=holds)
                self.assertEqual((proc.returncode, proc.stdout), (1, ""))
                self.assertIn(" holds %s\n" % name, proc.stderr)
                self.assertIn("without --dev-inputs holds TF-M's dummy provisioning data", proc.stderr)
        # A development build is made of it.
        proc, _, _, _ = self.run_script(holds=cases[0][1], dev=True, symbols=GOOD_SYMBOLS + [DEV_MARKER])
        self.assertEqual(proc.returncode, 0, proc.stderr)

    def test_a_release_build_with_an_image_missing_is_refused(self):
        # An image the check cannot read is not one it has passed.
        proc, _, _, _ = self.run_script(holds={"bl2.bin": None})
        self.assertEqual((proc.returncode, proc.stdout), (1, ""))
        self.assertIn("cannot read", proc.stderr)
        self.assertIn("bl2.bin", proc.stderr)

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
        for platform, extra in ((PLATFORM, ["-DCMAKE_PROJECT_INCLUDE=%s;%s" % (injected, NO_DUMMY_OTP)]),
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

    def test_only_a_development_bl2_keeps_the_boards_filled_storage_area(self):
        for dev in (False, True):
            with self.subTest(dev=dev):
                proc, _, cmake_calls, _ = self.run_script(
                    dev=dev, symbols=GOOD_SYMBOLS + [DEV_MARKER] * dev, ob_left=())
                self.assertEqual(proc.returncode, 0, proc.stderr)
                got = [a for a in self.configure(cmake_calls) if "PROJECT_INCLUDE" in a]
                self.assertEqual(len(got), 1)
                self.assertIn("tfm-bl2-no-option-bytes.cmake", got[0])
                self.assertEqual(NO_DUMMY_OTP in got[0], not dev)
        with open(NO_DUMMY_OTP, encoding="utf-8") as f:
            self.assertIn(os.path.basename(BLANK_OTP), f.read())
        # The area is TF-M's own type at the place its linker script keeps, and holds nothing.
        with open(BLANK_OTP, encoding="utf-8") as f:
            self.assertRegex(f.read(), r'section\("\.BL2_OTP_Const"\)\)\)\n'
                                       r"const struct flash_otp_nv_counters_region_t otp_stm_provision = \{ 0 \};")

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
        self.assertEqual(re.findall(r'"(\w+)"', deps),
                         ["TFM_CRYPTO", "TFM_ATTESTATION_SERVICE"])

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

    def test_secure_image_without_the_attestation_service_is_refused(self):
        proc, _, _, _ = self.run_script(symbols=[s for s in GOOD_SYMBOLS if s != ATTEST_SYMBOL])
        self.assertEqual((proc.returncode, proc.stdout), (1, ""))
        self.assertIn("TF-M's attestation service is not in", proc.stderr)

    def test_forbidden_symbols_are_refused(self):
        for sym in ["0c003000 T uECC_sign", "0c003000 T tfw_sha256",
                    "0c003000 T tfw_sha256_update", "0c003000 T tfw_hmac_sha256"]:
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
