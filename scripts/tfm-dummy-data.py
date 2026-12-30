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
# Two places are left out, in which an image that MCUboot signed names its own
# signing key by hash: the field IMAGE_TLV_KEYHASH, and the signer in the boot
# record, IMAGE_TLV_BOOT_RECORD, which the image carries for the attestation
# token. They say who signed the image, not whom the image trusts. The same hash
# anywhere else is refused, and so is a dummy key or seed in either place.
#
# Whole values only. Every TF-M build holds the first 8 bytes of the dummy
# attestation key, which its own check for dummy keys compares with.
#
# A BL2 that is built with the public key itself (MCUBOOT_BUILTIN_KEY), and not
# with its hash, passes here: that key is the build's signing key, not
# provisioning data.
import hashlib
import re
import struct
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
# MCUboot's bootutil/image.h, and the signer's claim in imgtool's boot_record.py.
IMAGE_MAGIC, UNPROTECTED_MAGIC, PROTECTED_MAGIC = 0x96F3B83D, 0x6907, 0x6908
KEYHASH, BOOT_RECORD, SIGNER_ID = 0x01, 0x60, 5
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


def fields_of(body, at, magic):
    """The fields (kind, first byte, byte after) of the list at at, or None
    when no whole list with that magic is there."""
    if at + 4 > len(body):
        return None
    found, total = struct.unpack_from("<HH", body, at)
    end = at + total
    if found != magic or end > len(body):
        return None
    at += 4
    fields = []
    while at < end:
        if at + 4 > end:
            return None
        kind, size = struct.unpack_from("<HH", body, at)
        at += 4
        if at + size > end:
            return None
        fields.append((kind, at, at + size))
        at += size
    return fields


def recorded_signer(body, at, end):
    """Where the boot record in body[at:end] holds its signer: a set of one
    (first byte, byte after), empty for a record not in imgtool's shape.

    imgtool's boot_record.py: a CBOR map of at most 23 claims, each a small number
    with a text or a byte string shorter than 256 bytes."""
    if at >= end or body[at] >> 5 != 5 or body[at] & 0x1F > 23:
        return set()
    claims, at = body[at] & 0x1F, at + 1
    places = []
    for _ in range(claims):
        if at + 2 > end or body[at] > 23:
            return set()
        claim, kind, size = body[at], body[at + 1] >> 5, body[at + 1] & 0x1F
        at += 2
        if size == 24 and at < end:
            size, at = body[at], at + 1
        elif size > 23:
            return set()
        if kind not in (2, 3) or at + size > end:
            return set()
        if claim == SIGNER_ID:
            places.append((at, at + size))
        at += size
    return set(places) if at == end and len(places) == 1 else set()


def signer_fields(body):
    """Where a signed image names its signing key: each (first byte, byte after).

    MCUboot's bootutil/image.h: a 32-byte header, the image, a protected list
    of fields when the header gives it a length, the one with the boot record,
    and the unprotected list, the one with the key's hash. An image not in that
    shape has no such place."""
    if len(body) < 32:
        return set()
    magic, _, header, protected, size = struct.unpack_from("<IIHHI", body)
    at = header + size
    if magic != IMAGE_MAGIC or header < 32:
        return set()
    record = fields_of(body, at, PROTECTED_MAGIC) if protected else []
    if record is None or (protected and struct.unpack_from("<H", body, at + 2)[0] != protected):
        return set()
    unprotected = fields_of(body, at + protected, UNPROTECTED_MAGIC)
    if unprotected is None:
        return set()
    places = {(first, after) for kind, first, after in unprotected if kind == KEYHASH}
    for kind, first, after in record:
        if kind == BOOT_RECORD:
            places |= recorded_signer(body, first, after)
    return places


def holds(body, value, left_out=()):
    """Whether value is in body anywhere but in exactly a place of left_out."""
    at = body.find(value)
    while at >= 0 and (at, at + len(value)) in left_out:
        at = body.find(value, at + 1)
    return at >= 0


def main(argv):
    if len(argv) < 3:
        die("usage: tfm-dummy-data.py BUILD IMAGE...")
    build = Path(argv[1])
    keys = key_files(build)
    hashes = [(f"the hash of the test key {pem.name}", h)
              for pem in keys for h in key_hashes(public_key(pem))]
    found = []
    for image in map(Path, argv[2:]):
        body = read(image)
        signer = signer_fields(body)
        names = [name for name, value in DUMMY.items() if holds(body, value)]
        names += [name for name, value in hashes if holds(body, value, signer)]
        found += dict.fromkeys(f"{image} holds {name}" for name in names)
    if found:
        die("\ntfm-dummy-data: ".join(found))
    print("no dummy provisioning data, and no hash of " + ", ".join(k.name for k in keys))


if __name__ == "__main__":
    main(sys.argv)
