#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Change one byte of a development secure image, for the wire suite's round of
version 3's claims set (scripts/tfm-wire-layers.sh).

test/tfm/change_secure_byte.py IMAGE
    flips one bit of the last character of the marker text in IMAGE, TF-M's
    tfm_s.bin before it is signed. The text is src/tz/tfm/dice_inputs_dev.c's
    tfw_dice_dev_inputs_marker, which nothing interprets: the changed image
    runs as the built one does. IMAGE must hold the text once.

test/tfm/change_secure_byte.py --signed BEFORE AFTER
    takes the two signed images and passes when their header and body differ in
    that one byte alone. The signature and the other TLVs are not compared.

Exits 1 with the reason on stderr otherwise.
"""

import os
import struct
import sys

MARKER = b"tfw-dice-dev-inputs\0"
BYTE = len(MARKER) - 2  # its last character
FLIP = 0x20
CHANGED = MARKER[:BYTE] + bytes([MARKER[BYTE] ^ FLIP]) + MARKER[BYTE + 1 :]
IMAGE_MAGIC = 0x96F3B83D  # MCUboot's, as src/tz/mcuboot_image.h names it


class ImageError(Exception):
    pass


def marker_at(data, text):
    """The offset of text in data, which must hold it once."""
    if data.count(text) != 1:
        raise ImageError("holds %r %d times, want once" % (text, data.count(text)))
    return data.index(text)


def change(data):
    at = marker_at(data, MARKER) + BYTE
    return data[:at] + CHANGED[BYTE : BYTE + 1] + data[at + 1 :]


def covered(data):
    """The header and the body of a signed image."""
    if len(data) < 32 or struct.unpack_from("<I", data)[0] != IMAGE_MAGIC:
        raise ImageError("has no MCUboot header")
    header, _, body = struct.unpack_from("<HHI", data, 8)
    if header + body > len(data):
        raise ImageError("ends before its body does")
    return data[: header + body]


def compare(before, after):
    """Refuse a pair that differs in anything but the changed byte."""
    want = change(covered(before))
    if covered(after) != want:
        raise ImageError("is not the first image with the marker's one byte changed")


def read(path):
    with open(path, "rb") as f:
        return f.read()


def main(argv):
    name = argv[-1]
    try:
        if len(argv) == 4 and argv[1] == "--signed":
            compare(read(argv[2]), read(argv[3]))
        elif len(argv) == 2:
            data = change(read(name))
            with open(name, "r+b") as f:
                f.write(data)
        else:
            print("usage: change_secure_byte.py IMAGE | --signed BEFORE AFTER", file=sys.stderr)
            return 1
    except (OSError, ImageError) as e:
        print("change_secure_byte: %s: %s" % (os.path.basename(name), e), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
