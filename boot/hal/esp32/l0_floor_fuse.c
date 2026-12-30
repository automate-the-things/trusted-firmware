/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The fuse-backed floor of l0_floor.h on ESP-IDF: the eFuse secure version,
 * read only. Layer 0 and the application (src/hal/esp32/hal_ota.c) both link
 * it, so l0_floor.c holds an image against one read of the fuse. Nothing here
 * burns it. Empty unless TFW_L0_FUSE_FLOOR=1.
 */
#include "l0_floor.h"

#if TFW_L0_FUSE_FLOOR
#include "esp_efuse.h"

tfw_status_t tfw_l0_fuse_floor_read(uint32_t *out)
{
    *out = esp_efuse_read_secure_version();
    return TFW_OK;
}
#endif
