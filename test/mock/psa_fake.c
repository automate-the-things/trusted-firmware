/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Host fake of the PSA Crypto calls in test/mock/psa/crypto.h (#608 slice 3),
 * over src/crypto/: SHA-256 and HMAC-SHA256 from sha256.c, the P-256 key and
 * its RFC 6979 signature from deviceid_p256.c. Keys are volatile slots;
 * derivation is HKDF-Extract only (PRK = HMAC-SHA256(salt, secret)), the one
 * algorithm the provider uses.
 */
#include <string.h>
#include "psa/crypto.h"
#include "crypto/sha256.h"
#include "crypto/deviceid_p256.h"

#define FAKE_KEYS 8u
#define FAKE_MADE 16u

typedef struct {
    psa_key_id_t         id;      /* PSA_KEY_ID_NULL when free */
    psa_key_attributes_t attr;
    uint8_t              seed[32];
} fake_key_t;

static fake_key_t           s_keys[FAKE_KEYS];
static psa_key_id_t         s_next_id = 0x100u;  /* never PSA_KEY_ID_NULL */
static unsigned             s_calls[PSA_FAKE_CALL_COUNT];
static unsigned             s_fail_at[PSA_FAKE_CALL_COUNT];
static psa_status_t         s_fail_status[PSA_FAKE_CALL_COUNT];
static unsigned             s_open;
static unsigned             s_made;
static psa_key_attributes_t s_made_attr[FAKE_MADE];
static psa_key_id_t         s_made_id[FAKE_MADE];

void psa_fake_reset(void)
{
    memset(s_keys, 0, sizeof s_keys);
    memset(s_calls, 0, sizeof s_calls);
    memset(s_fail_at, 0, sizeof s_fail_at);
    memset(s_fail_status, 0, sizeof s_fail_status);
    memset(s_made_attr, 0, sizeof s_made_attr);
    memset(s_made_id, 0, sizeof s_made_id);
    s_next_id = 0x100u;
    s_open = 0u;
    s_made = 0u;
}

void psa_fake_fail(psa_fake_call_t call, unsigned nth, psa_status_t status)
{
    s_fail_at[call] = s_calls[call] + nth;
    s_fail_status[call] = status;
}

unsigned psa_fake_calls(psa_fake_call_t call)
{
    return s_calls[call];
}

unsigned psa_fake_live_keys(void)
{
    unsigned i, n = 0u;

    for (i = 0u; i < FAKE_KEYS; i++) {
        n += (s_keys[i].id != PSA_KEY_ID_NULL) ? 1u : 0u;
    }
    return n;
}

unsigned psa_fake_open_derivations(void)
{
    return s_open;
}

unsigned psa_fake_made(void)
{
    return s_made;
}

const psa_key_attributes_t *psa_fake_made_attributes(unsigned i)
{
    return (i < s_made) ? &s_made_attr[i] : NULL;
}

psa_key_id_t psa_fake_made_id(unsigned i)
{
    return (i < s_made) ? s_made_id[i] : PSA_KEY_ID_NULL;
}

static fake_key_t *find(psa_key_id_t key)
{
    unsigned i;

    if (key == PSA_KEY_ID_NULL) {
        return NULL;
    }
    for (i = 0u; i < FAKE_KEYS; i++) {
        if (s_keys[i].id == key) {
            return &s_keys[i];
        }
    }
    return NULL;
}

int psa_fake_key_alive(psa_key_id_t key)
{
    return find(key) != NULL;
}

/* Counts the call; answers the armed failure when this is the armed call. */
static psa_status_t enter(psa_fake_call_t call)
{
    s_calls[call]++;
    if (s_fail_at[call] != 0u && s_calls[call] == s_fail_at[call]) {
        s_fail_at[call] = 0u;
        return s_fail_status[call];
    }
    return PSA_SUCCESS;
}

psa_status_t psa_hash_compute(psa_algorithm_t alg, const uint8_t *input,
                              size_t input_length, uint8_t *hash,
                              size_t hash_size, size_t *hash_length)
{
    psa_status_t st = enter(PSA_FAKE_HASH_COMPUTE);

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (alg != PSA_ALG_SHA_256 || input_length > 0xffffu ||
        (input == NULL && input_length != 0u)) {
        return PSA_ERROR_NOT_SUPPORTED;
    }
    if (hash_size < 32u) {
        return PSA_ERROR_BUFFER_TOO_SMALL;
    }
    tfw_sha256(input, (uint16_t)input_length, hash);
    *hash_length = 32u;
    return PSA_SUCCESS;
}

psa_status_t psa_key_derivation_setup(psa_key_derivation_operation_t *op,
                                      psa_algorithm_t alg)
{
    psa_status_t st = enter(PSA_FAKE_KDF_SETUP);

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (op->state != 0u) {
        return PSA_ERROR_BAD_STATE;
    }
    if (alg != PSA_ALG_HKDF_EXTRACT(PSA_ALG_SHA_256)) {
        return PSA_ERROR_NOT_SUPPORTED;
    }
    op->alg = alg;
    op->state = 1u;
    s_open++;
    return PSA_SUCCESS;
}

psa_status_t psa_key_derivation_input_bytes(psa_key_derivation_operation_t *op,
                                            psa_key_derivation_step_t step,
                                            const uint8_t *data,
                                            size_t data_length)
{
    psa_status_t st = enter(PSA_FAKE_KDF_INPUT);

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (op->state != 1u || data_length > 64u || (data == NULL && data_length != 0u)) {
        return PSA_ERROR_BAD_STATE;
    }
    /* HKDF takes the salt, then the secret, each once. */
    if (step == PSA_KEY_DERIVATION_INPUT_SALT && op->salt_len == 0u &&
        op->secret_len == 0u) {
        memcpy(op->salt, data, data_length);
        op->salt_len = (uint8_t)data_length;
        return PSA_SUCCESS;
    }
    if (step == PSA_KEY_DERIVATION_INPUT_SECRET && op->salt_len != 0u &&
        op->secret_len == 0u && data_length != 0u) {
        memcpy(op->secret, data, data_length);
        op->secret_len = (uint8_t)data_length;
        return PSA_SUCCESS;
    }
    return PSA_ERROR_BAD_STATE;
}

static int key_policy_ok(const psa_key_attributes_t *a)
{
    return a->usage == PSA_KEY_USAGE_SIGN_HASH && a->alg2 == PSA_ALG_NONE;
}

psa_status_t psa_key_derivation_output_key(const psa_key_attributes_t *attributes,
                                           psa_key_derivation_operation_t *op,
                                           psa_key_id_t *key)
{
    psa_status_t st = enter(PSA_FAKE_KDF_OUTPUT_KEY);
    uint8_t      pub[64];
    fake_key_t  *slot;

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (s_made < FAKE_MADE) {
        s_made_attr[s_made] = *attributes;
        s_made_id[s_made] = PSA_KEY_ID_NULL;
        s_made++;
    }
    if (op->state != 1u || op->secret_len == 0u) {
        return PSA_ERROR_BAD_STATE;
    }
    if (attributes->type != PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1) ||
        attributes->bits != 256u) {
        return PSA_ERROR_NOT_SUPPORTED;
    }
    if (!key_policy_ok(attributes)) {
        return PSA_ERROR_NOT_PERMITTED;
    }
    slot = NULL;
    for (unsigned i = 0u; slot == NULL && i < FAKE_KEYS; i++) {
        if (s_keys[i].id == PSA_KEY_ID_NULL) {
            slot = &s_keys[i];
        }
    }
    if (slot == NULL) {
        return PSA_ERROR_INSUFFICIENT_MEMORY;
    }
    op->state = 2u;
    tfw_hmac_sha256(op->salt, op->salt_len, op->secret, op->secret_len, slot->seed);
    if (!tfw_deviceid_p256_public(slot->seed, pub)) {
        memset(slot->seed, 0, sizeof slot->seed);
        return PSA_ERROR_INSUFFICIENT_DATA;
    }
    slot->attr = *attributes;
    slot->attr.lifetime = PSA_KEY_LIFETIME_VOLATILE;
    slot->id = s_next_id++;
    s_made_id[s_made - 1u] = slot->id;
    *key = slot->id;
    return PSA_SUCCESS;
}

