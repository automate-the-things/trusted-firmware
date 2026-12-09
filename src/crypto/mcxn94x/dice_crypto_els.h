/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The MCXN947 EdgeLock DICE provider (row #426, docs/plans/426.md slice 4,
 * seams 1 and 2): struct tfw_dice_crypto over the ELS driver
 * (src/hal/cortex-m/mcxn94x/els.h). The DICE core never sees an ELS key
 * slot: the slots are this provider's and the driver's alone.
 *
 * derive(key, secret, label): ELS HKDF (RFC 5869) from the device key slot
 * into the key's slot, as a key-generation source, then deterministic P-256
 * KEYGEN in that slot, which turns it into the private key and returns the
 * public key. The provider keeps that public key: ELS has no separate
 * public-key export (plan Q1), so p256_public returns the kept copy.
 *
 * The derivation data. HKDF takes exactly 32 bytes of derivation data
 * (TFW_ELS_HKDF_DATA_LEN); the core passes a 32-byte secret and a label.
 * This provider uses
 *
 *     data = SHA-256(secret || label)
 *
 * as the 32 bytes (a crypto design choice the owner may change: see the
 * PR's "For the owner"). The key is therefore bound to the device key, the
 * secret and the label; the secret alone never enters ELS.
 *
 * p256_sign signs only the 32-byte digest the core built (ADR #15). clear
 * deletes both key slots and zeroes the kept public keys. Every refusal of
 * derive or p256_sign is TFW_ERR_CRYPTO and leaves both key slots deleted.
 *
 * sha256 is src/crypto/sha256.c: the slice 1 EdgeLock section cites no hash
 * engine this provider can use.
 */
#ifndef TFW_DICE_CRYPTO_ELS_H
#define TFW_DICE_CRYPTO_ELS_H

#include "../../tz/dice_crypto.h"

extern const tfw_dice_crypto_t tfw_dice_crypto_els;

#endif /* TFW_DICE_CRYPTO_ELS_H */
