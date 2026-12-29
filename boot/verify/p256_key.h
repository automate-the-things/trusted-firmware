/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The P-256 image key the bootloader carries, X || Y, big-endian, and the one
 * way a verifier reads it.
 *
 * The slot is p256_key_slot.c's: erased flash until the key is patched in. The
 * ESP32 build links a generated file in its place with the key already there,
 * because its bootloader is RSA-signed and cannot be patched after the build
 * (mk/arch/esp32-targets.mk). A host test may link its own.
 */
#ifndef TFW_BOOT_P256_KEY_H
#define TFW_BOOT_P256_KEY_H

#include <stdint.h>

#include "tfw/progmem.h"
#include "tfw/status.h"

extern const uint8_t tfw_boot_p256_key[64] TFW_PROGMEM;

/* Copies the key out of flash. No key provisioned, every byte 0xFF, is
 * TFW_ERR_CRYPTO and never a pass: the refusal does not depend on how a curve
 * library treats a point that is off the curve. */
static inline tfw_status_t tfw_boot_p256_key_load(uint8_t out[64])
{
    uint8_t erased = 0xFFu;
    uint8_t i;

    for (i = 0u; i < 64u; i++) {
        out[i]  = (uint8_t)tfw_pgm_far_u8(tfw_boot_p256_key, &tfw_boot_p256_key[i]);
        erased &= out[i];
    }
    return erased == 0xFFu ? TFW_ERR_CRYPTO : TFW_OK;
}

#endif /* TFW_BOOT_P256_KEY_H */
