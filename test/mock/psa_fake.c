/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Host fake of the PSA Crypto calls in test/mock/psa/crypto.h (#608 slice 3),
 * over src/crypto/: SHA-256 and HMAC-SHA256 from sha256.c, the P-256 key and
 * its RFC 6979 signature from deviceid_p256.c. Keys are volatile slots,
 * made only by psa_import_key; a derivation never makes one (see crypto.h).
 */
#include <string.h>
#include "psa/crypto.h"
#include "psa/service.h"
#include "crypto/sha256.h"
#include "crypto/deviceid_p256.h"

#define FAKE_KEYS 8u
#define FAKE_MADE 16u
#define FAKE_HMAC PSA_ALG_HMAC(PSA_ALG_SHA_256)

typedef struct {
    psa_key_id_t         id;      /* PSA_KEY_ID_NULL when free */
    psa_key_attributes_t attr;
    uint8_t              seed[32]; /* the P-256 scalar, or the HMAC key */
    uint8_t              len;      /* the HMAC key's length */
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

    (void)attributes;
    (void)key;
    if (st != PSA_SUCCESS) {
        return st;
    }
    if (op->state != 1u || op->secret_len == 0u) {
        return PSA_ERROR_BAD_STATE;
    }
    /* The fake's only SECRET is one psa_key_derivation_input_bytes gave,
     * and PSA draws no key from that. */
    return PSA_ERROR_NOT_PERMITTED;
}

/* A scalar d with 0 < d < n: deviceid_p256.c maps it to itself. */
static int valid_scalar(const uint8_t d[32])
{
    uint8_t mapped[32];
    int     ok = tfw_deviceid_p256_scalar(d, mapped) && memcmp(mapped, d, 32u) == 0;

    memset(mapped, 0, sizeof mapped);
    return ok;
}

static psa_status_t import_policy(const psa_key_attributes_t *a, size_t len)
{
    if (a->type == PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1)) {
        if ((a->bits != 0u && a->bits != 256u) || len != 32u) {
            return PSA_ERROR_INVALID_ARGUMENT;
        }
        return key_policy_ok(a) ? PSA_SUCCESS : PSA_ERROR_NOT_PERMITTED;
    }
    if (a->type == PSA_KEY_TYPE_HMAC) {
        if (len == 0u || len > 32u || (a->bits != 0u && a->bits != 8u * len)) {
            return PSA_ERROR_INVALID_ARGUMENT;
        }
        return (a->usage == PSA_KEY_USAGE_SIGN_MESSAGE && a->alg == FAKE_HMAC &&
                a->alg2 == PSA_ALG_NONE) ? PSA_SUCCESS : PSA_ERROR_NOT_PERMITTED;
    }
    return PSA_ERROR_NOT_SUPPORTED;
}

psa_status_t psa_import_key(const psa_key_attributes_t *attributes,
                            const uint8_t *data, size_t data_length,
                            psa_key_id_t *key)
{
    psa_status_t st = enter(PSA_FAKE_IMPORT);
    fake_key_t  *slot = NULL;

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (s_made < FAKE_MADE) {
        s_made_attr[s_made] = *attributes;
        s_made_id[s_made] = PSA_KEY_ID_NULL;
        s_made++;
    }
    if (data == NULL) {
        return PSA_ERROR_INVALID_ARGUMENT;
    }
    st = import_policy(attributes, data_length);
    if (st != PSA_SUCCESS) {
        return st;
    }
    if (attributes->type != PSA_KEY_TYPE_HMAC && !valid_scalar(data)) {
        return PSA_ERROR_INVALID_ARGUMENT;
    }
    for (unsigned i = 0u; slot == NULL && i < FAKE_KEYS; i++) {
        if (s_keys[i].id == PSA_KEY_ID_NULL) {
            slot = &s_keys[i];
        }
    }
    if (slot == NULL) {
        return PSA_ERROR_INSUFFICIENT_MEMORY;
    }
    memcpy(slot->seed, data, data_length);
    slot->len = (uint8_t)data_length;
    slot->attr = *attributes;
    slot->attr.bits = 8u * data_length;
    slot->attr.lifetime = PSA_KEY_LIFETIME_VOLATILE;
    slot->id = s_next_id++;
    s_made_id[s_made - 1u] = slot->id;
    *key = slot->id;
    return PSA_SUCCESS;
}

