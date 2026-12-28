/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * HSS/LMS signature verification, RFC 8554: hash calls and comparisons over
 * public data. The algorithm and section numbers below are the RFC's.
 *
 * The hash is the image's tfw_crypto_sha256, which takes one contiguous input,
 * so every input but a chain's is built in `work`.
 */
#include <string.h>
#include "hsslms.h"
#include "tfw/crypto.h"

#define N            TFW_SHA256_LEN
#define LEVELS_MAX   8u

/* The type codes (sections 4.1 and 5.1). A height is five per code. */
#define OTS_N32_W8   4u
#define LMS_M32_H5   5u
#define LMS_M32_H25  9u

/* LMOTS_SHA256_N32_W8: a chain per byte of the digest and of its checksum. */
#define CHAINS       34u
#define CHAIN_END    255u

/* An LMS public key: u32 type, u32 LM-OTS type, I, the root (section 5.3). */
#define KEY_OTS      4u
#define KEY_I        8u
#define KEY_ROOT     24u
#define KEY_LEN      56u

/* An LMS signature: u32 q, the LM-OTS signature (u32 type, C, a value per
 * chain), u32 type, then a node per level of the tree (section 5.4). */
#define SIG_OTS      4u
#define SIG_C        8u
#define SIG_Y        (SIG_C + N)
#define SIG_TYPE     (SIG_Y + CHAINS * N)
#define SIG_PATH     (SIG_TYPE + 4u)

/* What every hash input starts with: I, a u32 and a u16 (section 7.1). */
#define AT_U32       16u
#define AT_U16       20u
#define AT_DATA      22u
#define D_PBLC       0x8080u
#define D_MESG       0x8181u
#define D_LEAF       0x8282u
#define D_INTR       0x8383u

/* The longest input built here, the LM-OTS public key's. */
static uint8_t work[AT_DATA + CHAINS * N];

_Static_assert(sizeof work == AT_DATA + N + TFW_HSSLMS_MSG_MAX,
               "TFW_HSSLMS_MSG_MAX is what the working buffer holds behind C");
_Static_assert(TFW_HSSLMS_PUB_LEN == 4u + KEY_LEN, "the HSS public key");

static uint32_t get32(const uint8_t *at)
{
    return ((uint32_t)at[0] << 24) | ((uint32_t)at[1] << 16) |
           ((uint32_t)at[2] << 8) | at[3];
}

static void put16(uint8_t *at, uint16_t v)
{
    at[0] = (uint8_t)(v >> 8);
    at[1] = (uint8_t)v;
}

/* The start of the next input; `work` holds I already. */
static void work_head(uint32_t number, uint16_t domain)
{
    put16(&work[AT_U32], (uint16_t)(number >> 16));
    put16(&work[AT_U32 + 2u], (uint16_t)number);
    put16(&work[AT_U16], domain);
}

/* The height of the key's tree, or 0 for a set that is not read. */
static uint8_t key_height(const uint8_t *key)
{
    uint32_t type = get32(key);

    if (type < LMS_M32_H5 || type > LMS_M32_H25 || get32(&key[KEY_OTS]) != OTS_N32_W8) {
        return 0u;
    }
    return (uint8_t)((type - LMS_M32_H5 + 1u) * 5u);
}

/* Algorithm 4b: the LM-OTS public key the signature gives for the message.
 * `work` holds I on entry, and the message is not in it. */
static tfw_status_t ots_candidate(uint32_t q, const uint8_t *msg, uint16_t msg_len,
                                  const uint8_t *sig, uint8_t out[N])
{
    uint8_t  digits[CHAINS];
    uint8_t  link[AT_DATA + 1u + N];
    uint16_t sum = 0u;
    uint16_t i;
    uint16_t j;

    work_head(q, D_MESG);
    memcpy(&work[AT_DATA], &sig[SIG_C], N);
    memcpy(&work[AT_DATA + N], msg, msg_len);
    if (tfw_crypto_sha256(work, (uint16_t)(AT_DATA + N + msg_len), digits) != TFW_OK) {
        return TFW_ERR_CRYPTO;
    }
    for (i = 0u; i < N; i++) {
        sum = (uint16_t)(sum + CHAIN_END - digits[i]);
    }
    put16(&digits[N], sum);

    memcpy(link, work, AT_U16);
    for (i = 0u; i < CHAINS; i++) {
        uint8_t *value = &work[AT_DATA + i * N];

        memcpy(value, &sig[SIG_Y + i * N], N);
        put16(&link[AT_U16], i);
        for (j = digits[i]; j < CHAIN_END; j++) {
            link[AT_DATA] = (uint8_t)j;
            memcpy(&link[AT_DATA + 1u], value, N);
            if (tfw_crypto_sha256(link, sizeof link, value) != TFW_OK) {
                return TFW_ERR_CRYPTO;
            }
        }
    }
    work_head(q, D_PBLC);
    return tfw_crypto_sha256(work, sizeof work, out);
}

