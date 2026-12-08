/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE core's soft provider (#608 slice 1): today's behaviour, behind the
 * provider seam. A key is src/crypto/deviceid_p256.c over its seed,
 * HMAC-SHA256(secret, label), the derivation tfw-boot uses for the DeviceID
 * seed; the seeds stay in this file's static state.
 */
#include <string.h>
#include "dice_crypto.h"
#include "../crypto/sha256.h"
#include "../crypto/deviceid_p256.h"
#include "../core/secure_zero.h"

static uint8_t s_seed[TFW_DICE_KEY_COUNT][32];
static uint8_t s_have[TFW_DICE_KEY_COUNT];

static const uint8_t *seed_of(tfw_dice_key_t key)
{
    if ((unsigned)key >= (unsigned)TFW_DICE_KEY_COUNT || !s_have[key]) {
        return NULL;
    }
    return s_seed[key];
}

static void forget(tfw_dice_key_t key)
{
    s_have[key] = 0u;
    tfw_secure_zero(s_seed[key], sizeof s_seed[key]);
}

static tfw_status_t soft_sha256(const uint8_t *data, uint16_t len, uint8_t out[32])
{
    tfw_sha256(data, len, out);
    return TFW_OK;
}

static tfw_status_t soft_derive(tfw_dice_key_t key, const uint8_t secret[32],
                                const uint8_t *label, uint8_t label_len)
{
    uint8_t pub[64];

    if ((unsigned)key >= (unsigned)TFW_DICE_KEY_COUNT || secret == NULL ||
        label == NULL) {
        return TFW_ERR_RANGE;
    }
    forget(key);
    tfw_hmac_sha256(secret, 32u, label, label_len, s_seed[key]);
    /* A seed that maps to no valid scalar has no key to hold. */
    if (!tfw_deviceid_p256_public(s_seed[key], pub)) {
        forget(key);
        return TFW_ERR_CRYPTO;
    }
    s_have[key] = 1u;
    return TFW_OK;
}

static tfw_status_t soft_public(tfw_dice_key_t key, uint8_t pub[64])
{
    const uint8_t *seed = seed_of(key);

    if (seed == NULL || !tfw_deviceid_p256_public(seed, pub)) {
        return TFW_ERR_CRYPTO;
    }
    return TFW_OK;
}

static tfw_status_t soft_sign(tfw_dice_key_t key, const uint8_t digest[32],
                              uint8_t sig[64])
{
    const uint8_t *seed = seed_of(key);

    if (seed == NULL || !tfw_deviceid_p256_sign(seed, digest, sig)) {
        return TFW_ERR_CRYPTO;
    }
    return TFW_OK;
}

static void soft_clear(void)
{
    forget(TFW_DICE_KEY_DEVICEID);
    forget(TFW_DICE_KEY_ALIAS);
}

const tfw_dice_crypto_t tfw_dice_crypto_soft = {
    soft_sha256, soft_derive, soft_public, soft_sign, soft_clear
};
