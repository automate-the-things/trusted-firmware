/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * test_dice_core_els (row #426 slice 4): test/unit/test_dice_core.c,
 * unchanged, over the EdgeLock provider (src/crypto/mcxn94x/dice_crypto_els.c)
 * on the ELS driver and the ELS register model, the way test_dice_core_psa
 * runs it over the PSA provider: mk/host.mk builds it with
 * -Dtfw_dice_crypto_soft=tfw_dice_crypto_els_core, and this file defines
 * that provider as tfw_dice_crypto_els with the model brought up around
 * each call.
 *
 * The core's vectors pin the soft tier's keys: HMAC-SHA256(secret, label) as
 * the P-256 seed. On ELS the key comes from the device key instead, which a
 * host model is free to define; here the model's HKDF checks that the
 * derivation data is SHA-256(secret || label) of the derive in flight (the
 * provider's encoding) and gives the slot the soft tier's seed for it. So
 * every key, the alias TBSCertificate, the ATTEST frame and the CSR are the
 * soft tier's for the same public key, and every signature is made by the
 * model's ECSIGN in the slot and verifies under the DeviceID public key.
 * test_dice_crypto_els tests the device-key derivation itself.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "els_model_p256.h"
#include "../../src/crypto/mcxn94x/dice_crypto_els.h"

extern const tfw_dice_crypto_t tfw_dice_crypto_els_core;

static uint8_t s_want_data[32], s_want_seed[32];
static int s_armed, s_up;

static int core_kdf(uint32_t src, uint32_t dst, int hkdf, const uint8_t *data)
{
    (void)src;
    if (!s_armed || !hkdf || memcmp(data, s_want_data, 32u) != 0) {
        return 1;
    }
    memcpy(slot_seed[dst], s_want_seed, 32u);
    return 0;
}

static const els_hooks_t CORE_HOOKS = { core_kdf, p256_keygen, p256_sign, p256_kdelete };

/* The model comes up with the first call; each call starts a fresh log. */
static void model_up(void)
{
    if (!s_up) {
        els_model_p256_reset(&CORE_HOOKS);
        s_up = 1;
    }
    ncmd = nlog = 0;
}

static tfw_status_t core_sha256(const uint8_t *data, uint16_t len, uint8_t out[32])
{
    return tfw_dice_crypto_els.sha256(data, len, out);
}

static tfw_status_t core_derive(tfw_dice_key_t key, const uint8_t secret[32],
                                const uint8_t *label, uint8_t label_len)
{
    tfw_sha256_t h;
    tfw_status_t rc;

    model_up();
    if (secret != NULL && label != NULL) {
        tfw_sha256_init(&h);
        tfw_sha256_update(&h, secret, 32u);
        tfw_sha256_update(&h, label, label_len);
        tfw_sha256_final(&h, s_want_data);
        tfw_hmac_sha256(secret, 32u, label, label_len, s_want_seed);
        s_armed = 1;
    }
    rc = tfw_dice_crypto_els.derive(key, secret, label, label_len);
    s_armed = 0;
    memset(s_want_data, 0, sizeof s_want_data);
    memset(s_want_seed, 0, sizeof s_want_seed);
    return rc;
}

static tfw_status_t core_public(tfw_dice_key_t key, uint8_t pub[64])
{
    model_up();
    return tfw_dice_crypto_els.p256_public(key, pub);
}

static tfw_status_t core_sign(tfw_dice_key_t key, const uint8_t digest[32], uint8_t sig[64])
{
    model_up();
    return tfw_dice_crypto_els.p256_sign(key, digest, sig);
}

static void core_clear(void)
{
    model_up();
    tfw_dice_crypto_els.clear();
}

const tfw_dice_crypto_t tfw_dice_crypto_els_core = {
    core_sha256, core_derive, core_public, core_sign, core_clear
};
