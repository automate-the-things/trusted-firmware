/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* The write of the device secret's OTP page on the RP2350: see rp_otp_prov.h.
 * The sections named here are [RP-DS] release 8's. */
#include <stddef.h>
#include <stdint.h>

#include "core/secure_zero.h"
#include "rp_otp.h"
#include "rp_otp_prov.h"
#include "rp_trng.h"
#include "rp2350/soc_regs.h"
#include "tfw/config.h"

#define PAGE TFW_RP_OTP_UDS_PAGE

_Static_assert(TFW_RP_OTP_PAGE_IS_FREE(PAGE),
               "the device secret's OTP page is one the part or its boot ROM uses");

#define UDS_WORDS (TFW_RP_OTP_UDS_LEN / 4u)

typedef int (*rp_otp_access_fn)(uint8_t *buf, uint32_t buf_len, uint32_t row_and_flags);

/* The bit the last lock adds to the first, in the three copies. */
#define LAST_LOCK_BITS \
    tfw_rp_otp_lock_row_value(TFW_RP_OTP_LOCK_FINAL ^ TFW_RP_OTP_LOCK_NS_BL_CLOSED)

/* Programs all three copies of LOCK1 and reads them back. A write only sets
 * bits, so a lock word a power loss tore is completed by the same write. */
static tfw_status_t write_lock(rp_otp_access_fn otp_access, uint32_t lock)
{
    uint32_t want = tfw_rp_otp_lock_row_value(lock), row = want;

    if (otp_access((uint8_t *)&row, sizeof row,
                   tfw_rp_otp_lock1_row(PAGE) | TFW_RP_OTP_IS_WRITE) != 0 ||
        otp_access((uint8_t *)&row, sizeof row, tfw_rp_otp_lock1_row(PAGE)) != 0) {
        return TFW_ERR_INTERNAL;
    }
    return row == want ? TFW_OK : TFW_ERR_INTERNAL;
}

/* The last lock of a whole page. Its row works from the next reset (§13.5.1);
 * once it is proven, the register makes the page read-only now. */
static tfw_status_t finish_lock(rp_otp_access_fn otp_access)
{
    tfw_status_t st = write_lock(otp_access, TFW_RP_OTP_LOCK_FINAL);

    if (st == TFW_OK) {
        TFW_RP_OTP_SW_LOCK(PAGE) = TFW_RP_OTP_LOCK_S(TFW_RP_OTP_READ_ONLY);
    }
    return st;
}

/* The raw row otp_access makes of the secret's 16-bit value i: a blank row is
 * never written inverted (§13.6.1). */
static uint32_t uds_row(const uint32_t uds[UDS_WORDS], uint32_t i)
{
    return tfw_rp_otp_ecc((uint16_t)(uds[i / 2u] >> (16u * (i % 2u))));
}

/* Writes the 16 rows and their 16 complements, and compares the whole page. */
static tfw_status_t write_secret(rp_otp_access_fn otp_access, uint32_t uds[UDS_WORDS])
{
    uint32_t rows[TFW_RP_OTP_PAGE_ROWS] = { 0u };
    uint32_t i, wrong = 0u;

    for (i = 0u; i < TFW_RP_OTP_UDS_ROWS; i++) {
        rows[i] = tfw_rp_otp_complement(uds_row(uds, i));
    }
    if (otp_access((uint8_t *)uds, TFW_RP_OTP_UDS_LEN,
                   tfw_rp_otp_uds_row(PAGE, 0u) | TFW_RP_OTP_IS_WRITE | TFW_RP_OTP_IS_ECC) != 0 ||
        otp_access((uint8_t *)rows, TFW_RP_OTP_UDS_ROWS * sizeof rows[0],
                   tfw_rp_otp_complement_row(PAGE, 0u) | TFW_RP_OTP_IS_WRITE) != 0 ||
        otp_access((uint8_t *)rows, sizeof rows, tfw_rp_otp_page_row(PAGE)) != 0) {
        wrong = 1u;
    }
    for (i = 0u; i < TFW_RP_OTP_UDS_ROWS; i++) {
        const uint32_t *row = &rows[i];

        wrong |= row[0] ^ uds_row(uds, i);
        wrong |= row[TFW_RP_OTP_COMPLEMENT_OFFSET] ^ tfw_rp_otp_complement(uds_row(uds, i));
        wrong |= row[TFW_RP_OTP_UDS_ROWS];
        wrong |= row[TFW_RP_OTP_COMPLEMENT_OFFSET + TFW_RP_OTP_UDS_ROWS];
    }
    tfw_secure_zero(rows, sizeof rows);
    return wrong == 0u ? TFW_OK : TFW_ERR_INTERNAL;
}