psa_status_t psa_mac_compute(psa_key_id_t key, psa_algorithm_t alg,
                             const uint8_t *input, size_t input_length,
                             uint8_t *mac, size_t mac_size, size_t *mac_length)
{
    psa_status_t st = enter(PSA_FAKE_MAC_COMPUTE);
    fake_key_t  *k = find(key);

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (k == NULL) {
        return PSA_ERROR_INVALID_HANDLE;
    }
    if (k->attr.type != PSA_KEY_TYPE_HMAC ||
        (k->attr.usage & PSA_KEY_USAGE_SIGN_MESSAGE) == 0u || alg != k->attr.alg) {
        return PSA_ERROR_NOT_PERMITTED;
    }
    if (input_length > 0xffffu || (input == NULL && input_length != 0u)) {
        return PSA_ERROR_INVALID_ARGUMENT;
    }
    if (mac_size < 32u) {
        return PSA_ERROR_BUFFER_TOO_SMALL;
    }
    tfw_hmac_sha256(k->seed, k->len, input, (uint16_t)input_length, mac);
    *mac_length = 32u;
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
    if (k->attr.type != PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1)) {
        return PSA_ERROR_INVALID_ARGUMENT;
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

/* ---- the secure-partition calls (#608 slice 4): test/mock/psa/service.h --- */

#define FAKE_HANDLE ((psa_handle_t)0x608)

static psa_fake_msg_t s_msg;
static int            s_pending;   /* posted, not yet replied */
static int            s_taken;     /* psa_get has handed it over */
static uint8_t        s_out[PSA_MAX_IOVEC][PSA_FAKE_OUT_MAX];
static size_t         s_out_len[PSA_MAX_IOVEC];
static size_t         s_in_pos[PSA_MAX_IOVEC];
static unsigned       s_writes;
static unsigned       s_replies;
static psa_status_t   s_reply;
static unsigned       s_violations;

void psa_fake_service_reset(void)
{
    memset(&s_msg, 0, sizeof s_msg);
    memset(s_out, 0, sizeof s_out);
    memset(s_out_len, 0, sizeof s_out_len);
    memset(s_in_pos, 0, sizeof s_in_pos);
    s_pending    = 0;
    s_taken      = 0;
    s_writes     = 0u;
    s_replies    = 0u;
    s_reply      = PSA_SUCCESS;
    s_violations = 0u;
}

void psa_fake_post(const psa_fake_msg_t *m)
{
    psa_fake_service_reset();
    s_msg     = *m;
    s_pending = 1;
}

const uint8_t *psa_fake_written(uint32_t idx, size_t *len)
{
    *len = idx < PSA_MAX_IOVEC ? s_out_len[idx] : 0u;
    return idx < PSA_MAX_IOVEC ? s_out[idx] : NULL;
}

unsigned psa_fake_writes(void) { return s_writes; }

unsigned psa_fake_replies(psa_status_t *status)
{
    *status = s_reply;
    return s_replies;
}

unsigned psa_fake_violations(void) { return s_violations; }

/* The handle names the posted message while it is taken and unanswered. */
static int live(psa_handle_t h)
{
    if (h != FAKE_HANDLE || !s_pending || !s_taken) {
        s_violations++;
        return 0;
    }
    return 1;
}

psa_status_t psa_get(psa_signal_t signal, psa_msg_t *msg)
{
    uint32_t i;

    (void)signal;
    if (!s_pending || s_taken) {
        s_violations++;
        return PSA_ERROR_DOES_NOT_EXIST;
    }
    memset(msg, 0, sizeof *msg);
    msg->type      = s_msg.type;
    msg->handle    = FAKE_HANDLE;
    msg->client_id = -1;  /* non-secure callers have negative ids */
    for (i = 0u; i < PSA_MAX_IOVEC; i++) {
        msg->in_size[i]  = s_msg.in_size[i];
        msg->out_size[i] = s_msg.out_size[i];
    }
    s_taken = 1;
    return PSA_SUCCESS;
}

size_t psa_read(psa_handle_t msg_handle, uint32_t invec_idx, void *buffer,
                size_t num_bytes)
{
    size_t n;

    if (!live(msg_handle)) {
        return 0u;
    }
    if (invec_idx >= PSA_MAX_IOVEC) {
        s_violations++;
        return 0u;
    }
    n = s_msg.in_size[invec_idx] - s_in_pos[invec_idx];
    if (num_bytes < n) {
        n = num_bytes;
    }
    if (n != 0u) {
        memcpy(buffer, (const uint8_t *)s_msg.in[invec_idx] + s_in_pos[invec_idx], n);
    }
    s_in_pos[invec_idx] += n;
    return n;
}

void psa_write(psa_handle_t msg_handle, uint32_t outvec_idx,
               const void *buffer, size_t num_bytes)
{
    size_t room;

    s_writes++;
    if (!live(msg_handle)) {
        return;
    }
    if (outvec_idx >= PSA_MAX_IOVEC || s_msg.out_size[outvec_idx] > PSA_FAKE_OUT_MAX) {
        s_violations++;
        return;
    }
    room = s_msg.out_size[outvec_idx] - s_out_len[outvec_idx];
    if (num_bytes > room) {
        s_violations++;  /* TF-M panics on a write past the vector */
        return;
    }
    memcpy(s_out[outvec_idx] + s_out_len[outvec_idx], buffer, num_bytes);
    s_out_len[outvec_idx] += num_bytes;
}

void psa_reply(psa_handle_t msg_handle, psa_status_t status)
{
    if (!live(msg_handle)) {
        return;
    }
    s_replies++;
    s_reply   = status;
    s_pending = 0;
}
