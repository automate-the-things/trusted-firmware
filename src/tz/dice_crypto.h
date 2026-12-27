/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE core's crypto provider (#608 slice 1, ADR #15: "Our own SHA-256
 * and P-256 code is not linked into an M33 secure image; TF-M's is").
 *
 * Every hash, MAC and P-256 step the core takes is one of these entry points.
 * The provider holds the two keys: the core hands it the secret a key comes
 * from (the UDS, the CDI) and a label, and from then on names the key by its
 * slot. The MAC step, HMAC-SHA256(secret, label), is inside derive, so the
 * seed a key grows from never leaves the provider; a PSA Crypto provider makes
 * the key by PSA key derivation in the same place.
 *
 * Every entry answers TFW_OK, or any other status for a refusal; the core
 * maps every refusal to TFW_ERR_CRYPTO and clears. Nothing is written to an
 * output unless the entry answers TFW_OK.
 *
 * Providers: tfw_dice_crypto_soft (dice_crypto_soft.c, src/crypto/ on host and
 * on boards without TF-M), and from slice 3 the PSA Crypto one.
 */
#ifndef TFW_TZ_DICE_CRYPTO_H
#define TFW_TZ_DICE_CRYPTO_H

#include <stdint.h>
#include "tfw/status.h"

typedef enum {
    TFW_DICE_KEY_DEVICEID = 0,  /* layer 0's key, signs the alias certificate */
    TFW_DICE_KEY_ALIAS    = 1,  /* layer 1's key, signs what the caller asks */
    TFW_DICE_KEY_COUNT    = 2
} tfw_dice_key_t;

typedef struct tfw_dice_crypto {
    /* SHA-256 of data. */
    tfw_status_t (*sha256)(const uint8_t *data, uint16_t len, uint8_t out[32]);
    /* Makes key from HMAC-SHA256(secret, label) and holds it, replacing the
     * slot's last key. A refusal (no valid P-256 scalar) leaves the slot
     * empty. */
    tfw_status_t (*derive)(tfw_dice_key_t key, const uint8_t secret[32],
                           const uint8_t *label, uint8_t label_len);
    /* The key's public point, X||Y. An empty slot is a refusal. */
    tfw_status_t (*p256_public)(tfw_dice_key_t key, uint8_t pub[64]);
    /* ECDSA P-256 over a 32-byte digest, r||s. An empty slot is a refusal. */
    tfw_status_t (*p256_sign)(tfw_dice_key_t key, const uint8_t digest[32],
                              uint8_t sig[64]);
    /* Forgets both keys. */
    void (*clear)(void);
} tfw_dice_crypto_t;

/* The provider over src/crypto/: sha256.c, deviceid_p256.c (micro-ecc). */
extern const tfw_dice_crypto_t tfw_dice_crypto_soft;

#endif /* TFW_TZ_DICE_CRYPTO_H */
