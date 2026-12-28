/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE core's PSA Crypto provider (#608 slice 3, ADR #15, plan Q1): the
 * provider seam of dice_crypto.h over PSA Crypto inside our partition, and
 * nothing else of PSA (no ITS, no PS).
 *
 * derive makes each key the soft provider's key (plan Q10, option (b)): the
 * secret (UDS, CDI) is imported as a volatile HMAC-SHA256 key, used once by
 * psa_mac_compute for the seed HMAC-SHA256(secret, label) and destroyed; the
 * seed is mapped to a P-256 scalar as src/crypto/deviceid_p256.c maps it
 * (hashed with SHA-256 until it is in [1, n-1]); the scalar is imported by
 * psa_import_key and zeroed on every path. One UDS gives one DeviceID on
 * every provider, and the soft vectors hold here. PSA's own key derivation
 * cannot do this: psa_key_derivation_output_key refuses a SECRET supplied as
 * bytes. The seed and scalar sit in partition RAM for the import, as the
 * seed does in the soft tier.
 *
 * The key's usage is PSA_KEY_USAGE_SIGN_HASH alone (never EXPORT or COPY),
 * its one algorithm deterministic ECDSA over SHA-256 (RFC 6979, as the soft
 * tier signs), its lifetime volatile. The private key never leaves the Crypto
 * service after the import; the public point comes from
 * psa_export_public_key. clear destroys both keys.
 *
 * Every PSA error is TFW_ERR_CRYPTO; nothing is written to an output unless
 * the entry answers TFW_OK.
 */
#include <string.h>
#include "psa/crypto.h"
#include "../dice_crypto.h"
#include "../../core/secure_zero.h"

#define PSA_DICE_ALG PSA_ALG_DETERMINISTIC_ECDSA(PSA_ALG_SHA_256)
#define PSA_DICE_MAC PSA_ALG_HMAC(PSA_ALG_SHA_256)

/* The P-256 group order n, big-endian. */
static const uint8_t P256_N[32] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xBC, 0xE6, 0xFA, 0xAD, 0xA7, 0x17, 0x9E, 0x84,
    0xF3, 0xB9, 0xCA, 0xC2, 0xFC, 0x63, 0x25, 0x51
};

extern const tfw_dice_crypto_t tfw_dice_crypto_psa;

/*
 * One slot per DICE key, and one for the seed's HMAC key, which holds the
 * secret: a key whose psa_destroy_key failed stays in its slot, unusable
 * (its bit in s_stuck), so clear and the next derive retry the destroy; a
 * derive that cannot empty the slots is refused rather than leak the key.
 */
#define SLOT_MAC   ((unsigned)TFW_DICE_KEY_COUNT)
#define SLOT_COUNT (SLOT_MAC + 1u)

static psa_key_id_t s_key[SLOT_COUNT];
static uint8_t      s_stuck;

static psa_key_id_t key_of(tfw_dice_key_t key)
{
    if ((unsigned)key >= (unsigned)TFW_DICE_KEY_COUNT ||
        (s_stuck & (1u << (unsigned)key)) != 0u) {
        return PSA_KEY_ID_NULL;
    }
    return s_key[key];
}

/* Destroys the slot's key: 1 when the slot is empty after it, 0 when PSA
 * refused and the slot keeps the handle for a retry. */
static int forget(unsigned slot)
{
    if (s_key[slot] != PSA_KEY_ID_NULL) {
        if (psa_destroy_key(s_key[slot]) != PSA_SUCCESS) {
            s_stuck = (uint8_t)(s_stuck | (1u << slot));
            return 0;
        }
        s_key[slot] = PSA_KEY_ID_NULL;
    }
    s_stuck = (uint8_t)(s_stuck & ~(1u << slot));
    return 1;
}

static tfw_status_t prov_sha256(const uint8_t *data, uint16_t len, uint8_t out[32])
{
    uint8_t digest[32];
    size_t  n = 0u;

    if (psa_hash_compute(PSA_ALG_SHA_256, data, len, digest, sizeof digest, &n) !=
            PSA_SUCCESS || n != sizeof digest) {
        tfw_secure_zero(digest, sizeof digest);
        return TFW_ERR_CRYPTO;
    }
    memcpy(out, digest, sizeof digest);
    return TFW_OK;
}

