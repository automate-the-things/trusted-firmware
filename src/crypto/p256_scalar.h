/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The range check on a P-256 private scalar, for every file that maps a seed
 * to one: deviceid_p256.c and the DICE partition's PSA provider
 * (src/tz/tfm/dice_crypto_psa.c). Header only, so the partition, which links
 * no src/crypto/ source, can include it.
 *
 * The zero test reads all 32 bytes whatever they hold. The compare with n
 * stops at the first byte that differs, so its time tells how many leading
 * bytes of the value equal n's: none, for all but one value in 256.
 */
#ifndef TFW_CRYPTO_P256_SCALAR_H
#define TFW_CRYPTO_P256_SCALAR_H

#include <stdint.h>

/* The order n of the P-256 base point, big-endian (SEC 2, section 2.4.2). */
static const uint8_t tfw_p256_n[32] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xBC, 0xE6, 0xFA, 0xAD, 0xA7, 0x17, 0x9E, 0x84,
    0xF3, 0xB9, 0xCA, 0xC2, 0xFC, 0x63, 0x25, 0x51
};

/* v < n, for a big-endian 32-byte v. */
static inline int tfw_p256_below_n(const uint8_t v[32])
{
    uint8_t i;

    for (i = 0u; i < 32u; i++) {
        if (v[i] != tfw_p256_n[i]) {
            return v[i] < tfw_p256_n[i];
        }
    }
    return 0;
}

/* 0 < v < n: v is a private key as it stands. */
static inline int tfw_p256_is_scalar(const uint8_t v[32])
{
    uint8_t acc = 0u;
    uint8_t i;

    for (i = 0u; i < 32u; i++) {
        acc = (uint8_t)(acc | v[i]);
    }
    return acc != 0u && tfw_p256_below_n(v);
}

#endif /* TFW_CRYPTO_P256_SCALAR_H */
