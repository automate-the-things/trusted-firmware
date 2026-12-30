#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Check the DICE smoke's ATTEST frame on the host (row #608 slice 9a).

scripts/tfm-smoke-attest-check.py LOG HEADER

LOG is the smoke's UART log (scripts/tfm-qemu-run.sh, TFM_QEMU_LOG); its
"tfw-dice-smoke: ATTEST <hex>" line is the 164-byte frame. HEADER is the
header make tfm-image-expected generates for the signed smoke image; its
TFW_DICE_SMOKE_DEVICEID_PUB is the DeviceID key X||Y, its
TFW_DICE_SMOKE_ATTEST_HEAD the frame's expected head, whose last 32 bytes are
the image's hash. The image cannot hold that hash, so the comparison is made
here. The frame passes when its head is that head and its ECDSA P-256 signature
(r||s at offset 74) over SHA-256 of the bytes before the AlgID
(offset 73) verifies with that key (include/tfw/protocol.h's layout). Exits 0
on pass, 1 with the reason on stderr otherwise.
"""

import re
import sys

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import encode_dss_signature

FRAME_LEN = 164
OFF_FW_HASH = 33
HEAD_LEN = 65
OFF_ALG = 73
OFF_SIG = 74
SIG_LEN = 64
LINE = re.compile(r"tfw-dice-smoke: ATTEST ([0-9a-fA-F]+)\s*$", re.MULTILINE)


class CheckError(Exception):
    pass


def header_bytes(text, name):
    m = re.search(r"#define %s \{([^}]*)\}" % re.escape(name), text)
    if not m:
        raise CheckError(f"no {name} in the header")
    return bytes(int(v, 16) for v in m.group(1).split(","))


def frame_from_log(text):
    found = LINE.findall(text)
    if len(found) != 1:
        raise CheckError(f"{len(found)} ATTEST lines in the log, want 1")
    frame = bytes.fromhex(found[0]) if len(found[0]) % 2 == 0 else b""
    if len(frame) != FRAME_LEN:
        raise CheckError(f"the ATTEST frame is {len(found[0])} hex digits, want {2 * FRAME_LEN}")
    return frame


def check(log_text, header_text):
    pub = header_bytes(header_text, "TFW_DICE_SMOKE_DEVICEID_PUB")
    head = header_bytes(header_text, "TFW_DICE_SMOKE_ATTEST_HEAD")
    if len(pub) != 64:
        raise CheckError(f"TFW_DICE_SMOKE_DEVICEID_PUB is {len(pub)} bytes, want 64")
    if len(head) != HEAD_LEN:
        raise CheckError(f"TFW_DICE_SMOKE_ATTEST_HEAD is {len(head)} bytes, want {HEAD_LEN}")
    frame = frame_from_log(log_text)
    if frame[:OFF_FW_HASH] != head[:OFF_FW_HASH]:
        raise CheckError("the ATTEST frame's head is not the expected head")
    if frame[OFF_FW_HASH:HEAD_LEN] != head[OFF_FW_HASH:]:
        raise CheckError("the ATTEST frame's firmware hash is not the signed image's")
    key = ec.EllipticCurvePublicNumbers(
        int.from_bytes(pub[:32], "big"), int.from_bytes(pub[32:], "big"), ec.SECP256R1()
    ).public_key()
    sig = frame[OFF_SIG : OFF_SIG + SIG_LEN]
    der = encode_dss_signature(int.from_bytes(sig[:32], "big"), int.from_bytes(sig[32:], "big"))
    try:
        key.verify(der, frame[:OFF_ALG], ec.ECDSA(hashes.SHA256()))
    except InvalidSignature:
        raise CheckError("the ATTEST signature does not verify with the DeviceID key") from None


def main(argv):
    if len(argv) != 3:
        print("usage: tfm-smoke-attest-check.py LOG HEADER", file=sys.stderr)
        return 1
    try:
        with open(argv[1], encoding="utf-8", errors="replace") as f:
            log_text = f.read()
        with open(argv[2], encoding="utf-8") as f:
            header_text = f.read()
        check(log_text, header_text)
    except (OSError, ValueError, CheckError) as e:
        print(f"tfm-smoke-attest-check: {e}", file=sys.stderr)
        return 1
    print("tfm-smoke-attest-check: the ATTEST frame carries the signed image's hash, and its signature verifies with the DeviceID key")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
