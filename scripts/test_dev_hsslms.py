"""Tests for scripts/dev_hsslms.py, the development HSS/LMS signer.

The checker is the device's own: src/crypto/hsslms.c and src/crypto/sha256.c,
built with the host compiler in a temporary directory. The key derivation is
held to RFC 8554's test case, read from the copy in docs/reference/.
"""

import os
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

import dev_hsslms

ROOT = pathlib.Path(__file__).resolve().parent.parent
SCRIPT = ROOT / "scripts" / "dev_hsslms.py"

# The development key's public half. No production image may trust it.
PUBLIC_KEY = ("000000010000000500000004646576656c6f706d656e74206f6e6c79"
              "e0ffa4bd36e758468d6bba1d6d900b78051b8b386cea121085382da1590d8eda")

# Prints the status tfw_hsslms_verify returns for three files: key, message, signature.
DRIVER = """
#include <stdio.h>
#include "hsslms.h"
#include "sha256.h"
#include "tfw/crypto.h"

tfw_status_t tfw_crypto_sha256(const uint8_t *data, uint16_t len, uint8_t out[TFW_SHA256_LEN])
{
    tfw_sha256(data, len, out);
    return TFW_OK;
}

static uint16_t load(const char *path, uint8_t *to, size_t max)
{
    FILE  *f = fopen(path, "rb");
    size_t n = f != NULL ? fread(to, 1, max, f) : 0u;

    if (f != NULL) {
        fclose(f);
    }
    return (uint16_t)n;
}

int main(int argc, char **argv)
{
    static uint8_t pub[128], msg[2048], sig[4096];
    uint16_t       pub_len, msg_len, sig_len;

    if (argc != 4) {
        return 2;
    }
    pub_len = load(argv[1], pub, sizeof pub);
    msg_len = load(argv[2], msg, sizeof msg);
    sig_len = load(argv[3], sig, sizeof sig);
    printf("%s\\n", tfw_hsslms_verify(pub, pub_len, msg, msg_len, sig, sig_len) == TFW_OK
                        ? "verifies" : "refused");
    return 0;
}
"""


def run(*args, env=None):
    return subprocess.run([sys.executable, "-B", str(SCRIPT), *map(str, args)],
                          env=env, capture_output=True, text=True)


def device_message():
    """The bytes a hybrid board hands to its second check."""
    text = (ROOT / "testdata" / "suit_hybrid_vectors.h").read_text()
    body = re.search(r"SUIT_HYBRID_TBS_PQ\[56\] = \{(.*?)\}", text, re.S).group(1)
    return bytes(int(b, 16) for b in re.findall(r"0x([0-9a-f]{2})", body))


