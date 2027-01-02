/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE smoke's expected values (#608 slice 9a), produced on the host:
 * the development inputs are src/tz/tfm/dice_inputs_dev.c itself, compiled
 * with its PSA Crypto provider named to the software one
 * (-Dtfw_dice_crypto_psa=tfw_dice_crypto_soft, mk/host.mk), so every value
 * is what the partition derives from the same inputs and never a copied
 * constant. The firmware hash alone is not among them: the partition reads it
 * from BL2's boot record, and here it is the argument, the signed non-secure
 * image's hash as 64 hex digits (scripts/tfm-image-hash.py). A version 3 build
 * of this program (TFW_SMOKE_HASHES=2, mk/host.mk) needs the signed secure
 * image's as a second one, which the claims set carries as a layer of its own.
 * Prints a C header on stdout:
 *
 *   TFW_DICE_SMOKE_DEVICEID_PUB    the DeviceID public key X||Y
 *   TFW_DICE_SMOKE_CHALLENGE       the ATTEST challenge the smoke sends
 *   TFW_DICE_SMOKE_ATTEST_HEAD     the frame's first TFW_DICE_SMOKE_ATTEST_HEAD_LEN
 *                                  bytes for that challenge: version, the
 *                                  challenge, the UEID and the firmware hash
 *   TFW_DICE_SMOKE_ATTEST_ALG      the frame's AlgID byte
 *   TFW_DICE_SMOKE_CRI_DIGEST      the digest an ATTEST_CSR signature is over
 *
 * Without an argument (make tfm-smoke-expected, the header the smoke image is
 * built with, which cannot hold its own hash) the head ends before the
 * firmware hash and the CRI digest is left out. make tfm-image-expected gives
 * the whole header for one signed image.
 *
 * The boot count, uptime and signature vary or are checked by signature
 * (scripts/tfm-smoke-attest-check.py), so they are not here.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "tfw/protocol.h"
#include "../../../src/tz/dice_core.h"
#include "../../../src/tz/tfm/dice_boot_record.h"
#include "../../../src/tz/tfm/dice_partition.h"
#include "../../../src/caps/alias.h"
#include "../../../src/caps/csr.h"
#include "../../../src/third_party/micro-ecc/uECC.h"

/* include/tfw/protocol.h's frame: [Version:1][Nonce:16][DeviceID:16]
 * [FWHash:32] is the head, then [BootCount:4][UptimeMs:4][AlgID:1]. */
#define HEAD_LEN 65u
#define ALG_OFF  73u
/* attest.c's frame: the UEID and the firmware hash, as dice_core.c places them. */
#define UEID_OFF    17u
#define FW_HASH_OFF 33u

/* The firmware hash of the argument; zeros without one. */
static uint8_t s_fw_hash[TFW_DICE_BOOT_RECORD_VALUE_LEN];
/* The secure image's, of the second argument; zeros without one. */
static uint8_t s_s_hash[TFW_DICE_BOOT_RECORD_VALUE_LEN];

/* In TF-M, src/tz/tfm/dice_boot_record.c's. */
tfw_status_t tfw_dice_boot_record_hashes(tfw_dice_boot_record_t *out)
{
    memcpy(out->non_secure, s_fw_hash, sizeof out->non_secure);
    memcpy(out->secure, s_s_hash, sizeof out->secure);
    return TFW_OK;
}

/* 64 hex digits, and nothing else, into out. */
static int read_hash(const char *hex, uint8_t out[TFW_DICE_BOOT_RECORD_VALUE_LEN])
{
    static const char digits[] = "0123456789abcdef";

    if (strlen(hex) != 2u * TFW_DICE_BOOT_RECORD_VALUE_LEN) {
        return 0;
    }
    for (unsigned i = 0; i < TFW_DICE_BOOT_RECORD_VALUE_LEN; i++) {
        const char *hi = strchr(digits, hex[2u * i]);
        const char *lo = strchr(digits, hex[2u * i + 1u]);

        if (hi == NULL || lo == NULL) {
            return 0;
        }
        out[i] = (uint8_t)((hi - digits) << 4 | (lo - digits));
    }
    return 1;
}

static void bytes(const char *name, const uint8_t *b, unsigned n)
{
    printf("#define %s {", name);
    for (unsigned i = 0; i < n; i++) {
        printf("%s0x%02x", i ? ", " : " ", b[i]);
    }
    printf(" }\n");
}