/* A blank page: the order is the one rp_otp_prov.h gives. */
static tfw_status_t write_page(rp_otp_access_fn otp_access, uint32_t uds[UDS_WORDS])
{
    tfw_status_t st;

    /* The lock word closes the page from the next reset (§13.5.1), so a power
     * loss after this leaves nothing to read; the register closes it to
     * Non-secure code now. Neither stops this write, which meets the Secure
     * state's lock. */
    st = write_lock(otp_access, TFW_RP_OTP_LOCK_NS_BL_CLOSED);
    TFW_RP_OTP_SW_LOCK(PAGE) = TFW_RP_OTP_LOCK_NS(TFW_RP_OTP_INACCESSIBLE);
    if (st == TFW_OK) {
        st = write_secret(otp_access, uds);
        if (st == TFW_OK) {
            st = finish_lock(otp_access);
        } else if (rp_otp_page_state(PAGE) != RP_OTP_PAGE_BLANK) {
            /* Torn, or not readable: never used. A page every row of which
             * reads zero is left for the next run, which reads back the whole
             * of what it writes. */
            (void)write_lock(otp_access, TFW_RP_OTP_LOCK_FINAL);
            rp_otp_lock_page(PAGE);
        }
    }
    return st;
}

static rp_otp_access_fn rom_otp_access(void)
{
    return (rp_otp_access_fn)tfw_rp_rom_func(TFW_RP_ROM_OTP_ACCESS);
}

/* The rows are judged as they are, not by the vote of their copies. */
static rp_otp_prov_state_t judge(rp_otp_access_fn otp_access)
{
    rp_otp_page_state_t state = rp_otp_page_state(PAGE);
    uint32_t            lock[2]; /* LOCK0, LOCK1 */
    uint32_t            missing;

    if (state == RP_OTP_PAGE_REFUSED ||
        otp_access((uint8_t *)lock, sizeof lock, tfw_rp_otp_lock0_row(PAGE)) != 0 ||
        lock[0] != 0u) {
        return RP_OTP_PROV_REFUSED;
    }
    if (state == RP_OTP_PAGE_BLANK) {
        /* Any copy's bit outside the first lock would fail that write. */
        return (lock[1] & ~tfw_rp_otp_lock_row_value(TFW_RP_OTP_LOCK_NS_BL_CLOSED)) == 0u
                   ? RP_OTP_PROV_BLANK
                   : RP_OTP_PROV_REFUSED;
    }
    /* Whole, so the first lock had read back in every copy. A power loss can
     * have taken the last one. Two of its three copies are enough (§13.5.1),
     * and after the reset the part takes no third. */
    missing = lock[1] ^ tfw_rp_otp_lock_row_value(TFW_RP_OTP_LOCK_FINAL);
    if ((missing & ~LAST_LOCK_BITS) != 0u) {
        return RP_OTP_PROV_REFUSED;
    }
    return (missing & (missing - 1u)) == 0u ? RP_OTP_PROV_LOCKED : RP_OTP_PROV_UNLOCKED;
}

rp_otp_prov_state_t rp_otp_prov_state(void)
{
    rp_otp_access_fn otp_access = rom_otp_access();

    return otp_access == NULL ? RP_OTP_PROV_REFUSED : judge(otp_access);
}

tfw_status_t rp_otp_prov_write(uint32_t uds[TFW_RP_OTP_UDS_LEN / 4u])
{
    return rp_otp_prov_state() == RP_OTP_PROV_BLANK ? write_page(rom_otp_access(), uds)
                                                    : TFW_ERR_BAD_STATE;
}

tfw_status_t rp_otp_prov_finish(void)
{
    switch (rp_otp_prov_state()) {
    case RP_OTP_PROV_BLANK:
    case RP_OTP_PROV_LOCKED:
        return TFW_OK;
    case RP_OTP_PROV_UNLOCKED:
        return finish_lock(rom_otp_access());
    default:
        return TFW_ERR_BAD_STATE;
    }
}

tfw_status_t rp_otp_provision(void)
{
    rp_otp_access_fn otp_access = rom_otp_access();
    uint32_t         uds[UDS_WORDS];
    tfw_status_t     st;

    if (otp_access == NULL) {
        return TFW_ERR_UNSUPPORTED;
    }
    switch (judge(otp_access)) {
    case RP_OTP_PROV_BLANK:
        st = rp_trng_draw(uds, UDS_WORDS);
        if (st == TFW_OK) {
            st = write_page(otp_access, uds);
        }
        tfw_secure_zero(uds, sizeof uds);
        return st;
    case RP_OTP_PROV_UNLOCKED:
        return finish_lock(otp_access);
    case RP_OTP_PROV_LOCKED:
        return TFW_ERR_PROTECTED_REGION;
    default:
        return TFW_ERR_BAD_STATE;
    }
}
