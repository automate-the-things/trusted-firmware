/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE core's crypto provider.
 *
 * Every hash, MAC and P-256 step the core takes is one of these entry points.
 * The provider holds the two keys: the core hands it the secret a key comes
 * from (the UDS, the CDI) and a label, and from then on names the key by its
 * slot. The step from the secret to the key is inside derive, so the seed a
 * key grows from never leaves the provider.
 *
 * Every entry answers TFW_OK, or any other status for a refusal; the core
 * maps every refusal to TFW_ERR_CRYPTO and clears. Nothing is written to an
 * output unless the entry answers TFW_OK.
 *
 * Providers, and what links each:
 *   tfw_dice_crypto_soft  dice_crypto_soft.c, over src/crypto/. The one
 *                         dice_service.c names. The host tests; no board
 *                         image links it.
 *   tfw_dice_crypto_psa   tfm/dice_crypto_psa.c, over PSA Crypto. The TF-M
 *                         partition (tfm/CMakeLists.txt), so the secure image
 *                         carries TF-M's SHA-256 and P-256 and not ours; the
 *                         host tests over a PSA fake.
 *   tfw_dice_crypto_els   src/crypto/mcxn94x/dice_crypto_els.c, over the
 *                         MCXN947's EdgeLock ELS, which derives each key in
 *                         its own key slots, so its keys are not the other
 *                         two's. The host tests over an ELS fake; no board
 *                         image links it.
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
