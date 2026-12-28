/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The one writer of the platform block on an ESP32, and when it runs: a
 * PROVISION=1 image of the hmac-p256 tier binds the operator key baked into
 * tfw_plat to this part's UDS (src/caps/provision_uds.c), at every start and
 * right after PROV_GENKEY. Linked beside prov_uds.c by ARCH_PROV_SRCS_hmac-p256
 * (mk/arch/esp32.mk) and by nothing else, so no production image can write a
 * tag. docs/esp32-p4/architecture.md section 2.5.
 */

#include "esp_log.h"

#include "tfw/boot.h"
#include "caps/provision_uds.h"
#include "hal_esp32.h"

static const char *TAG = "tfw-prov";

tfw_status_t tfw_prov_uds_store_block(const uint8_t block[TFW_BOOT_EE_BLOCK_LEN])
{
    tfw_status_t st = tfw_esp_part_write(TFW_ESP_PART_PLATFORM, TFW_BOOT_EE_BASE, block,
                                         TFW_BOOT_EE_BLOCK_LEN);

    if (st == TFW_OK) {
        ESP_LOGI(TAG, "prov: operator key bound to this part's UDS");
    }
    return st;
}

/* The strong definition of hal_sys.c's empty one; tfw_prov_uds_store_block, which
 * provision_uds.c needs, is what brings this object into the link. A failure is logged and the
 * image serves on: the operator check refuses an unbound key, and the next
 * start tries again. */
void tfw_esp_prov_start(void)
{
    tfw_status_t st = tfw_prov_uds_bind_operator();

    if (st != TFW_OK) {
        ESP_LOGE(TAG, "prov: operator key not bound: status %u", (unsigned)st);
    }
}
