/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The OTP page that holds the device secret (UDS) on the RP2350: its state,
 * the read and the lock. The page's layout is in rp_otp_calc.h.
 *
 * No function here writes an OTP row. The lock is a register, and lasts until
 * the OTP block is next reset.
 */
#ifndef TFW_BOOT_RP2350_OTP_H
#define TFW_BOOT_RP2350_OTP_H

#include <stdint.h>

#include "tfw/status.h"
#include "rp_otp_calc.h"

/* All 64 rows decide the state. BLANK is the zero of an unwritten row in every
 * one of them. PROVISIONED is 16 rows whose ECC holds, the 16 whole-row
 * complements of them and the other 32 rows blank. REFUSED is anything else:
 * a write that a power loss tore, a single wrong bit, or a page that could not
 * be read. */
typedef enum {
    RP_OTP_PAGE_BLANK,
    RP_OTP_PAGE_PROVISIONED,
    RP_OTP_PAGE_REFUSED
} rp_otp_page_state_t;

/* Reads the page through the boot ROM, which answers an error where a guarded
 * read alias takes a bus fault, so no page can stop the caller. */
rp_otp_page_state_t rp_otp_page_state(uint32_t page);

/* The UDS of a provisioned page. TFW_ERR_NOT_PROVISIONED, with uds zero, for a
 * page in either other state. */
tfw_status_t rp_otp_read_uds(uint32_t page, uint8_t uds[TFW_RP_OTP_UDS_LEN]);

/* Closes the page to both security states, the caller's included. */
void rp_otp_lock_page(uint32_t page);

#endif /* TFW_BOOT_RP2350_OTP_H */
