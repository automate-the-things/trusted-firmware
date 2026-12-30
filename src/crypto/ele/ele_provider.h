/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Crypto provider over the i.MX 95 EdgeLock Enclave (ELE) MU.
 *
 * The eleven tfw_crypto_* functions in provider.c talk to the enclave
 * through ele_mu.c on the channel TFW_IMX95_ELE_MU_BASE. The keys are one
 * volatile P-256 key and one volatile 256-bit HMAC key, tfw_crypto_hmac's
 * slot 0, both generated at init; no persistent key is ever asked for. Every
 * enclave error fails the call closed.
 *
 * The image key is the image's own slot (boot/verify/p256_key_slot.c), and
 * its pin is pubkey_hash of the platform block (tfw/boot.h, read through
 * tfw_hal_nvm_read). An erased slot, a block that does not parse or a hash
 * that is not the pin is TFW_ERR_CRYPTO, and the enclave is sent nothing.
 * A host test links its own slot and its own tfw_hal_nvm_read.
 *
 * This header is the seam a host test uses to reach the model enclave
 * without changing the board value: init_on() takes the MU base, and the
 * DMA buffers are exposed so the test can map them into the model.
 */
#ifndef TFW_CRYPTO_ELE_PROVIDER_H
#define TFW_CRYPTO_ELE_PROVIDER_H

#include <stdint.h>

#include "tfw/status.h"

/* The provider's own volatile key store: its id and nonce. */
#define TFW_ELE_PROVIDER_STORE_ID    0x54465701u
#define TFW_ELE_PROVIDER_STORE_NONCE 0x54465702u
/* Key group the generated keys are placed in. */
#define TFW_ELE_PROVIDER_KEY_GROUP   7u

/* Buffers the enclave reads and writes by DMA. */
struct tfw_ele_provider_dma {
    uint8_t pub[64];    /* public key written by key generate */
    uint8_t key[64];    /* public key written by the export */
    uint8_t digest[32]; /* digest to sign or verify */
    uint8_t sig[64];    /* signature out of sign, into verify */
    uint8_t peer[64];   /* operator or image public key for verify */
    uint8_t rnd[255];   /* random bytes */
    uint8_t mac[32];    /* MAC out of hmac */
};

/* Forget any state (sending nothing), then bring the provider up on the
 * MU at `mu`. A zero base is refused with TFW_ERR_UNSUPPORTED and nothing
 * is sent. Any enclave error gives TFW_ERR_CRYPTO, and so does the reply to
 * an earlier request that is still owed (tfw_ele_call): then nothing is sent
 * and the buffers below are left as they are. */
tfw_status_t tfw_ele_provider_init_on(uintptr_t mu);

/* The provider's DMA buffers. */
struct tfw_ele_provider_dma *tfw_ele_provider_dma(void);

/* The enclave address of a provider buffer, or of the message a caller hands
 * tfw_crypto_hmac, which is not copied: for now the M7's own address.
 * How the enclave sees M7 TCM is to be confirmed against IMX95RM in slice 4,
 * with the MU base, before the provider talks to a real enclave. */
uint32_t tfw_ele_provider_addr(const void *p);

#endif /* TFW_CRYPTO_ELE_PROVIDER_H */