/* The SHA-256 of the CertificationRequestInfo the partition signs for
 * b = 00 01 .. 1f, the b the wire suite pins its CSR digest over
 * (TFW_HW_CRI_DIGEST, sdk/go/cmd/tfwctl/e2e_peer_test.go). csr.c lays it out
 * from the alias key, the UEID and the firmware hash, the last two read here
 * from the frame the core signed. The version 3 claims also name the secure
 * image's hash and the hardware model, whose tier is the software one of
 * development inputs. The core's own ATTEST_CSR signature must verify over it under
 * the alias key, so a digest the core would not sign is never written. */
static int cri_digest(const uint8_t pub[64], const uint8_t frame[TFW_ATTEST_LEN],
                      uint8_t out[TFW_SHA256_LEN])
{
    uint8_t           b[TFW_ALIAS_NONCE_LEN];
    uint8_t           sig[TFW_DICE_SIG_LEN];
    uint8_t           hwmodel[TFW_ALIAS_HWMODEL_LEN];
    tfw_alias_parts_t p;

    for (unsigned i = 0; i < sizeof b; i++) {
        b[i] = (uint8_t)i;
    }
    tfw_alias_hwmodel(TFW_CRYPTO_SOFTWARE, hwmodel);
    p.nonce     = b;
    p.ueid      = &frame[UEID_OFF];
    p.fw_hash   = &frame[FW_HASH_OFF];
    p.layer_fw  = &frame[FW_HASH_OFF];
    p.layer_app = NULL;
    p.layer_s   = s_s_hash;
    p.hwmodel   = hwmodel;
    p.pubkey    = pub;
    p.sig       = NULL;
    p.tier      = TFW_CRYPTO_SOFTWARE;
    if (tfw_csr_cri_digest(&p, out) != TFW_OK || tfw_dice_core_csr(b, sig) != TFW_OK) {
        fprintf(stderr, "tfm-smoke-expected: no CertificationRequestInfo digest for the development inputs\n");
        return 1;
    }
    if (!uECC_verify(pub, out, TFW_SHA256_LEN, sig, uECC_secp256r1())) {
        fprintf(stderr, "tfm-smoke-expected: the core's ATTEST_CSR signature is not over the CertificationRequestInfo csr.c lays out\n");
        return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    uint8_t pub[64];
    uint8_t alias[64];
    uint8_t challenge[TFW_ATTEST_NONCE_LEN];
    uint8_t frame[TFW_ATTEST_LEN];
    uint8_t digest[TFW_SHA256_LEN];
    int     known    = argc >= 2;
    unsigned head_len = known ? HEAD_LEN : FW_HASH_OFF;

    if ((known && argc != 1 + TFW_SMOKE_HASHES) || (known && !read_hash(argv[1], s_fw_hash)) ||
        (argc == 3 && !read_hash(argv[2], s_s_hash))) {
        fprintf(stderr, "usage: tfm_smoke_expected [FIRMWARE_HASH%s], 64 lower-case hex digits each\n",
                TFW_SMOKE_HASHES == 2 ? " SECURE_HASH" : "");
        return 1;
    }
    for (unsigned i = 0; i < sizeof challenge; i++) {
        challenge[i] = (uint8_t)(0xa0u + i);
    }
    if (tfw_dice_partition_inputs() != TFW_OK || tfw_dice_core_deviceid_pub(pub) != TFW_OK ||
        tfw_dice_core_attest(challenge, 0u, 0u, frame) != TFW_OK) {
        fprintf(stderr, "tfm-smoke-expected: the DICE core refused the development inputs\n");
        tfw_dice_core_clear();
        return 1;
    }
    if (known && (tfw_dice_core_alias_pub(alias) != TFW_OK || cri_digest(alias, frame, digest) != 0)) {
        tfw_dice_core_clear();
        return 1;
    }
    printf("/* Generated by test/tfm/ns_dice_smoke/expected_key.c: do not edit. */\n");
    printf("#ifndef TFW_DICE_SMOKE_EXPECTED_H\n#define TFW_DICE_SMOKE_EXPECTED_H\n");
    bytes("TFW_DICE_SMOKE_DEVICEID_PUB", pub, sizeof pub);
    bytes("TFW_DICE_SMOKE_CHALLENGE", challenge, sizeof challenge);
    printf("#define TFW_DICE_SMOKE_ATTEST_HEAD_LEN %uu\n", head_len);
    bytes("TFW_DICE_SMOKE_ATTEST_HEAD", frame, head_len);
    printf("#define TFW_DICE_SMOKE_ATTEST_ALG 0x%02xu\n", frame[ALG_OFF]);
    if (known) {
        bytes("TFW_DICE_SMOKE_CRI_DIGEST", digest, sizeof digest);
    }
    printf("#endif\n");
    tfw_dice_core_clear();
    return 0;
}
