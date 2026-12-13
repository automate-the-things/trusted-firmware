/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The TF-M side of the DICE partition (#608 slice 3, ruling 1024 (a)): the
 * SFN entry points src/tz/tfm/tfw_dice.yaml names, over the TF-M-free logic in
 * src/tz/dice_partition.c.
 *
 * At init it derives the UDS from the platform's hardware unique key and reads
 * the non-secure image's measurement, then starts the service over them:
 *
 *   UDS         = HKDF-SHA256(TFM_BUILTIN_KEY_ID_HUK, no salt,
 *                             info TFW_DICE_UDS_INFO), 32 bytes
 *   measurement = Measured Boot slot TFW_DICE_MEASUREMENT_SLOT (RT_1, the
 *                 non-secure image BL2 measured), SHA-256, refused unless the
 *                 slot is locked
 *
 * A refusal leaves the service stopped: every call then answers
 * TFW_ERR_NOT_PROVISIONED, and the init still answers PSA_SUCCESS so TF-M
 * boots the non-secure side, which reads the refusal from its first call.
 *
 * The service function turns one psa_msg_t into a tfw_dice_msg_t over
 * psa_read and psa_write, and answers the dispatch's tfw_status_t.
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "psa/crypto.h"
#include "psa/service.h"
#include "psa_manifest/tfw_dice.h"
#include "tfm_builtin_key_ids.h"
#include "measured_boot_api.h"
#include "../dice_partition.h"
#include "tfw_dice_partition.h"
#include "tfw/crypto.h"
#include "../../caps/attest.h"
#include "../../core/secure_zero.h"

#ifndef TFW_DICE_TIER
#define TFW_DICE_TIER TFW_CRYPTO_SOFTWARE
#endif

/* Each Measured Boot field's buffer: the largest any of them is (a SHA-512
 * signer ID or measurement). */
#define MB_FIELD_MAX 64u

tfw_status_t tfw_dice_tfm_uds(uint8_t uds[32])
{
    psa_key_derivation_operation_t op = PSA_KEY_DERIVATION_OPERATION_INIT;
    psa_status_t st;

    st = psa_key_derivation_setup(&op, PSA_ALG_HKDF(PSA_ALG_SHA_256));
    if (st == PSA_SUCCESS) {
        st = psa_key_derivation_input_key(&op, PSA_KEY_DERIVATION_INPUT_SECRET,
                                          (psa_key_id_t)TFM_BUILTIN_KEY_ID_HUK);
    }
    if (st == PSA_SUCCESS) {
        st = psa_key_derivation_input_bytes(&op, PSA_KEY_DERIVATION_INPUT_INFO,
                                            (const uint8_t *)TFW_DICE_UDS_INFO,
                                            TFW_DICE_UDS_INFO_LEN);
    }
    if (st == PSA_SUCCESS) {
        st = psa_key_derivation_output_bytes(&op, uds, 32u);
    }
    (void)psa_key_derivation_abort(&op);
    if (st != PSA_SUCCESS) {
        tfw_secure_zero(uds, 32u);
        return TFW_ERR_NOT_PROVISIONED;
    }
    return TFW_OK;
}

tfw_status_t tfw_dice_tfm_measurement(uint8_t out[32])
{
    uint8_t signer[MB_FIELD_MAX];
    uint8_t version[MB_FIELD_MAX];
    uint8_t sw_type[MB_FIELD_MAX];
    uint8_t value[MB_FIELD_MAX];
    size_t signer_len = 0u;
    size_t version_len = 0u;
    size_t sw_type_len = 0u;
    size_t value_len = 0u;
    uint32_t algo = 0u;
    bool locked = false;
    psa_status_t st;

    st = tfm_measured_boot_read_measurement(
        TFW_DICE_MEASUREMENT_SLOT, signer, sizeof(signer), &signer_len,
        version, sizeof(version), &version_len, &algo, sw_type,
        sizeof(sw_type), &sw_type_len, value, sizeof(value), &value_len,
        &locked);
    if (st != PSA_SUCCESS || !locked || algo != (uint32_t)PSA_ALG_SHA_256 ||
        value_len != 32u) {
        return TFW_ERR_NOT_PROVISIONED;
    }
    memcpy(out, value, 32u);
    return TFW_OK;
}

psa_status_t tfw_dice_partition_init(void)
{
    uint8_t uds[32];
    uint8_t measurement[32];

    if (tfw_dice_tfm_uds(uds) != TFW_OK) {
        (void)tfw_dice_partition_start(NULL, NULL, TFW_DICE_TIER);
        return PSA_SUCCESS;
    }
    if (tfw_dice_tfm_measurement(measurement) != TFW_OK) {
        (void)tfw_dice_partition_start(NULL, NULL, TFW_DICE_TIER);
    } else {
        (void)tfw_dice_partition_start(uds, measurement, TFW_DICE_TIER);
    }
    tfw_secure_zero(uds, sizeof(uds));
    return PSA_SUCCESS;
}

static size_t msg_read(void *ctx, uint32_t vec, void *buf, size_t len)
{
    return psa_read(((const psa_msg_t *)ctx)->handle, vec, buf, len);
}

static void msg_write(void *ctx, uint32_t vec, const void *buf, size_t len)
{
    psa_write(((const psa_msg_t *)ctx)->handle, vec, buf, len);
}

psa_status_t tfw_dice_service_sfn(const psa_msg_t *msg)
{
    tfw_dice_msg_t m;
    uint32_t i;

    memset(&m, 0, sizeof(m));
    for (i = 0u; i < TFW_DICE_IOVEC; i++) {
        m.in_size[i] = msg->in_size[i];
        m.out_size[i] = msg->out_size[i];
    }
    m.read = msg_read;
    m.write = msg_write;
    m.ctx = (void *)(uintptr_t)msg;
    return (psa_status_t)tfw_dice_dispatch(msg->type, &m);
}

/*
 * alias.c's firmware path (tfw_alias_cert over the image's own provider) is
 * linked in with the builder the service uses but never called in the
 * partition: the service passes every input itself. These answer as an image
 * with no provider would.
 */
tfw_crypto_tier_t tfw_crypto_tier(void) { return TFW_CRYPTO_NONE; }

tfw_status_t tfw_crypto_pubkey(uint8_t out[64])
{
    (void)out;
    return TFW_ERR_NOT_PROVISIONED;
}

tfw_status_t tfw_crypto_sign(const uint8_t digest[32], uint8_t sig[64],
                             uint8_t *alg)
{
    (void)digest;
    (void)sig;
    (void)alg;
    return TFW_ERR_NOT_PROVISIONED;
}

void tfw_attest_measurement(uint8_t out[32]) { memset(out, 0, 32u); }

const uint8_t *tfw_attest_device_id(void)
{
    static const uint8_t none[32];
    return none;
}
