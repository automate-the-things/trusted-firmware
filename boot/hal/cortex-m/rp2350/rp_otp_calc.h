/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The arithmetic and constants every OTP path of the RP2350 shares: the rows
 * of a page, the UDS and its complement, the lock word of a page and the boot
 * ROM's otp_access flags. Header-only and free of registers, so a host test
 * can pin it (test/test_boot_rp2350_otp_calc.c); the registers are in
 * src/hal/cortex-m/rp2350/soc_regs.h.
 *
 * Checked against [RP-DS] release 8 (docs/reference/README.md); the section
 * beside each group is that release's.
 */
#ifndef TFW_RP_OTP_CALC_H
#define TFW_RP_OTP_CALC_H

#include <stdint.h>

#include "rp_flash.h"

/* ---- 4096 rows of 24 bits, in 64 pages of 64 (§13.1, §13.5) */
#define TFW_RP_OTP_PAGE_ROWS 64u
#define TFW_RP_OTP_ROW_MASK  0x00FFFFFFu

static inline uint32_t tfw_rp_otp_page_row(uint32_t page)
{
    return page * TFW_RP_OTP_PAGE_ROWS;
}

/* ---- The UDS on its page: 32 bytes in 16 ECC rows from the page's first,
 * and from its row 32 the complement of each whole raw row, ECC bits included
 * (§13.8.2). The two are 32 rows apart, so no even-aligned pair of rows holds
 * one of each: a guarded ECC read checks both rows of its pair
 * (RP2350-E17). */
#define TFW_RP_OTP_UDS_ROWS          16u
#define TFW_RP_OTP_COMPLEMENT_OFFSET 32u

static inline uint32_t tfw_rp_otp_uds_row(uint32_t page, uint32_t i)
{
    return tfw_rp_otp_page_row(page) + i;
}

static inline uint32_t tfw_rp_otp_complement_row(uint32_t page, uint32_t i)
{
    return tfw_rp_otp_page_row(page) + TFW_RP_OTP_COMPLEMENT_OFFSET + i;
}

static inline uint32_t tfw_rp_otp_complement(uint32_t raw)
{
    return ~raw & TFW_RP_OTP_ROW_MASK;
}

/* ---- A page's lock word: two raw rows from 0xf80 + 2 * page, each one byte
 * in three copies read by majority vote (§13.5.3, §13.10). LOCK0 has the
 * access keys, which this port leaves 0; LOCK1 has the three lock states,
 * each a two-bit thermometer code (§13.5.1) that programming only advances. */
static inline uint32_t tfw_rp_otp_lock0_row(uint32_t page)
{
    return 0xF80u + 2u * page;
}

static inline uint32_t tfw_rp_otp_lock1_row(uint32_t page)
{
    return tfw_rp_otp_lock0_row(page) + 1u;
}

static inline uint32_t tfw_rp_otp_lock_row_value(uint32_t lock_byte)
{
    return lock_byte * 0x010101u;
}

#define TFW_RP_OTP_READ_ONLY    1u
#define TFW_RP_OTP_INACCESSIBLE 3u
#define TFW_RP_OTP_LOCK_S(state)  ((uint32_t)(state))        /* bits 1:0 */
#define TFW_RP_OTP_LOCK_NS(state) ((uint32_t)(state) << 2)   /* bits 3:2 */
#define TFW_RP_OTP_LOCK_BL(state) ((uint32_t)(state) << 4)   /* bits 5:4 */

/* LOCK1 of a page that holds a secret, in the order it is programmed: closed
 * to Non-secure code and to the bootloader before the secret is written, then
 * read-only to Secure code as well. Each value has every bit of the last. */
#define TFW_RP_OTP_LOCK_NS_BL_CLOSED \
    (TFW_RP_OTP_LOCK_NS(TFW_RP_OTP_INACCESSIBLE) | \
     TFW_RP_OTP_LOCK_BL(TFW_RP_OTP_INACCESSIBLE))
#define TFW_RP_OTP_LOCK_FINAL \
    (TFW_RP_OTP_LOCK_NS_BL_CLOSED | TFW_RP_OTP_LOCK_S(TFW_RP_OTP_READ_ONLY))

/* ---- SW_LOCKn (§13.9 table 1452): SEC and NSEC at LOCK1's own bits. This
 * value closes the page to both states until the OTP block is next reset. */
#define TFW_RP_OTP_SW_LOCK_CLOSED \
    (TFW_RP_OTP_LOCK_S(TFW_RP_OTP_INACCESSIBLE) | \
     TFW_RP_OTP_LOCK_NS(TFW_RP_OTP_INACCESSIBLE))

/* ---- The boot ROM's otp_access(buf, buf_len, row_and_flags) (§5.4.8.21): the
 * row in the low 16 bits. An ECC value is 2 bytes in the buffer, a raw one 4. */
#define TFW_RP_ROM_OTP_ACCESS  TFW_RP_ROM_CODE('O', 'A')
#define TFW_RP_OTP_IS_WRITE    0x00010000u
#define TFW_RP_OTP_IS_ECC      0x00020000u

#endif /* TFW_RP_OTP_CALC_H */
