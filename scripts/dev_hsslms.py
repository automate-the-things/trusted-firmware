#!/usr/bin/env python3
"""DEVELOPMENT ONLY: an HSS/LMS signer whose seed is public.

The seed is public: it is a literal below, so anyone can sign as this key, and
no production image may trust its public half. Leaves repeat: the leaf is taken
from the message's hash, and nothing records which were used. That is harmless
only because there is no secret to lose: repeating a leaf under a secret seed
would break the key. Never give this script, or its method, a release key.

  dev_hsslms.py sign MESSAGE SIGNATURE  the raw HSS signature of the file
                                        MESSAGE, written to SIGNATURE
  dev_hsslms.py public-key [OUT]        the 60-byte public key: in hex on
                                        stdout, or raw in the file OUT

One HSS level, LMS_SHA256_M32_H5 with LMOTS_SHA256_N32_W8 (RFC 8554). The
private elements are derived from the seed as RFC 8554 Appendix A does. The
randomizer C, which the RFC draws at random, is a hash of the seed and the
message: the same message always has the same signature. Exit 1 on a file that
cannot be read or written; no partial output is left.
"""

import argparse
import hashlib
import os
import pathlib
import secrets
import struct
import sys

DEVELOPMENT_ONLY_SEED = b"DEVELOPMENT ONLY: published seed"
DEVELOPMENT_ONLY_ID = b"development only"  # I, the key pair's identifier

LMS_SHA256_M32_H5 = 5
LMOTS_SHA256_N32_W8 = 4
HEIGHT = 5
LEAVES = 1 << HEIGHT
CHAINS = 34  # p: a chain per byte of the digest and of its checksum
CHAIN_END = 255

D_PBLC, D_MESG, D_LEAF, D_INTR = 0x8080, 0x8181, 0x8282, 0x8383


def hash_of(number, domain, *parts):
    """H(I || u32str(number) || u16str(domain) || parts), section 7.1."""
    return hashlib.sha256(DEVELOPMENT_ONLY_ID + struct.pack(">IH", number, domain)
                          + b"".join(parts)).digest()


def chain(q, i, steps):
    """Chain i of leaf q after `steps` steps from its private element, Appendix A's x_q[i]."""
    value = hash_of(q, i, b"\xff", DEVELOPMENT_ONLY_SEED)
    for j in range(steps):
        value = hash_of(q, i, bytes([j]), value)
    return value


def tree():
    """Every node by its number, the root at 1 (section 5.3)."""
    nodes = [b""] * (2 * LEAVES)
    for q in range(LEAVES):
        ots_key = hash_of(q, D_PBLC, *(chain(q, i, CHAIN_END) for i in range(CHAINS)))
        nodes[LEAVES + q] = hash_of(LEAVES + q, D_LEAF, ots_key)
    for r in range(LEAVES - 1, 0, -1):
        nodes[r] = hash_of(r, D_INTR, nodes[2 * r], nodes[2 * r + 1])
    return nodes


def public_key():
    """The HSS public key: one level, then the tree's LMS public key."""
    return (struct.pack(">III", 1, LMS_SHA256_M32_H5, LMOTS_SHA256_N32_W8)
            + DEVELOPMENT_ONLY_ID + tree()[1])


def sign(message):
    """The HSS signature: no signed public key, then the tree's LMS signature."""
    q = hashlib.sha256(message).digest()[0] % LEAVES
    randomizer = hashlib.sha256(DEVELOPMENT_ONLY_SEED + message).digest()
    digest = hash_of(q, D_MESG, randomizer, message)
    digits = digest + struct.pack(">H", sum(CHAIN_END - d for d in digest))
    chains = (chain(q, i, d) for i, d in enumerate(digits))
    nodes = tree()
    path = (nodes[((LEAVES + q) >> level) ^ 1] for level in range(HEIGHT))
    return b"".join([struct.pack(">III", 0, q, LMOTS_SHA256_N32_W8), randomizer, *chains,
                     struct.pack(">I", LMS_SHA256_M32_H5), *path])


def write_whole(path, data):
    """`data` in the file `path`, or an error and nothing written."""
    new = pathlib.Path(f"{path}.{secrets.token_hex(8)}")
    # Opened only if no such file is there, so what is removed below is this run's own.
    with open(new, "xb") as out:
        try:
            out.write(data)
            out.close()
            os.replace(new, path)
        except BaseException:
            new.unlink(missing_ok=True)
            raise


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    signer = commands.add_parser("sign", help="sign a file, development only")
    signer.add_argument("message")
    signer.add_argument("signature")
    publisher = commands.add_parser("public-key", help="print or write the public key")
    publisher.add_argument("out", nargs="?")
    args = parser.parse_args()
    try:
        if args.command == "sign":
            write_whole(args.signature, sign(pathlib.Path(args.message).read_bytes()))
        elif args.out is None:
            print(public_key().hex())
        else:
            write_whole(args.out, public_key())
    except OSError as err:
        print(f"dev_hsslms.py: {err}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
