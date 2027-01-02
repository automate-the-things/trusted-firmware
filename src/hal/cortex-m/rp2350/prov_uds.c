/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The RP2350's half of UDS provisioning (src/caps/provision_uds.h): the UDS is
 * the OTP page TFW_RP_OTP_UDS_PAGE, which tfw-boot reads
 * (boot/hal/cortex-m/rp2350/boot_otp.c). The write cannot be undone; its order
 * and its states are in boot/hal/cortex-m/rp2350/rp_otp_prov.h.
 *
 * The part has no HMAC engine that holds a key, so Secure code reads the page
 * for the length of one HMAC. The Non-secure and bootloader states cannot.
 *
 * No image links this file: the board's BOARD_HAL_OPTIONAL leaves it out.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "caps/provision_uds.h"
#include "core/secure_zero.h"
#include "crypto/sha256.h"
#include "prov_uds.h"
#include "rp_otp.h"
#include "rp_otp_prov.h"
#include "rp_trng.h"
#include "tfw/config.h"

#define UDS_WORDS (TFW_RP_OTP_UDS_LEN / 4u)

int tfw_prov_uds_present(void)
{
    rp_otp_prov_state_t state = rp_otp_prov_state();

    return state == RP_OTP_PROV_UNLOCKED || state == RP_OTP_PROV_LOCKED;
}

/* TFW_ERR_NO_SLOT, before anything is drawn, when the page could not take it. */
tfw_status_t tfw_prov_uds_random(uint8_t uds[32])
{
    uint32_t     words[UDS_WORDS];
    tfw_status_t st;

    if (rp_otp_prov_state() != RP_OTP_PROV_BLANK) {
        return TFW_ERR_NO_SLOT;
    }
    st = rp_trng_draw(words, UDS_WORDS);
    if (st == TFW_OK) {
        memcpy(uds, words, sizeof words);
    }
    tfw_secure_zero(words, sizeof words);
    return st;
}

tfw_status_t tfw_prov_uds_burn(const uint8_t uds[32])
{
    uint32_t     words[UDS_WORDS]; /* the boot ROM takes words */
    tfw_status_t st;

    memcpy(words, uds, sizeof words);
    st = rp_otp_prov_write(words);
    tfw_secure_zero(words, sizeof words);
    if (st == TFW_ERR_BAD_STATE) {
        return TFW_ERR_NO_SLOT;
    }
    return st == TFW_OK ? TFW_OK : TFW_ERR_CRYPTO;
}

tfw_status_t tfw_prov_uds_hmac(const uint8_t *msg, size_t len, uint8_t out[32])
{
    uint8_t      uds[TFW_RP_OTP_UDS_LEN];
    tfw_status_t st;

    /* A page whose last lock is missing gives no point: the next start
     * finishes it first. */
    if (len > UINT16_MAX || rp_otp_prov_state() != RP_OTP_PROV_LOCKED) {
        return TFW_ERR_CRYPTO;
    }
    st = rp_otp_read_uds(TFW_RP_OTP_UDS_PAGE, uds);
    if (st == TFW_OK) {
        tfw_hmac_sha256(uds, (uint8_t)sizeof uds, msg, (uint16_t)len, out);
    }
    tfw_secure_zero(uds, sizeof uds);
    return st == TFW_OK ? TFW_OK : TFW_ERR_CRYPTO;
}

tfw_status_t tfw_rp_prov_finish(void)
{
    return rp_otp_prov_finish();
}