class DevHssLms(unittest.TestCase):

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="tfw-dev-hsslms-")
        self.addCleanup(tmp.cleanup)
        self.dir = pathlib.Path(tmp.name)
        self.msg = self.dir / "image.suit-tbs-pq"
        self.msg.write_bytes(device_message())
        self.sig = self.dir / "image.suit-sig-pq"

    def test_the_public_key_is_the_published_one(self):
        r = run("public-key")
        self.assertEqual((r.returncode, r.stdout), (0, PUBLIC_KEY + "\n"), r.stderr)
        out = self.dir / "pub"
        self.assertEqual(run("public-key", out).returncode, 0)
        self.assertEqual(out.read_bytes().hex(), PUBLIC_KEY)

    def test_the_private_elements_are_derived_as_the_rfc_does(self):
        # Test Case 2's second level is a tree of this set, and the RFC prints its seed.
        text = (ROOT / "docs" / "reference" / "rfc8554.txt").read_text()
        seed = re.search(r"Second level LMS tree\n +SEED +(\w+)\n +(\w+)\n +I +(\w+)\n", text)
        root = re.search(rf" I +{seed[3]}\n +K +(\w+)\n +(\w+)\n", text)
        with mock.patch.multiple(dev_hsslms, DEVELOPMENT_ONLY_SEED=bytes.fromhex(seed[1] + seed[2]),
                                 DEVELOPMENT_ONLY_ID=bytes.fromhex(seed[3])):
            self.assertEqual(dev_hsslms.public_key()[-32:].hex(), root[1] + root[2])

    def test_a_signature_verifies_with_the_devices_code(self):
        driver = self.dir / "driver.c"
        driver.write_text(DRIVER)
        binary = self.dir / "driver"
        built = subprocess.run(
            [os.environ.get("CC", "cc"), "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
             f"-I{ROOT / 'include'}", f"-I{ROOT / 'src' / 'crypto'}", "-o", str(binary),
             str(driver), str(ROOT / "src" / "crypto" / "hsslms.c"),
             str(ROOT / "src" / "crypto" / "sha256.c")], capture_output=True, text=True)
        self.assertEqual(built.returncode, 0, built.stderr)
        pub = self.dir / "pub"
        pub.write_bytes(bytes.fromhex(PUBLIC_KEY))

        def verdict():
            return subprocess.run([str(binary), str(pub), str(self.msg), str(self.sig)],
                                  check=True, capture_output=True, text=True).stdout.strip()

        leaves = set()
        genuine = self.msg.read_bytes()
        for last in range(4):
            message = genuine[:-1] + bytes([last])
            self.msg.write_bytes(message)
            r = run("sign", self.msg, self.sig)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(verdict(), "verifies")
            leaves.add(self.sig.read_bytes()[4:8])
            self.msg.write_bytes(bytes([message[0] ^ 1]) + message[1:])
            self.assertEqual(verdict(), "refused")
        self.assertGreater(len(leaves), 1, "the leaf does not follow the message")

    def test_the_script_says_development_only(self):
        head = " ".join(" ".join(SCRIPT.read_text().splitlines()[:12]).split())
        for said in ("DEVELOPMENT ONLY", "seed is public", "Leaves repeat",
                     "under a secret seed would break the key"):
            self.assertIn(said, head)
        self.assertIn("DEVELOPMENT ONLY", run("--help").stdout)

    def test_it_takes_no_key_file(self):
        key = self.dir / "key"
        key.write_bytes(bytes(32))
        for extra in (["--key", key], ["--seed", key], [key]):
            with self.subTest(extra=extra):
                r = run("sign", self.msg, self.sig, *extra)
                self.assertEqual(r.returncode, 2, r.stdout)
                self.assertIn("unrecognized arguments", r.stderr)
                self.assertFalse(self.sig.exists())
        named = {name: str(key) for name in ("KEY", "SEED", "BENCH_KEY", "DEVELOPMENT_ONLY_SEED")}
        self.assertEqual(run("public-key", env={**os.environ, **named}).stdout, PUBLIC_KEY + "\n")

    def test_an_error_names_the_file_and_leaves_no_output(self):
        absent = self.dir / "absent"
        r = run("sign", absent, self.sig)
        self.assertEqual(r.returncode, 1)
        self.assertIn(str(absent), r.stderr)
        self.assertNotIn("Traceback", r.stderr)
        # A directory in the output's place: the bytes are written, and cannot take its name.
        self.sig.mkdir()
        r = run("sign", self.msg, self.sig)
        self.assertEqual(r.returncode, 1)
        self.assertIn(str(self.sig), r.stderr)
        self.assertNotIn("Traceback", r.stderr)
        self.assertEqual(sorted(self.dir.iterdir()), [self.sig, self.msg])

    def test_a_file_beside_the_output_is_left_as_it_was(self):
        other = self.dir / f"{self.sig.name}.new"
        other.write_bytes(b"not this run's")
        r = run("sign", self.msg, self.sig)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(self.sig.read_bytes(), dev_hsslms.sign(self.msg.read_bytes()))
        self.assertEqual(other.read_bytes(), b"not this run's")
        self.assertEqual(sorted(self.dir.iterdir()), sorted([self.msg, self.sig, other]))

    def test_two_writers_of_one_output_do_not_share_a_file(self):
        # The second writer runs whole while the first is about to take the name.
        replace, staged = os.replace, []

        def second_writer_first(new, path):
            staged.append(pathlib.Path(new))
            if len(staged) == 1:
                dev_hsslms.write_whole(path, b"second")
                self.assertEqual(staged[0].read_bytes(), b"first")
            replace(new, path)

        with mock.patch.object(os, "replace", second_writer_first):
            dev_hsslms.write_whole(self.sig, b"first")
        self.assertEqual(self.sig.read_bytes(), b"first")
        self.assertEqual(sorted(self.dir.iterdir()), sorted([self.msg, self.sig]))


if __name__ == "__main__":
    unittest.main()
