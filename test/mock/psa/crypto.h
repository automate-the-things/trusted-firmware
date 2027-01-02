/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Host fake of the PSA Crypto API (#608 slice 3): only the types, constants
 * and calls src/tz/tfm/dice_crypto_psa.c uses, and no more. The values are
 * the PSA Certified Crypto API 1.1 encodings; the TF-M build includes TF-M's
 * own psa/crypto.h instead of this file. psa_fake.c implements the calls over
 * src/crypto/ and records each key it makes.
 *
 * psa_set_key_enrollment_algorithm is the Mbed TLS (TF-M) extension that
 * gives a key a second permitted algorithm; the fake records it so a test
 * can show the provider never sets one.
 *
 * psa_crypto_init and psa_generate_random are the two calls of
 * src/hal/cortex-m/stm32h5/hal_rng_psa.c; its own test implements them.
 */
#ifndef TFW_TEST_MOCK_PSA_CRYPTO_H
#define TFW_TEST_MOCK_PSA_CRYPTO_H

#include <stddef.h>
#include <stdint.h>

typedef int32_t  psa_status_t;
typedef uint32_t psa_key_id_t;
typedef uint16_t psa_key_type_t;
typedef uint8_t  psa_ecc_family_t;
typedef uint32_t psa_algorithm_t;
typedef uint32_t psa_key_usage_t;
typedef uint32_t psa_key_lifetime_t;
typedef uint16_t psa_key_derivation_step_t;

#define PSA_SUCCESS                    ((psa_status_t)0)
#define PSA_ERROR_GENERIC_ERROR        ((psa_status_t)-132)
#define PSA_ERROR_NOT_PERMITTED        ((psa_status_t)-133)
#define PSA_ERROR_NOT_SUPPORTED        ((psa_status_t)-134)
#define PSA_ERROR_INVALID_ARGUMENT     ((psa_status_t)-135)
#define PSA_ERROR_INVALID_HANDLE       ((psa_status_t)-136)
#define PSA_ERROR_BAD_STATE            ((psa_status_t)-137)
#define PSA_ERROR_BUFFER_TOO_SMALL     ((psa_status_t)-138)
#define PSA_ERROR_ALREADY_EXISTS       ((psa_status_t)-139)
#define PSA_ERROR_DOES_NOT_EXIST       ((psa_status_t)-140)
#define PSA_ERROR_INSUFFICIENT_MEMORY  ((psa_status_t)-141)
#define PSA_ERROR_INSUFFICIENT_STORAGE ((psa_status_t)-142)
#define PSA_ERROR_INSUFFICIENT_DATA    ((psa_status_t)-143)
#define PSA_ERROR_COMMUNICATION_FAILURE ((psa_status_t)-145)
#define PSA_ERROR_STORAGE_FAILURE      ((psa_status_t)-146)
#define PSA_ERROR_HARDWARE_FAILURE     ((psa_status_t)-147)
#define PSA_ERROR_INSUFFICIENT_ENTROPY ((psa_status_t)-148)
#define PSA_ERROR_INVALID_SIGNATURE    ((psa_status_t)-149)
#define PSA_ERROR_CORRUPTION_DETECTED  ((psa_status_t)-151)
#define PSA_ERROR_DATA_CORRUPT         ((psa_status_t)-152)
#define PSA_ERROR_DATA_INVALID         ((psa_status_t)-153)

#define PSA_KEY_ID_NULL                ((psa_key_id_t)0)
#define PSA_KEY_LIFETIME_VOLATILE      ((psa_key_lifetime_t)0x00000000u)

#define PSA_KEY_TYPE_HMAC              ((psa_key_type_t)0x1100u)
#define PSA_ECC_FAMILY_SECP_R1         ((psa_ecc_family_t)0x12u)
#define PSA_KEY_TYPE_ECC_KEY_PAIR(curve) \
    ((psa_key_type_t)(0x7100u | (psa_key_type_t)(curve)))

#define PSA_ALG_NONE                   ((psa_algorithm_t)0)
#define PSA_ALG_SHA_256                ((psa_algorithm_t)0x02000009u)
#define PSA_ALG_HMAC(hash) \
    ((psa_algorithm_t)(0x03800000u | ((hash) & 0x000000ffu)))
#define PSA_ALG_ECDSA(hash) \
    ((psa_algorithm_t)(0x06000600u | ((hash) & 0x000000ffu)))
#define PSA_ALG_DETERMINISTIC_ECDSA(hash) \
    ((psa_algorithm_t)(0x06000700u | ((hash) & 0x000000ffu)))
#define PSA_ALG_HKDF_EXTRACT(hash) \
    ((psa_algorithm_t)(0x08000400u | ((hash) & 0x000000ffu)))

#define PSA_KEY_USAGE_EXPORT           ((psa_key_usage_t)0x00000001u)
#define PSA_KEY_USAGE_COPY             ((psa_key_usage_t)0x00000002u)
#define PSA_KEY_USAGE_SIGN_MESSAGE     ((psa_key_usage_t)0x00000400u)
#define PSA_KEY_USAGE_VERIFY_MESSAGE   ((psa_key_usage_t)0x00000800u)
#define PSA_KEY_USAGE_SIGN_HASH        ((psa_key_usage_t)0x00001000u)
#define PSA_KEY_USAGE_VERIFY_HASH      ((psa_key_usage_t)0x00002000u)
#define PSA_KEY_USAGE_DERIVE           ((psa_key_usage_t)0x00004000u)

#define PSA_KEY_DERIVATION_INPUT_SECRET ((psa_key_derivation_step_t)0x0101u)
#define PSA_KEY_DERIVATION_INPUT_SALT   ((psa_key_derivation_step_t)0x0202u)

typedef struct {
    psa_key_type_t     type;
    size_t             bits;
    psa_key_lifetime_t lifetime;
    psa_key_usage_t    usage;
    psa_algorithm_t    alg;
    psa_algorithm_t    alg2;   /* the enrollment (second) algorithm */
} psa_key_attributes_t;

#define PSA_KEY_ATTRIBUTES_INIT {0u, 0u, 0u, 0u, 0u, 0u}

static inline psa_key_attributes_t psa_key_attributes_init(void)
{
    const psa_key_attributes_t v = PSA_KEY_ATTRIBUTES_INIT;
    return v;
}
static inline void psa_set_key_type(psa_key_attributes_t *a, psa_key_type_t t) { a->type = t; }
static inline void psa_set_key_bits(psa_key_attributes_t *a, size_t b) { a->bits = b; }
static inline void psa_set_key_usage_flags(psa_key_attributes_t *a, psa_key_usage_t u) { a->usage = u; }
static inline void psa_set_key_algorithm(psa_key_attributes_t *a, psa_algorithm_t g) { a->alg = g; }
static inline void psa_set_key_enrollment_algorithm(psa_key_attributes_t *a, psa_algorithm_t g) { a->alg2 = g; }
static inline psa_key_type_t psa_get_key_type(const psa_key_attributes_t *a) { return a->type; }
static inline size_t psa_get_key_bits(const psa_key_attributes_t *a) { return a->bits; }
static inline psa_key_lifetime_t psa_get_key_lifetime(const psa_key_attributes_t *a) { return a->lifetime; }
static inline psa_key_usage_t psa_get_key_usage_flags(const psa_key_attributes_t *a) { return a->usage; }
static inline psa_algorithm_t psa_get_key_algorithm(const psa_key_attributes_t *a) { return a->alg; }
static inline psa_algorithm_t psa_get_key_enrollment_algorithm(const psa_key_attributes_t *a) { return a->alg2; }

typedef struct {
    psa_algorithm_t alg;
    uint8_t         state;      /* 0 idle, 1 set up, 2 output taken */
    uint8_t         salt_len;
    uint8_t         secret_len;
    uint8_t         salt[64];
    uint8_t         secret[64];
} psa_key_derivation_operation_t;

#define PSA_KEY_DERIVATION_OPERATION_INIT {0u, 0u, 0u, 0u, {0u}, {0u}}

static inline psa_key_derivation_operation_t psa_key_derivation_operation_init(void)
{
    const psa_key_derivation_operation_t v = PSA_KEY_DERIVATION_OPERATION_INIT;
    return v;
}

psa_status_t psa_hash_compute(psa_algorithm_t alg, const uint8_t *input,
                              size_t input_length, uint8_t *hash,
                              size_t hash_size, size_t *hash_length);
psa_status_t psa_import_key(const psa_key_attributes_t *attributes,
                            const uint8_t *data, size_t data_length,
                            psa_key_id_t *key);
psa_status_t psa_mac_compute(psa_key_id_t key, psa_algorithm_t alg,
                             const uint8_t *input, size_t input_length,
                             uint8_t *mac, size_t mac_size, size_t *mac_length);
psa_status_t psa_key_derivation_setup(psa_key_derivation_operation_t *op,
                                      psa_algorithm_t alg);
psa_status_t psa_key_derivation_input_bytes(psa_key_derivation_operation_t *op,
                                            psa_key_derivation_step_t step,
                                            const uint8_t *data,
                                            size_t data_length);
psa_status_t psa_key_derivation_output_key(const psa_key_attributes_t *attributes,
                                           psa_key_derivation_operation_t *op,
                                           psa_key_id_t *key);
psa_status_t psa_key_derivation_abort(psa_key_derivation_operation_t *op);
psa_status_t psa_export_public_key(psa_key_id_t key, uint8_t *data,
                                   size_t data_size, size_t *data_length);
psa_status_t psa_sign_hash(psa_key_id_t key, psa_algorithm_t alg,
                           const uint8_t *hash, size_t hash_length,
                           uint8_t *signature, size_t signature_size,
                           size_t *signature_length);
psa_status_t psa_destroy_key(psa_key_id_t key);
psa_status_t psa_get_key_attributes(psa_key_id_t key,
                                    psa_key_attributes_t *attributes);
psa_status_t psa_crypto_init(void);
psa_status_t psa_generate_random(uint8_t *output, size_t output_size);

/*
 * Host fake controls (psa_fake.c), not PSA.
 *
 * psa_import_key takes a P-256 key pair (its 32-byte private scalar, which
 * must be in [1, n-1]) or an HMAC key; psa_mac_compute is HMAC-SHA256 from
 * src/crypto/sha256.c. The fake signs with RFC 6979 as
 * src/crypto/deviceid_p256.c does, so the soft tier's vectors hold over the
 * PSA provider. It refuses, with PSA_ERROR_NOT_PERMITTED, a P-256 key whose
 * usage holds anything but PSA_KEY_USAGE_SIGN_HASH or that names a second
 * algorithm, an HMAC key with any usage but PSA_KEY_USAGE_SIGN_MESSAGE or any
 * algorithm but HMAC-SHA256, and a sign or MAC under any algorithm but the
 * key's own.
 *
 * The key derivation calls stay only to hold PSA's rule the provider once
 * broke: psa_key_derivation_output_key after a SECRET supplied by
 * psa_key_derivation_input_bytes is PSA_ERROR_NOT_PERMITTED (a key may be
 * drawn only from a secret that was itself a key), so the fake never makes a
 * key from a derivation.
 */
typedef enum {
    PSA_FAKE_HASH_COMPUTE = 0,
    PSA_FAKE_KDF_SETUP,
    PSA_FAKE_KDF_INPUT,
    PSA_FAKE_KDF_OUTPUT_KEY,
    PSA_FAKE_EXPORT_PUBLIC,
    PSA_FAKE_SIGN_HASH,
    PSA_FAKE_DESTROY,
    PSA_FAKE_IMPORT,
    PSA_FAKE_MAC_COMPUTE,
    PSA_FAKE_CALL_COUNT
} psa_fake_call_t;

/* Forgets every key, record, count and armed failure. */
void psa_fake_reset(void);
/* The nth call (1-based) of call from now answers status. */
void psa_fake_fail(psa_fake_call_t call, unsigned nth, psa_status_t status);
/* Calls of call since the last reset. */
unsigned psa_fake_calls(psa_fake_call_t call);
/* Keys alive now; derivation operations set up and not aborted. */
unsigned psa_fake_live_keys(void);
unsigned psa_fake_open_derivations(void);
/* The attributes of each key made since the last reset, in order. */
unsigned psa_fake_made(void);
const psa_key_attributes_t *psa_fake_made_attributes(unsigned i);
psa_key_id_t psa_fake_made_id(unsigned i);
/* Whether key is alive. */
int psa_fake_key_alive(psa_key_id_t key);

#endif /* TFW_TEST_MOCK_PSA_CRYPTO_H */