psa_status_t psa_key_derivation_abort(psa_key_derivation_operation_t *op)
{
    if (op->state != 0u) {
        s_open--;
    }
    memset(op, 0, sizeof *op);
    return PSA_SUCCESS;
}

psa_status_t psa_export_public_key(psa_key_id_t key, uint8_t *data,
                                   size_t data_size, size_t *data_length)
{
    psa_status_t st = enter(PSA_FAKE_EXPORT_PUBLIC);
    fake_key_t  *k = find(key);

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (k == NULL) {
        return PSA_ERROR_INVALID_HANDLE;
    }
    if (data_size < 65u) {
        return PSA_ERROR_BUFFER_TOO_SMALL;
    }
    if (!tfw_deviceid_p256_public(k->seed, &data[1])) {
        return PSA_ERROR_CORRUPTION_DETECTED;
    }
    data[0] = 0x04u;
    *data_length = 65u;
    return PSA_SUCCESS;
}

psa_status_t psa_sign_hash(psa_key_id_t key, psa_algorithm_t alg,
                           const uint8_t *hash, size_t hash_length,
                           uint8_t *signature, size_t signature_size,
                           size_t *signature_length)
{
    psa_status_t st = enter(PSA_FAKE_SIGN_HASH);
    fake_key_t  *k = find(key);

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (k == NULL) {
        return PSA_ERROR_INVALID_HANDLE;
    }
    if ((k->attr.usage & PSA_KEY_USAGE_SIGN_HASH) == 0u || alg != k->attr.alg) {
        return PSA_ERROR_NOT_PERMITTED;
    }
    if (hash_length != 32u) {
        return PSA_ERROR_INVALID_ARGUMENT;
    }
    if (signature_size < 64u) {
        return PSA_ERROR_BUFFER_TOO_SMALL;
    }
    if (!tfw_deviceid_p256_sign(k->seed, hash, signature)) {
        return PSA_ERROR_CORRUPTION_DETECTED;
    }
    *signature_length = 64u;
    return PSA_SUCCESS;
}

psa_status_t psa_destroy_key(psa_key_id_t key)
{
    psa_status_t st = enter(PSA_FAKE_DESTROY);
    fake_key_t  *k;

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (key == PSA_KEY_ID_NULL) {
        return PSA_SUCCESS;
    }
    k = find(key);
    if (k == NULL) {
        return PSA_ERROR_INVALID_HANDLE;
    }
    memset(k, 0, sizeof *k);
    return PSA_SUCCESS;
}

psa_status_t psa_get_key_attributes(psa_key_id_t key,
                                    psa_key_attributes_t *attributes)
{
    fake_key_t *k = find(key);

    if (k == NULL) {
        return PSA_ERROR_INVALID_HANDLE;
    }
    *attributes = k->attr;
    return PSA_SUCCESS;
}
