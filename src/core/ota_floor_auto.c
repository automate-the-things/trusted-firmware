/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* The rollback floor of an image that can run under either tfw-boot (issues
 * #130 and #618): read from where tfw-boot keeps it, which is the boot's tier,
 * never the application's CRYPTO or its own probe. tfw-boot enforces the
 * element's boot counter when it booted on the element and the platform
 * block's floor when it booted soft, and it says which in the handoff's tier
 * byte (include/tfw/boot.h, offset 5). An element-tier boot that found no
 * element hands off TFW_CRYPTO_NONE, and it enforces the block's floor too
 * (tfw_boot_floor_load, boot/boot_store.c). A probe that failed transiently
 * here must not report the EEPROM copy, which can be stale (ota_floor.h),
 * while the counter is the floor in force.
 *
 * mk/firmware.mk compiles ota_floor_atecc.c and ota_floor_eeprom.c with
 * tfw_otactl_floor renamed to tfw_otactl_floor_element and _soft. An element
 * boot whose counter cannot be read fails with that read's TFW_ERR_CRYPTO; a
 * tier this image has no floor for is TFW_ERR_CRYPTO too: the floor in force
 * cannot be named, so none is reported. No handoff from tfw-boot (the stock
 * bootloader, say) is TFW_ERR_BAD_STATE: no boot chain is running, so there
 * is no floor in force to name. The application reads
 * the floor and never writes it; tfw-boot owns both stores. */
#include "tfw/crypto.h"
#include "handoff.h"
#include "ota_floor.h"

tfw_status_t tfw_otactl_floor_element(const tfw_boot_platform_t *p, uint32_t *out);
tfw_status_t tfw_otactl_floor_soft(const tfw_boot_platform_t *p, uint32_t *out);

tfw_status_t tfw_otactl_floor(const tfw_boot_platform_t *p, uint32_t *out)
{
    const uint8_t *boot_tier = tfw_boot_handoff_tier();

    if (!boot_tier) {
        return TFW_ERR_BAD_STATE;
    }
    if (*boot_tier == (uint8_t)TFW_CRYPTO_SECURE_ELEMENT) {
        return tfw_otactl_floor_element(p, out);
    }
    if (*boot_tier == (uint8_t)TFW_CRYPTO_SOFTWARE
        || *boot_tier == (uint8_t)TFW_CRYPTO_NONE) {
        return tfw_otactl_floor_soft(p, out);
    }
    return TFW_ERR_CRYPTO;
}
