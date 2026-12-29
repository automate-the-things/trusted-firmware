#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Refuse an image that holds TF-M's dummy provisioning data (#1555;
# scripts/tfm-build.sh without --dev-inputs, make tfm-image-set). Why:
# docs/manifest-device-layers/engineering.md, "MCUboot's measurements under
# TF-M".
#
# scripts/tfm-dummy-data.py BUILD IMAGE...
#
# BUILD is a TF-M build tree, IMAGE an ELF file or a binary of it. Each is
# searched for the dummy hardware unique key, the dummy attestation key and the
# dummy entropy seed, and for the hash of each public key whose private half
# the build signed with: TF-M's own test keys, which are public. The keys come
# from the build itself: the .pem files its CMakeCache.txt names in MCUBOOT_
# variables, and those it exports in api_ns/image_signing/keys. A build that
# names no key is refused: its hashes could not be looked for.
#
# Whole values only. Every TF-M build holds the first 8 bytes of the dummy
# attestation key, which its own check for dummy keys compares with.
#
# A BL2 that is built with the public key itself (MCUBOOT_BUILTIN_KEY), and not
# with its hash, passes here: that key is the build's signing key, not
# provisioning data.
import hashlib
import re
import subprocess
import sys
from pathlib import Path

# platform/ext/common/provisioning.c, at the pin in scripts/tfm-pins.sh:
# public test values, compiled in under TFM_DUMMY_PROVISIONING.
DUMMY = {
    "the dummy hardware unique key": bytes(range(16)) * 2,
    "the dummy attestation key": bytes.fromhex(
        "a9b454b26d6f90a4 ea31193564cba91f ec6f9a002a7dc050 4b92a1937134585f"),
    "the dummy entropy seed": bytes.fromhex(
        "12132334 0a058978 a3668c0d 975553ca b5761862 29c6b679 75c85a8d 9e118f85"
        "dec45f66 2152f939 d9779328 b05e02fa 58b416c8 0f3891bb 2817cd8a c9537266"),
}
CACHED_KEY = re.compile(r"^MCUBOOT_\w+:\w+=(.+\.pem)$", re.M)


def die(msg):
    print(f"tfm-dummy-data: {msg}", file=sys.stderr)
    sys.exit(1)


def read(path):
    try:
        return path.read_bytes()
    except OSError as e:
        die(f"cannot read {path}: {e.strerror}")


def key_files(build):
    """The .pem files the build signed with, each once."""
    cache = read(build / "CMakeCache.txt").decode(errors="replace")
    named = [Path(p) for p in CACHED_KEY.findall(cache)]
    exported = sorted((build / "api_ns" / "image_signing" / "keys").glob("*.pem"))
    if not named + exported:
        die(f"{build} names no signing key, so the hashes of TF-M's test keys cannot be looked for")
    return list(dict.fromkeys(named + exported))


def public_key(pem):
    """The DER SubjectPublicKeyInfo of a private or a public key file."""
    for form in ([], ["-pubin"]):
        proc = subprocess.run(["openssl", "pkey", "-in", str(pem), *form, "-pubout", "-outform", "DER"],
                              stdin=subprocess.DEVNULL, capture_output=True)
        if proc.returncode == 0:
            return proc.stdout
    die(f"cannot read the key {pem}")


def tlv(der, at):
    """The first content byte of the DER element at at, and the byte after it."""
    size, at = der[at + 1], at + 2
    if size & 0x80:
        more = size & 0x7F
        size, at = int.from_bytes(der[at:at + more], "big"), at + more
    return at, at + size


def key_hashes(der):
    """Each hash BL2 may know the key by: over the SubjectPublicKeyInfo, or
    over the key in its bit string (an RSAPublicKey, or a point)."""
    _, algorithm_end = tlv(der, tlv(der, 0)[0])
    bits, _ = tlv(der, algorithm_end)
    return [h(form).digest() for form in (der, der[bits + 1:])
            for h in (hashlib.sha256, hashlib.sha384, hashlib.sha512)]


def main(argv):
    if len(argv) < 3:
        die("usage: tfm-dummy-data.py BUILD IMAGE...")
    build = Path(argv[1])
    values = [(name, value) for name, value in DUMMY.items()]
    keys = key_files(build)
    for pem in keys:
        values += [(f"the hash of the test key {pem.name}", h) for h in key_hashes(public_key(pem))]
    found = []
    for image in map(Path, argv[2:]):
        body = read(image)
        found += dict.fromkeys(f"{image} holds {name}" for name, value in values if value in body)
    if found:
        die("\ntfm-dummy-data: ".join(found))
    print("no dummy provisioning data, and no hash of " + ", ".join(k.name for k in keys))


if __name__ == "__main__":
    main(sys.argv)