/* The seed HMAC-SHA256(secret, label), by a one-use HMAC key. */
static psa_status_t seed_of(const uint8_t secret[32], const uint8_t *label,
                            uint8_t label_len, uint8_t seed[32])
{
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    size_t       n = 0u;
    psa_status_t st;

    psa_set_key_type(&attr, PSA_KEY_TYPE_HMAC);
    psa_set_key_bits(&attr, 256u);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_algorithm(&attr, PSA_DICE_MAC);
    st = psa_import_key(&attr, secret, 32u, &s_key[SLOT_MAC]);
    if (st == PSA_SUCCESS) {
        st = psa_mac_compute(s_key[SLOT_MAC], PSA_DICE_MAC, label, label_len,
                             seed, 32u, &n);
        if (st == PSA_SUCCESS && n != 32u) {
            st = PSA_ERROR_GENERIC_ERROR;
        }
    } else {
        s_key[SLOT_MAC] = PSA_KEY_ID_NULL;
    }
    /* The HMAC key holds the secret: a seed is no good if it outlives us. */
    if (!forget(SLOT_MAC) && st == PSA_SUCCESS) {
        st = PSA_ERROR_GENERIC_ERROR;
    }
    return st;
}

/* 0 < v < n, the P-256 group order. */
static int is_scalar(const uint8_t v[32])
{
    uint8_t acc = 0u;
    uint8_t i;

    for (i = 0u; i < 32u; i++) {
        acc = (uint8_t)(acc | v[i]);
    }
    if (acc == 0u) {
        return 0;
    }
    for (i = 0u; i < 32u; i++) {
        if (v[i] != P256_N[i]) {
            return v[i] < P256_N[i];
        }
    }
    return 0;
}

/* deviceid_p256.c's map: a seed that is no scalar is replaced by its
 * SHA-256 until it is one. (That file hashes again if uECC finds no public
 * point for a scalar, which cannot happen for one in [1, n-1].) */
static psa_status_t scalar_of(uint8_t d[32])
{
    uint8_t      next[32];
    size_t       n = 0u;
    psa_status_t st = PSA_SUCCESS;

    while (st == PSA_SUCCESS && !is_scalar(d)) {
        st = psa_hash_compute(PSA_ALG_SHA_256, d, 32u, next, sizeof next, &n);
        if (st == PSA_SUCCESS && n != sizeof next) {
            st = PSA_ERROR_GENERIC_ERROR;
        }
        if (st == PSA_SUCCESS) {
            memcpy(d, next, sizeof next);
        }
    }
    tfw_secure_zero(next, sizeof next);
    return st;
}

static tfw_status_t prov_derive(tfw_dice_key_t key, const uint8_t secret[32],
                               const uint8_t *label, uint8_t label_len)
{
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_key_id_t id = PSA_KEY_ID_NULL;
    uint8_t      d[32];
    psa_status_t st;

    if ((unsigned)key >= (unsigned)TFW_DICE_KEY_COUNT || secret == NULL ||
        label == NULL) {
        return TFW_ERR_RANGE;
    }
    /* A key PSA would not destroy is never dropped for a new one: the
     * slot keeps it, and derive answers TFW_ERR_CRYPTO until a retry
     * succeeds. */
    if (!forget(SLOT_MAC) || !forget((unsigned)key)) {
        return TFW_ERR_CRYPTO;
    }
    psa_set_key_type(&attr, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&attr, 256u);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_HASH);
    psa_set_key_algorithm(&attr, PSA_DICE_ALG);

    st = seed_of(secret, label, label_len, d);
    if (st == PSA_SUCCESS) {
        st = scalar_of(d);
    }
    if (st == PSA_SUCCESS) {
        st = psa_import_key(&attr, d, sizeof d, &id);
    }
    tfw_secure_zero(d, sizeof d);
    if (st != PSA_SUCCESS || id == PSA_KEY_ID_NULL) {
        return TFW_ERR_CRYPTO;
    }
    s_key[key] = id;
    return TFW_OK;
}

static tfw_status_t prov_public(tfw_dice_key_t key, uint8_t pub[64])
{
    psa_key_id_t id = key_of(key);
    uint8_t      point[65];
    size_t       n = 0u;

    if (id == PSA_KEY_ID_NULL ||
        psa_export_public_key(id, point, sizeof point, &n) != PSA_SUCCESS ||
        n != sizeof point || point[0] != 0x04u) {
        return TFW_ERR_CRYPTO;
    }
    memcpy(pub, &point[1], 64u);
    return TFW_OK;
}

static tfw_status_t prov_sign(tfw_dice_key_t key, const uint8_t digest[32],
                             uint8_t sig[64])
{
    psa_key_id_t id = key_of(key);
    uint8_t      rs[64];
    size_t       n = 0u;

    if (id == PSA_KEY_ID_NULL ||
        psa_sign_hash(id, PSA_DICE_ALG, digest, 32u, rs, sizeof rs, &n) !=
            PSA_SUCCESS || n != sizeof rs) {
        return TFW_ERR_CRYPTO;
    }
    memcpy(sig, rs, sizeof rs);
    return TFW_OK;
}

static void prov_clear(void)
{
    unsigned slot;

    for (slot = 0u; slot < SLOT_COUNT; slot++) {
        (void)forget(slot);
    }
}

const tfw_dice_crypto_t tfw_dice_crypto_psa = {
    prov_sha256, prov_derive, prov_public, prov_sign, prov_clear
};
