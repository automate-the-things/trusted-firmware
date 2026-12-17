#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""The reference CoSWID of one firmware image (#1555, the claims-layout ADR
decision 2): what the build shipped, for a Verifier to set against what the
device observed.

The device's version-3 claims set carries an evidence CoSWID (RFC 9393) whose
evidence (3) item lists one file-entry per layer, {hash (7): [1, sha-256],
fs-name (24): name}. This writes the matching reference tag for the image:
the same tag-id, software-name, entity, tag-version and software-version, and
a payload (6) item with one file-entry per layer under the same fs-names. The
Verifier finds the reference by tag-id and matches the file-entries by
fs-name. file is one-or-more<file-entry> (RFC 9393 section 2.9.2): one layer
is the bare entry, two or more an array, as the evidence sends them.

The tag-id is the image's: a name-based UUID (RFC 9562 version 5, URL
namespace) over the name mk/firmware.mk composes, which the build also bakes
into the firmware (--tag-id-for prints it, --c as a C byte list).

The bytes are deterministic CBOR (RFC 8949 section 4.2.1): the items in
src/caps/uccs_v3.c's order, every head in its shortest form.
"""
import argparse
import re
import sys
import uuid

SOFTWARE_NAME = "tfw"

# CoSWID map keys, RFC 9393 section 2.3.
CO_TAG_ID, CO_SOFTWARE_NAME, CO_ENTITY = 0, 1, 2
CO_PAYLOAD, CO_HASH, CO_TAG_VERSION, CO_SOFTWARE_VERSION = 6, 7, 12, 13
CO_FILE, CO_FS_NAME, CO_ENTITY_NAME, CO_ROLE = 17, 24, 31, 33
ROLE_TAG_CREATOR = 1
NI_SHA256 = 1  # IANA Named Information Hash Algorithm registry

# The ADR's layer fs-names, fixed in the go-xkms profile.
LAYERS = ("boot", "fw", "app", "s", "m7", "ta")

# What the firmware sends for a layer whose measurement is missing at run time
# (the application stopped, or one that supplies no evidence): the ADR's
# decision 2 keeps it apart from every reference digest, so a reference never
# carries it, or a Verifier would accept the absent layer.
MISSING = bytes(32)


def tag_id_for(name):
    """The image's 16-byte tag-id for the build's name."""
    return uuid.uuid5(uuid.NAMESPACE_URL, name).bytes


def head(major, n):
    if n < 24:
        return bytes([(major << 5) | n])
    if n < 0x100:
        return bytes([(major << 5) | 24, n])
    if n < 0x10000:
        return bytes([(major << 5) | 25]) + n.to_bytes(2, "big")
    return bytes([(major << 5) | 26]) + n.to_bytes(4, "big")


def uint(n):
    return head(0, n)


def bstr(b):
    return head(2, len(b)) + b


def tstr(s):
    b = s.encode("ascii")
    return head(3, len(b)) + b


def reference(tag_id, version, layers):
    """The image's reference CoSWID, deterministic CBOR. layers is a list of
    (fs-name, sha-256) in the evidence's order."""
    if len(tag_id) != 16:
        raise ValueError(f"a tag-id is a 16-byte UUID, not {len(tag_id)} bytes")
    if not 1 <= len(version.encode("ascii")) <= 255:
        raise ValueError("the software version is 1 to 255 bytes")
    if not layers:
        raise ValueError("an image has at least one layer")
    entries = b""
    for fs_name, digest in layers:
        if fs_name not in LAYERS:
            raise ValueError(f"fs-name {fs_name!r} is not one of the ADR's layers {LAYERS}")
        if len(digest) != 32:
            raise ValueError(f"a sha-256 digest is 32 bytes, not {len(digest)}")
        if digest == MISSING:
            raise ValueError(f"layer {fs_name!r}: 32 zero bytes is the digest the firmware "
                             "sends for a missing measurement, never a reference")
        entries += (head(5, 2)
                    + uint(CO_HASH) + head(4, 2) + uint(NI_SHA256) + bstr(digest)
                    + uint(CO_FS_NAME) + tstr(fs_name))
    files = entries if len(layers) == 1 else head(4, len(layers)) + entries
    entity = (head(5, 2)
              + uint(CO_ENTITY_NAME) + tstr(SOFTWARE_NAME)
              + uint(CO_ROLE) + uint(ROLE_TAG_CREATOR))
    return (head(5, 6)
            + uint(CO_TAG_ID) + bstr(tag_id)
            + uint(CO_SOFTWARE_NAME) + tstr(SOFTWARE_NAME)
            + uint(CO_ENTITY) + entity
            + uint(CO_PAYLOAD) + head(5, 1) + uint(CO_FILE) + files
            + uint(CO_TAG_VERSION) + uint(0)
            + uint(CO_SOFTWARE_VERSION) + tstr(version))


def main(argv=None):
    ap = argparse.ArgumentParser(description="Write an image's reference CoSWID.")
    ap.add_argument("--tag-id-for", metavar="NAME",
                    help="print the tag-id for the build's NAME and exit")
    ap.add_argument("--c", action="store_true",
                    help="with --tag-id-for: print it as a C byte list")
    ap.add_argument("--tag-name", help="the build's name, whose tag-id the tag carries")
    ap.add_argument("--version", help="the image's software version")
    ap.add_argument("--layer", action="append", default=[], metavar="FS=HEX",
                    help="a layer's fs-name and sha-256 (64 hex digits), in order")
    ap.add_argument("--out", help="the file to write")
    a = ap.parse_args(argv)
    if a.tag_id_for is not None:
        t = tag_id_for(a.tag_id_for)
        print(",".join(f"0x{b:02X}" for b in t) if a.c else t.hex())
        return 0
    if not (a.tag_name and a.version and a.out):
        print("ref_coswid: --tag-name, --version and --out are required", file=sys.stderr)
        return 2
    layers = []
    for spec in a.layer:
        fs_name, _, digest = spec.partition("=")
        if not re.fullmatch(r"[0-9a-fA-F]{64}", digest):
            print(f"ref_coswid: --layer {fs_name}: the digest must be 64 hex digits, not {digest!r}",
                  file=sys.stderr)
            return 2
        layers.append((fs_name, bytes.fromhex(digest)))
    try:
        tag = reference(tag_id_for(a.tag_name), a.version, layers)
    except ValueError as e:
        print(f"ref_coswid: {e}", file=sys.stderr)
        return 2
    with open(a.out, "wb") as f:
        f.write(tag)
    return 0


if __name__ == "__main__":
    sys.exit(main())
