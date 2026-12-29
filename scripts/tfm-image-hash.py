#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Print the hash MCUboot verifies a signed image by, as hex.

scripts/tfm-image-hash.py IMAGE

It is the SHA-256 over the image's header, its body and its protected TLVs,
the value BL2 records for a running image (docs/manifest-device-layers/
engineering.md, "MCUboot's measurements under TF-M"). It is computed here from
the file and must be the one the file carries in IMAGE_TLV_SHA256. The layout
is MCUboot's, as src/tz/mcuboot_image.h names it. Exits 1 with the reason on
stderr for a file that is not such an image, or carries another hash.
"""

import hashlib
import struct
import sys

IMAGE_MAGIC = 0x96F3B83D
TLV_MAGIC = 0x6907
TLV_PROTECTED_MAGIC = 0x6908
TLV_SHA256 = 0x10
HEADER_LEN = 32
INFO_LEN = 4  # a TLV area's magic and length, and a TLV's type and length


class ImageError(Exception):
    pass


def tlvs(area):
    """The (type, value) pairs of a TLV area, its info left out."""
    at = INFO_LEN
    while at < len(area):
        if at + INFO_LEN > len(area):
            raise ImageError("a TLV runs past its area")
        kind, size = struct.unpack_from("<HH", area, at)
        at += INFO_LEN
        if at + size > len(area):
            raise ImageError("a TLV runs past its area")
        yield kind, area[at : at + size]
        at += size


def tlv_area(data, at, magic):
    if at + INFO_LEN > len(data):
        raise ImageError("the image ends before its TLVs")
    found, size = struct.unpack_from("<HH", data, at)
    if found != magic:
        raise ImageError("no TLV area 0x%04x at offset 0x%x" % (magic, at))
    if size < INFO_LEN or at + size > len(data):
        raise ImageError("a TLV area runs past the image")
    return data[at : at + size]


def image_hash(data):
    if len(data) < HEADER_LEN or struct.unpack_from("<I", data)[0] != IMAGE_MAGIC:
        raise ImageError("no MCUboot header")
    header, protected, body = struct.unpack_from("<HHI", data, 8)
    if header < HEADER_LEN:
        raise ImageError("the header is %d bytes long" % header)
    end = header + body
    if protected:
        if len(tlv_area(data, end, TLV_PROTECTED_MAGIC)) != protected:
            raise ImageError("the protected TLVs are not as long as the header says")
        end += protected
    carried = [v for kind, v in tlvs(tlv_area(data, end, TLV_MAGIC)) if kind == TLV_SHA256]
    if len(carried) != 1:
        raise ImageError("%d IMAGE_TLV_SHA256, want 1" % len(carried))
    computed = hashlib.sha256(data[:end]).digest()
    if carried[0] != computed:
        raise ImageError("IMAGE_TLV_SHA256 is not the image's SHA-256")
    return computed


def main(argv):
    if len(argv) != 2:
        print("usage: tfm-image-hash.py IMAGE", file=sys.stderr)
        return 1
    try:
        with open(argv[1], "rb") as f:
            print(image_hash(f.read()).hex())
    except (OSError, ImageError) as e:
        print("tfm-image-hash: %s: %s" % (argv[1], e), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
