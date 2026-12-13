/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The soft root's ATTEST_CERT mint, stage by stage, for the cycle probe
 * test/integration/simavr/p256_stages_harness.c (#55 slice 3; make
 * p256-stages-run). Test-only: never linked into an image.
 *
 * src/caps/alias.c's mint() runs, on the soft row, tfw_crypto_pubkey,
 * tfw_alias_tbs_digest and tfw_crypto_sign. This program runs two mints, the
 * boot's first and a later one, through the production calls themselves:
 * src/crypto/soft/id_p256.c's tfw_soft_id_pubkey (whose first call derives the
 * public point, one P-256 multiplication, and keeps it; a later call copies the
 * kept point), src/caps/alias.c's tfw_alias_tbs_digest over the software
 * root's 416-byte TBSCertificate (the claims set encoded, the template streamed
 * into SHA-256), and the two halves of tfw_deviceid_p256_sign that
 * tfw_soft_id_sign runs (the scalar by compares and hashes, then RFC 6979 and
 * one multiplication). The micro-ecc objects and flags are the application's.
 * A stage number goes to GPIOR0 before each call; the harness stamps the cycle
 * counter on each write. The end marker is the result: 0xFF when every call
 * succeeded, 0xFE when one failed.
 */

#include <stdint.h>
#include <string.h>
#include "tfw/protocol.h"
#include "sha256.h"
#include "uECC.h"
#include "deviceid_p256.h"
#include "alias.h"
#include "alias_tmpl.h"
#include "handoff.h"
#include "id.h"

/* The production digest hashes the software root's TBS, the size the probe's
 * stage names report. */
_Static_assert(TFW_ALIAS_SOFT_TBS_LEN == 416u, "the software root's TBS changed size");

/* The stage markers, written to GPIOR0 at the data address mk/boot.mk passes
 * (TFW_BENCH_MARK_ADDR); 0xFF or 0xFE ends the run. */
#define BENCH_MARK (*(volatile uint8_t *)(TFW_BENCH_MARK_ADDR))
#define STAGE(n) (BENCH_MARK = (uint8_t)(n))

static const uint8_t seed[32] = {
    0x54, 0x46, 0x57, 0x2d, 0x70, 0x32, 0x35, 0x36,
    0x2d, 0x73, 0x74, 0x61, 0x67, 0x65, 0x73, 0x2d,
    0x70, 0x72, 0x6f, 0x62, 0x65, 0x2d, 0x73, 0x65,
    0x65, 0x64, 0x2d, 0x30, 0x30, 0x30, 0x30, 0x31,
};
static uint8_t nonce[TFW_ALIAS_NONCE_LEN];
static uint8_t ueid[TFW_ATTEST_ID_LEN];
static uint8_t fw_hash[TFW_SHA256_LEN];

/* tfw-boot's CDI handoff, which id_p256.c reads the seed from on every call. */
uint8_t tfw_boot_handoff_device_seed(uint8_t out[TFW_BOOT_SEED_LEN])
{
    memcpy(out, seed, TFW_BOOT_SEED_LEN);
    return 1u;
}

/* One mint: the stages first..first+3, the subject key left in pub. */
static uint8_t mint(uint8_t first, uint8_t pub[64], uint8_t digest[32], uint8_t sig[64])
{
    tfw_alias_parts_t p;
    uint8_t           d[32];
    uint8_t           s[32];
    uint8_t           ok = 1u;

    STAGE(first);       /* tfw_crypto_pubkey */
    ok &= (uint8_t)(tfw_soft_id_pubkey(pub) == TFW_OK);
    STAGE(first + 1u);  /* tfw_alias_tbs_digest */
    memset(&p, 0, sizeof p);
    p.nonce   = nonce;
    p.ueid    = ueid;
    p.fw_hash = fw_hash;
    p.pubkey  = pub;
    p.sig     = sig;
    p.tier    = TFW_CRYPTO_SOFTWARE;
    ok &= (uint8_t)(tfw_alias_tbs_digest(&p, digest) == TFW_OK);
    STAGE(first + 2u);  /* tfw_crypto_sign's scalar: compares and hashes */
    tfw_boot_handoff_device_seed(s);
    tfw_deviceid_p256_reduce(s, d);
    STAGE(first + 3u);  /* the RFC 6979 sign itself */
    ok &= (uint8_t)tfw_p256_sign_rfc6979(d, digest, sig);
    return ok;
}

int main(void)
{
    uint8_t first_pub[64], pub[64];
    uint8_t digest[32];
    uint8_t sig[64];
    uint8_t ok;

    memset(nonce, 0xA5, sizeof nonce);
    memset(ueid, 0x01, sizeof ueid);
    memset(fw_hash, 0x5A, sizeof fw_hash);
    ok = mint(1u, first_pub, digest, sig);
    ok &= mint(5u, pub, digest, sig);
    STAGE(9);   /* not timed: the later mint's key is the first's, and it verifies */
    ok &= (uint8_t)(memcmp(pub, first_pub, sizeof pub) == 0);
    ok &= (uint8_t)uECC_verify(pub, digest, sizeof digest, sig, uECC_secp256r1());
    STAGE(ok == 1u ? 0xFF : 0xFE);
    for (;;) {
    }
}
