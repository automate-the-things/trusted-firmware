#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""The reference CoSWID of one firmware layer (#1555, the claims-layout ADR
decision 2): what the build shipped, for a Verifier to set against what the
device observed.

The device's version-3 claims set carries an evidence CoSWID (RFC 9393) whose
evidence (3) item lists one file-entry per layer, {hash (7): [1, sha-256],
fs-name (24): name}. This writes the matching reference tag for one layer:
the same tag-id, software-name, entity and tag-version, and a payload (6)
item with that layer's file-entry under the same fs-name. The Verifier finds
the reference by tag-id and matches the file-entries by fs-name.

The bytes are deterministic CBOR (RFC 8949 section 4.2.1): the items in key
order, every head in its shortest form. src/caps/uccs_v3.c encodes the
device's half; the tag-id below is its TAG_ID.
"""
import argparse
import re
import sys

TAG_ID = bytes.fromhex("bcc710071a6653c1967ef0d3d5ede421")
SOFTWARE_NAME = "tfw"

# CoSWID map keys, RFC 9393 section 2.3.
CO_TAG_ID, CO_SOFTWARE_NAME, CO_ENTITY = 0, 1, 2
CO_PAYLOAD, CO_HASH, CO_TAG_VERSION = 6, 7, 12
CO_FILE, CO_FS_NAME, CO_ENTITY_NAME, CO_ROLE = 17, 24, 31, 33
ROLE_TAG_CREATOR = 1
NI_SHA256 = 1  # IANA Named Information Hash Algorithm registry

# The ADR's layer fs-names, fixed in the go-xkms profile.
LAYERS = ("boot", "fw", "app", "s", "m7", "ta")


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


def reference(fs_name, digest):
    """The reference CoSWID for one layer, as deterministic CBOR."""
    if fs_name not in LAYERS:
        raise ValueError(f"fs-name {fs_name!r} is not one of the ADR's layers {LAYERS}")
    if len(digest) != 32:
        raise ValueError(f"a sha-256 digest is 32 bytes, not {len(digest)}")
    entry = (head(5, 2)
             + uint(CO_HASH) + head(4, 2) + uint(NI_SHA256) + bstr(digest)
             + uint(CO_FS_NAME) + tstr(fs_name))
    entity = (head(5, 2)
              + uint(CO_ENTITY_NAME) + tstr(SOFTWARE_NAME)
              + uint(CO_ROLE) + uint(ROLE_TAG_CREATOR))
    return (head(5, 5)
            + uint(CO_TAG_ID) + bstr(TAG_ID)
            + uint(CO_SOFTWARE_NAME) + tstr(SOFTWARE_NAME)
            + uint(CO_ENTITY) + entity
            + uint(CO_PAYLOAD) + head(5, 1) + uint(CO_FILE) + head(4, 1) + entry
            + uint(CO_TAG_VERSION) + uint(0))


def main(argv=None):
    ap = argparse.ArgumentParser(description="Write one layer's reference CoSWID.")
    ap.add_argument("--fs-name", required=True, help="the layer: " + ", ".join(LAYERS))
    ap.add_argument("--digest", required=True, help="the layer's sha-256, 64 hex digits")
    ap.add_argument("--out", required=True, help="the file to write")
    a = ap.parse_args(argv)
    if not re.fullmatch(r"[0-9a-fA-F]{64}", a.digest):
        print(f"ref_coswid: --digest must be 64 hex digits, not {a.digest!r}", file=sys.stderr)
        return 2
    try:
        tag = reference(a.fs_name, bytes.fromhex(a.digest))
    except ValueError as e:
        print(f"ref_coswid: {e}", file=sys.stderr)
        return 2
    with open(a.out, "wb") as f:
        f.write(tag)
    return 0


if __name__ == "__main__":
    sys.exit(main())
