/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * DICE layer 0 on the RP2350: the UDS in one OTP page, the HMAC in software.
 *
 * tfw_boot_cdi_init copies the UDS to RAM and closes the page until the next
 * reset, before tfw-boot parses a byte from the link or looks at the
 * application. From there the copy is the only one either security state can
 * reach, and it goes with tfw_boot_cdi_device_seed, the last call boot_main.c
 * makes on this file before the hand-over.
 *
 * No image links this file.
 */
#include <stdint.h>
#include <string.h>

#include "boot_cdi.h"
#include "tfw/boot.h"
#include "tfw/config.h"
#include "tfw/types.h"
#include "sha256.h"
#include "core/secure_zero.h"
#include "deviceid_p256.h"
#include "rp_otp.h"

_Static_assert(TFW_RP_OTP_PAGE_IS_FREE(TFW_RP_OTP_UDS_PAGE),
               "the UDS page is one the part and its boot ROM leave to the user");

static uint8_t      uds[TFW_RP_OTP_UDS_LEN];
static tfw_status_t uds_status = TFW_ERR_NOT_PROVISIONED;

static void uds_scrub(void)
{
    tfw_secure_zero(uds, sizeof uds);
    uds_status = TFW_ERR_NOT_PROVISIONED;
}

/* TFW_OK without an identity as well: such a part boots and cannot attest. The
 * lock follows the read whatever the read answered. */
tfw_status_t tfw_boot_cdi_init(void)
{
    uds_status = rp_otp_read_uds(TFW_RP_OTP_UDS_PAGE, uds);
    rp_otp_lock_page(TFW_RP_OTP_UDS_PAGE);
    return TFW_OK;
}

uint8_t tfw_boot_cdi_tier(void)
{
    return (uint8_t)TFW_CRYPTO_TRUSTZONE;
}

/* HMAC(UDS, msg), or zero and no copy of the UDS. */
static tfw_status_t uds_hmac(const uint8_t *msg, uint8_t msg_len, uint8_t out[32])
{
    if (uds_status != TFW_OK) {
        memset(out, 0, 32u);
        uds_scrub();
        return TFW_ERR_NOT_PROVISIONED;
    }
    tfw_hmac_sha256(uds, (uint8_t)sizeof uds, msg, msg_len, out);
    return TFW_OK;
}

tfw_status_t tfw_boot_cdi_derive(const uint8_t measurement[TFW_BOOT_MEASURE_LEN],
                               uint8_t cdi[TFW_BOOT_MEASURE_LEN])
{
    return uds_hmac(measurement, TFW_BOOT_MEASURE_LEN, cdi);
}

tfw_status_t tfw_boot_cdi_device_seed(uint8_t seed[TFW_BOOT_SEED_LEN])
{
    tfw_status_t st = uds_hmac((const uint8_t *)TFW_DEVICEID_LABEL, TFW_DEVICEID_LABEL_LEN, seed);

    uds_scrub();
    return st;
}

/* No counter of its own: the floor is in the platform block (boot_cdi.h). */
tfw_status_t tfw_boot_floor_read(uint32_t *out)
{
    (void)out;
    return TFW_ERR_UNSUPPORTED;
}

tfw_status_t tfw_boot_floor_write(uint32_t value)
{
    (void)value;
    return TFW_ERR_UNSUPPORTED;
}
