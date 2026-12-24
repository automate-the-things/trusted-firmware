/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The MCXN947 EdgeLock DICE provider (row #426 slice 4): see
 * dice_crypto_els.h for the derivation and its data encoding.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "dice_crypto_els.h"
#include "els.h"
#include "../sha256.h"
#include "../../core/secure_zero.h"

/* The ELS slot holding the device-unique, PUF-backed key. NOT CONFIRMED:
 * no pinned SDK file names the slot the ROM loads it into (plan Q1, board
 * page "EdgeLock"); the reference manual settles it before the board run
 * (slice 9). */
#define DICE_ELS_DUK_SLOT   0u

/* One slot pair per DICE key. A 256-bit key takes two consecutive 128-bit
 * slots (KSIZE, board page "Key slots and properties"); which pairs are free
 * after reset is not confirmed. The core never sees these numbers. */
static const uint32_t s_slot[TFW_DICE_KEY_COUNT] = { 2u, 4u };

/* The key-generation source HKDF writes, and the signing key KEYGEN makes of
 * it (Types.h key properties, els.h). */
#define DICE_ELS_KP_KGSRC (TFW_ELS_KP_SIZE_256 | TFW_ELS_KP_ACTIVE | TFW_ELS_KP_UKGSRC)
#define DICE_ELS_KP_SIGN  (TFW_ELS_KP_SIZE_256 | TFW_ELS_KP_ACTIVE | TFW_ELS_KP_UECSG)

/* ELS reads and writes these by DMA: the provider's own RAM, never the
 * caller's, so a failed command can only ever zero what the provider owns. */
static struct {
    uint8_t data[TFW_ELS_HKDF_DATA_LEN];
    uint8_t digest[TFW_ELS_DIGEST_LEN];
    uint8_t sig[TFW_ELS_P256_SIG_LEN];
    uint8_t pub[TFW_DICE_KEY_COUNT][TFW_ELS_P256_PUB_LEN];
} s_dma;
static uint8_t s_have[TFW_DICE_KEY_COUNT];

static int valid(tfw_dice_key_t key)
{
    return (unsigned)key < (unsigned)TFW_DICE_KEY_COUNT;
}

static void forget(tfw_dice_key_t key)
{
    s_have[key] = 0u;
    (void)tfw_els_delete(s_slot[key]);
    tfw_secure_zero(s_dma.pub[key], sizeof s_dma.pub[key]);
}

static void els_clear(void)
{
    forget(TFW_DICE_KEY_DEVICEID);
    forget(TFW_DICE_KEY_ALIAS);
    tfw_secure_zero(&s_dma, sizeof s_dma);
}

/* A refusal leaves no key behind: both slots deleted. */
static tfw_status_t refuse(void)
{
    els_clear();
    return TFW_ERR_CRYPTO;
}

static tfw_status_t els_sha256(const uint8_t *data, uint16_t len, uint8_t out[32])
{
    tfw_sha256(data, len, out);
    return TFW_OK;
}

static tfw_status_t els_derive(tfw_dice_key_t key, const uint8_t secret[32],
                               const uint8_t *label, uint8_t label_len)
{
    tfw_sha256_t h;

    if (!valid(key) || secret == NULL || label == NULL) {
        return TFW_ERR_RANGE;
    }
    if (tfw_els_enable() != TFW_OK) {
        return refuse();
    }
    /* derive replaces the slot's last key. */
    forget(key);
    tfw_sha256_init(&h);
    tfw_sha256_update(&h, secret, 32u);
    tfw_sha256_update(&h, label, label_len);
    tfw_sha256_final(&h, s_dma.data);
    tfw_secure_zero(&h, sizeof h);
    if (tfw_els_kdf(TFW_ELS_KDF_HKDF, DICE_ELS_DUK_SLOT, s_slot[key],
                    DICE_ELS_KP_KGSRC, s_dma.data) != TFW_OK ||
        tfw_els_keygen(s_slot[key], DICE_ELS_KP_SIGN, s_dma.pub[key]) != TFW_OK) {
        return refuse();
    }
    tfw_secure_zero(s_dma.data, sizeof s_dma.data);
    s_have[key] = 1u;
    return TFW_OK;
}

static tfw_status_t els_public(tfw_dice_key_t key, uint8_t pub[64])
{
    if (!valid(key) || !s_have[key] || pub == NULL) {
        return TFW_ERR_CRYPTO;
    }
    memcpy(pub, s_dma.pub[key], TFW_ELS_P256_PUB_LEN);
    return TFW_OK;
}

static tfw_status_t els_sign(tfw_dice_key_t key, const uint8_t digest[32],
                             uint8_t sig[64])
{
    if (!valid(key) || !s_have[key] || digest == NULL || sig == NULL) {
        return TFW_ERR_CRYPTO;
    }
    memcpy(s_dma.digest, digest, TFW_ELS_DIGEST_LEN);
    if (tfw_els_sign(s_slot[key], s_dma.digest, s_dma.sig) != TFW_OK) {
        return refuse();
    }
    memcpy(sig, s_dma.sig, TFW_ELS_P256_SIG_LEN);
    tfw_secure_zero(s_dma.sig, sizeof s_dma.sig);
    tfw_secure_zero(s_dma.digest, sizeof s_dma.digest);
    return TFW_OK;
}

const tfw_dice_crypto_t tfw_dice_crypto_els = {
    els_sha256, els_derive, els_public, els_sign, els_clear
};
