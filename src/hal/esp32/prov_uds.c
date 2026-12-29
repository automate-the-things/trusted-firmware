/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The ESP32's half of eFuse-UDS provisioning (src/caps/provision_uds.h):
 * the hmac-p256 tier's UDS is an eFuse key block with purpose HMAC_UP, the
 * block the bootloader's layer 0 (boot/hal/esp32/boot_l0.c) and the app's
 * DeviceID (crypto_hmac_p256.c) both find by that purpose. Linked only into
 * a PROVISION=1 image of the tier (mk/arch/esp32.mk ARCH_PROV_SRCS_hmac-p256).
 * docs/esp32-p4/architecture.md section 2.4.
 */

#include "esp_efuse.h"
#include "esp_hmac.h"
#include "esp_log.h"

#include "caps/provision_uds.h"
#include "hal_uds.h"

static const char *TAG = "tfw-prov";

/* Software can neither read nor rewrite the key in block. */
static int is_protected(esp_efuse_block_t block)
{
    return esp_efuse_get_key_dis_read(block) && esp_efuse_get_key_dis_write(block);
}

int tfw_prov_uds_present(void)
{
    esp_efuse_block_t block;

    return tfw_esp_uds_find(&block);
}

tfw_status_t tfw_prov_uds_random(uint8_t uds[32])
{
    return tfw_esp_random_fill(uds, 32u);
}

tfw_status_t tfw_prov_uds_burn(const uint8_t uds[32])
{
    esp_efuse_block_t block = esp_efuse_find_unused_key_block();
    esp_efuse_block_t found;
    esp_err_t         err;

    if (block == EFUSE_BLK_KEY_MAX) {
        ESP_LOGE(TAG, "prov: no unused eFuse key block for the UDS");
        return TFW_ERR_NO_SLOT;
    }
    /* esp_efuse_write_key sets the purpose, read protection for HMAC_UP and
     * write protection of the key and its purpose in one batch
     * (components/efuse/src/efuse_controller/keys/with_key_purposes/
     * esp_efuse_api_key.c:270). */
    err = esp_efuse_write_key(block, ESP_EFUSE_KEY_PURPOSE_HMAC_UP, uds, 32u);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "prov: eFuse BLOCK%d burn failed: %s", (int)block, esp_err_to_name(err));
        return TFW_ERR_CRYPTO;
    }
    /* The burn is only done when the part says so: the block is the one
     * layer 0 will find, and software can neither read nor rewrite it. */
    if (!tfw_esp_uds_find(&found) || found != block || !is_protected(block)) {
        ESP_LOGE(TAG, "prov: eFuse BLOCK%d is not a protected HMAC_UP key after the burn", (int)block);
        return TFW_ERR_CRYPTO;
    }
    ESP_LOGI(TAG, "prov: UDS burned into eFuse BLOCK%d, read- and write-protected", (int)block);
    return TFW_OK;
}

tfw_status_t tfw_prov_uds_hmac(const uint8_t *msg, size_t len, uint8_t out[32])
{
    esp_efuse_block_t block;

    /* A burn that failed part way can leave the purpose set and a protection
     * bit clear. The host reads the point back after a failed burn, so a key
     * that is not a protected one gives none. */
    if (!tfw_esp_uds_find(&block) || !is_protected(block)) {
        return TFW_ERR_CRYPTO;
    }
    if (esp_hmac_calculate(tfw_esp_uds_key_id(block), msg, len, out) != ESP_OK) {
        return TFW_ERR_CRYPTO;
    }
    return TFW_OK;
}
