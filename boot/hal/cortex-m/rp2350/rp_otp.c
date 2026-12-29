/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* The device secret's OTP page on the RP2350: see rp_otp.h. The sections and
 * errata named here are [RP-DS] release 8's. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "core/secure_zero.h"
#include "rp_otp.h"
#include "rp2350/soc_regs.h"

typedef int (*rp_otp_access_fn)(uint8_t *buf, uint32_t buf_len, uint32_t row_and_flags);

/* The state of the page these 64 raw rows are. */
static rp_otp_page_state_t classify(const uint32_t rows[TFW_RP_OTP_PAGE_ROWS])
{
    uint32_t i, any = 0u, spare = 0u, wrong = 0u;

    for (i = 0u; i < TFW_RP_OTP_PAGE_ROWS; i++) {
        any |= rows[i];
    }
    if (any == 0u) {
        return RP_OTP_PAGE_BLANK;
    }
    for (i = 0u; i < TFW_RP_OTP_UDS_ROWS; i++) {
        const uint32_t *row = &rows[i];

        wrong |= tfw_rp_otp_is_ecc(row[0]) ? 0u : 1u;
        wrong |= row[TFW_RP_OTP_COMPLEMENT_OFFSET] ^ tfw_rp_otp_complement(row[0]);
        spare |= row[TFW_RP_OTP_UDS_ROWS];
        spare |= row[TFW_RP_OTP_COMPLEMENT_OFFSET + TFW_RP_OTP_UDS_ROWS];
    }
    return (wrong | spare) == 0u ? RP_OTP_PAGE_PROVISIONED : RP_OTP_PAGE_REFUSED;
}

rp_otp_page_state_t rp_otp_page_state(uint32_t page)
{
    uint32_t            rows[TFW_RP_OTP_PAGE_ROWS];
    rp_otp_access_fn    otp_access = (rp_otp_access_fn)tfw_rp_rom_func(TFW_RP_ROM_OTP_ACCESS);
    rp_otp_page_state_t state      = RP_OTP_PAGE_REFUSED;

    if (otp_access != NULL &&
        otp_access((uint8_t *)rows, sizeof rows, tfw_rp_otp_page_row(page)) == 0) {
        state = classify(rows);
    }
    /* A refused page can hold most of a UDS, and a read that failed the rows
     * before the one it stopped at. */
    tfw_secure_zero(rows, sizeof rows);
    return state;
}

tfw_status_t rp_otp_read_uds(uint32_t page, uint8_t uds[TFW_RP_OTP_UDS_LEN])
{
    uint32_t i;

    if (rp_otp_page_state(page) != RP_OTP_PAGE_PROVISIONED) {
        memset(uds, 0, TFW_RP_OTP_UDS_LEN);
        return TFW_ERR_NOT_PROVISIONED;
    }
    /* The guarded ECC alias is the read §13.1.1 gives a Secure caller. It takes
     * a bus fault on a row it cannot correct, and with an invalid row the chip
     * stops until it is rebooted (RP2350-E17): only a page whose rows are all
     * known to be ECC is read this way. */
    for (i = 0u; i < TFW_RP_OTP_UDS_ROWS; i += 2u) {
        uint32_t pair = TFW_RP_OTP_ECC_GUARDED(tfw_rp_otp_uds_row(page, i));

        memcpy(&uds[2u * i], &pair, sizeof pair);
    }
    return TFW_OK;
}

void rp_otp_lock_page(uint32_t page)
{
    TFW_RP_OTP_SW_LOCK(page) = TFW_RP_OTP_SW_LOCK_CLOSED;
}
