/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * An application that does nothing and reports no evidence. Linked into a
 * version-3 image, its "app" layer is 32 zero bytes in the alias certificate
 * (docs/manifest-device-layers/adr-claims-layout.md); `make
 * integration-test-boot-4` reads that from a running image.
 */
#include "tfw/app.h"

TFW_APP_STATIC_CHECK(0u, TFW_APP_OTA_NONE);

const tfw_app_descriptor_t tfw_app_descriptor TFW_PROGMEM = {
    .magic = TFW_APP_MAGIC, .abi = TFW_APP_ABI, .ota_slots = TFW_APP_OTA_NONE,
    .version_major = 1u, .required_caps = 0u, .name = "no-evidence",
};

tfw_status_t tfw_app_init(void)         { return TFW_OK; }
void tfw_app_run(tfw_ms_t now_ms)       { (void)now_ms; }
void tfw_app_shutdown(void)             {}
void tfw_app_before_update(void)        {}
tfw_status_t tfw_app_after_update(void) { return TFW_OK; }

tfw_status_t tfw_app_evidence(uint8_t out[TFW_APP_EVIDENCE_LEN])
{
    (void)out;
    return TFW_ERR_UNSUPPORTED;
}
