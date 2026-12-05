/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE core's PSA Crypto provider (#608 slice 3, ADR #15, plan Q1): the
 * provider seam of dice_crypto.h over PSA Crypto inside our partition, and
 * nothing else of PSA (no ITS, no PS).
 *
 * derive makes each key a P-256 key pair by PSA key derivation: HKDF-Extract
 * with SHA-256, the secret (UDS, CDI) as the salt and the label as the input
 * secret, so the PRK is HMAC-SHA256(secret, label), the soft provider's seed;
 * the key is drawn from it by psa_key_derivation_output_key. The key's usage
 * is PSA_KEY_USAGE_SIGN_HASH alone (never EXPORT or COPY), its one algorithm
 * deterministic ECDSA over SHA-256 (RFC 6979, as the soft tier signs), its
 * lifetime volatile. The private key never leaves the Crypto service; the
 * public point comes from psa_export_public_key. clear destroys both keys.
 *
 * Every PSA error is TFW_ERR_CRYPTO; nothing is written to an output unless
 * the entry answers TFW_OK.
 */
#include <string.h>
#include "psa/crypto.h"
#include "../dice_crypto.h"
#include "../../core/secure_zero.h"

#define PSA_DICE_ALG PSA_ALG_DETERMINISTIC_ECDSA(PSA_ALG_SHA_256)

extern const tfw_dice_crypto_t tfw_dice_crypto_psa;

static psa_key_id_t s_key[TFW_DICE_KEY_COUNT];

static psa_key_id_t key_of(tfw_dice_key_t key)
{
    if ((unsigned)key >= (unsigned)TFW_DICE_KEY_COUNT) {
        return PSA_KEY_ID_NULL;
    }
    return s_key[key];
}

/* Destroys the slot's key; the slot is empty whatever PSA answers. */
static void forget(tfw_dice_key_t key)
{
    if (s_key[key] != PSA_KEY_ID_NULL) {
        (void)psa_destroy_key(s_key[key]);
        s_key[key] = PSA_KEY_ID_NULL;
    }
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

static tfw_status_t prov_derive(tfw_dice_key_t key, const uint8_t secret[32],
                               const uint8_t *label, uint8_t label_len)
{
    psa_key_derivation_operation_t op = PSA_KEY_DERIVATION_OPERATION_INIT;
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_key_id_t id = PSA_KEY_ID_NULL;
    psa_status_t st;

    if ((unsigned)key >= (unsigned)TFW_DICE_KEY_COUNT || secret == NULL ||
        label == NULL) {
        return TFW_ERR_RANGE;
    }
    forget(key);
    psa_set_key_type(&attr, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&attr, 256u);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_HASH);
    psa_set_key_algorithm(&attr, PSA_DICE_ALG);

    st = psa_key_derivation_setup(&op, PSA_ALG_HKDF_EXTRACT(PSA_ALG_SHA_256));
    if (st == PSA_SUCCESS) {
        st = psa_key_derivation_input_bytes(&op, PSA_KEY_DERIVATION_INPUT_SALT,
                                            secret, 32u);
    }
    if (st == PSA_SUCCESS) {
        st = psa_key_derivation_input_bytes(&op, PSA_KEY_DERIVATION_INPUT_SECRET,
                                            label, label_len);
    }
    if (st == PSA_SUCCESS) {
        st = psa_key_derivation_output_key(&attr, &op, &id);
    }
    (void)psa_key_derivation_abort(&op);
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
    forget(TFW_DICE_KEY_DEVICEID);
    forget(TFW_DICE_KEY_ALIAS);
}

const tfw_dice_crypto_t tfw_dice_crypto_psa = {
    prov_sha256, prov_derive, prov_public, prov_sign, prov_clear
};