/* Algorithm 6, on a signature whose length is the height's. */
static tfw_status_t lms_verify(const uint8_t *key, uint8_t height,
                               const uint8_t *msg, uint16_t msg_len, const uint8_t *sig)
{
    uint8_t        node[N];
    const uint8_t *path = &sig[SIG_PATH];
    uint32_t       number = get32(sig);

    /* No hash covers the two type codes. */
    if (memcmp(&sig[SIG_OTS], &key[KEY_OTS], 4u) != 0 ||
        memcmp(&sig[SIG_TYPE], key, 4u) != 0 || (number >> height) != 0u) {
        return TFW_ERR_CRYPTO;
    }
    memcpy(work, &key[KEY_I], AT_U32);
    if (ots_candidate(number, msg, msg_len, sig, node) != TFW_OK) {
        return TFW_ERR_CRYPTO;
    }

    number += (uint32_t)1u << height;
    work_head(number, D_LEAF);
    memcpy(&work[AT_DATA], node, N);
    if (tfw_crypto_sha256(work, AT_DATA + N, node) != TFW_OK) {
        return TFW_ERR_CRYPTO;
    }
    for (; number > 1u; number >>= 1, path += N) {
        uint16_t own = (number & 1u) != 0u ? N : 0u; /* an odd node is the right one */

        work_head(number >> 1, D_INTR);
        memcpy(&work[AT_DATA + own], node, N);
        memcpy(&work[AT_DATA + N - own], path, N);
        if (tfw_crypto_sha256(work, AT_DATA + 2u * N, node) != TFW_OK) {
            return TFW_ERR_CRYPTO;
        }
    }
    return memcmp(node, &key[KEY_ROOT], N) == 0 ? TFW_OK : TFW_ERR_CRYPTO;
}

tfw_status_t tfw_hsslms_verify(const uint8_t *pub, uint16_t pub_len,
                               const uint8_t *msg, uint16_t msg_len,
                               const uint8_t *sig, uint16_t sig_len)
{
    const uint8_t *key;
    uint32_t       levels;

    if (pub == 0 || msg == 0 || sig == 0 || pub_len != TFW_HSSLMS_PUB_LEN) {
        return TFW_ERR_CRYPTO;
    }
    levels = get32(pub);
    if (levels == 0u || levels > LEVELS_MAX || msg_len > TFW_HSSLMS_MSG_MAX) {
        return TFW_ERR_UNSUPPORTED;
    }
    /* The signature starts with the number of signed public keys in it. */
    if (sig_len < 4u || get32(sig) != levels - 1u) {
        return TFW_ERR_CRYPTO;
    }
    key = &pub[4];
    sig += 4;
    sig_len = (uint16_t)(sig_len - 4u);

    /* Each level but the last signs the next one's public key, which follows
     * the signature; the last signs the message (section 6.3). */
    for (;; levels--) {
        uint8_t        height = key_height(key);
        uint16_t       len = (uint16_t)(SIG_PATH + height * N);
        const uint8_t *next;

        if (height == 0u) {
            return TFW_ERR_UNSUPPORTED;
        }
        if (levels == 1u) {
            return sig_len == len ? lms_verify(key, height, msg, msg_len, sig)
                                  : TFW_ERR_CRYPTO;
        }
        if (sig_len < len + KEY_LEN) {
            return TFW_ERR_CRYPTO;
        }
        next = &sig[len];
        if (lms_verify(key, height, next, KEY_LEN, sig) != TFW_OK) {
            return TFW_ERR_CRYPTO;
        }
        key = next;
        sig = &next[KEY_LEN];
        sig_len = (uint16_t)(sig_len - len - KEY_LEN);
    }
}
