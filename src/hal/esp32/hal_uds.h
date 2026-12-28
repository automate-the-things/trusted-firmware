/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * What the hmac-p256 tier (crypto_hmac_p256.c) and its provisioning backend
 * (prov_uds.c) share: the draw from the part's noise source, and the lookup of
 * the UDS's eFuse key block. Nothing outside src/hal/esp32/ includes this.
 */
#ifndef TFW_HAL_ESP32_UDS_H
#define TFW_HAL_ESP32_UDS_H

#include <stddef.h>
#include <stdint.h>

#include "esp_efuse.h"
#include "esp_hmac.h"
#include "esp_random.h"
#include "bootloader_random.h"
#include "esp_private/adc_share_hw_ctrl.h"

#include "tfw/status.h"

/* Fills out with len bytes of fresh entropy.
 *
 * THE NOISE SOURCE IS OFF WHEN THE APP RUNS. ESP-IDF v5.5.5's second-stage
 * bootloader calls bootloader_random_disable() unconditionally before it
 * jumps to the app (components/bootloader_support/src/bootloader_utility.c:792),
 * and esp_fill_random() is only true random while a source runs
 * (docs/en/api-reference/system/random.rst:41). So the draw turns the source
 * on itself, for exactly its own length: bootloader_random_enable() starts the
 * SAR ADC noise source, and on the P4 from chip revision 3.0 the TRNG beside
 * it (bootloader_random_esp32p4.c:26 and :69). That function is unsafe while
 * another driver holds the ADC (bootloader_random.h:33), so the ADC1 lock is
 * taken first and a held lock is TFW_ERR_BUSY, not a weaker draw. */
static inline tfw_status_t tfw_esp_random_fill(uint8_t *out, size_t len)
{
    if (adc_lock_try_acquire(ADC_UNIT_1) != ESP_OK) {
        return TFW_ERR_BUSY;
    }
    bootloader_random_enable();
    esp_fill_random(out, len);
    bootloader_random_disable();
    (void)adc_lock_release(ADC_UNIT_1);
    return TFW_OK;
}

/* Finds the UDS's block, the eFuse key block whose purpose is HMAC_UP. Returns
 * 1 and sets *block, or 0 on a part with no such key. */
static inline int tfw_esp_uds_find(esp_efuse_block_t *block)
{
    return esp_efuse_find_purpose(ESP_EFUSE_KEY_PURPOSE_HMAC_UP, block) ? 1 : 0;
}

/* The HMAC peripheral's id for the key in eFuse key block `block`. */
static inline hmac_key_id_t tfw_esp_uds_key_id(esp_efuse_block_t block)
{
    return (hmac_key_id_t)(block - EFUSE_BLK_KEY0);
}

#endif /* TFW_HAL_ESP32_UDS_H */
