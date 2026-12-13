/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The soft root's ATTEST_CERT mint, stage by stage, for the cycle probe
 * test/integration/simavr/p256_stages_harness.c (#55 slice 3; make
 * p256-stages-run). Test-only: never linked into an image.
 *
 * src/caps/alias.c's mint() runs, on the soft row, tfw_crypto_pubkey, a
 * SHA-256 over the TBS, and tfw_crypto_sign. The first PUBKEY of a boot
 * derives the public point (one P-256 multiplication) and
 * src/crypto/soft/id_p256.c keeps it; every sign derives the scalar by
 * compares and hashes alone and runs one multiplication, its own (#55). This
 * program runs two mints, the boot's first and a later one, with the same
 * calls from src/crypto/deviceid_p256.c, with the same micro-ecc
 * objects and flags as the application, and writes a stage number to GPIOR0
 * before each; the harness stamps the cycle counter on each write. The end
 * marker is the result: 0xFF when every call succeeded, 0xFE when one failed.
 */

#include <stdint.h>
#include <string.h>
#include "sha256.h"
#include "uECC.h"
#include "deviceid_p256.h"

/* The stage markers, written to GPIOR0 at the data address mk/boot.mk passes
 * (TFW_BENCH_MARK_ADDR); 0xFF or 0xFE ends the run. */
#define BENCH_MARK (*(volatile uint8_t *)(TFW_BENCH_MARK_ADDR))
#define STAGE(n) (BENCH_MARK = (uint8_t)(n))

static uint8_t seed[32] = {
    0x54, 0x46, 0x57, 0x2d, 0x70, 0x32, 0x35, 0x36,
    0x2d, 0x73, 0x74, 0x61, 0x67, 0x65, 0x73, 0x2d,
    0x70, 0x72, 0x6f, 0x62, 0x65, 0x2d, 0x73, 0x65,
    0x65, 0x64, 0x2d, 0x30, 0x30, 0x30, 0x30, 0x31,
};
static uint8_t tbs[505];

int main(void)
{
    uint8_t pub[64];
    uint8_t d[32];
    uint8_t digest[32];
    uint8_t sig[64];
    uint8_t ok = 1u;

    uint8_t kept[64];

    STAGE(1);   /* the first tfw_crypto_pubkey: derive, one multiplication */
    ok &= (uint8_t)tfw_deviceid_p256_public(seed, pub);
    memcpy(kept, pub, sizeof kept);
    STAGE(2);   /* the TBS digest */
    tfw_sha256(tbs, sizeof tbs, digest);
    STAGE(3);   /* tfw_crypto_sign's scalar: compares and hashes */
    tfw_deviceid_p256_reduce(seed, d);
    STAGE(4);   /* the RFC 6979 sign itself */
    ok &= (uint8_t)tfw_p256_sign_rfc6979(d, digest, sig);
    STAGE(5);   /* a later mint's tfw_crypto_pubkey: the kept point */
    memcpy(pub, kept, sizeof pub);
    STAGE(6);
    tfw_sha256(tbs, sizeof tbs, digest);
    STAGE(7);
    tfw_deviceid_p256_reduce(seed, d);
    STAGE(8);
    ok &= (uint8_t)tfw_p256_sign_rfc6979(d, digest, sig);
    STAGE(9);   /* not timed: the signature verifies under the kept point */
    ok &= (uint8_t)uECC_verify(kept, digest, sizeof digest, sig, uECC_secp256r1());
    STAGE(ok == 1u ? 0xFF : 0xFE);
    for (;;) {
    }
}
