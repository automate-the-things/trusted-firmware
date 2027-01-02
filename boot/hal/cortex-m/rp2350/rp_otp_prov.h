/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The one write of the device secret (UDS) into its OTP page on the RP2350,
 * the board's TFW_RP_OTP_UDS_PAGE. It cannot be undone, and no image links it.
 *
 * Call it before tfw_boot_cdi_init() closes the page: a closed page is refused.
 */
#ifndef TFW_BOOT_RP2350_OTP_PROV_H
#define TFW_BOOT_RP2350_OTP_PROV_H

#include "tfw/status.h"

/*
 * Draws 32 bytes from the part's generator, closes the page to the Non-secure
 * and bootloader states, writes the secret and its complement, reads them back
 * and makes the page read-only to the Secure state. The page's lock word works
 * from the next reset; the live lock holds the Non-secure and Secure states to
 * the same until then. The secret does not leave the function.
 *
 * After a power loss at any point the page is blank, whole or refused, and in
 * the last two cases closed to the Non-secure and bootloader states. The next
 * run writes a blank page, and finishes the lock of a whole one.
 *
 *   TFW_OK                    written, or the lock of a whole page finished
 *   TFW_ERR_PROTECTED_REGION  already written and locked
 *   TFW_ERR_BAD_STATE         the page or its lock word holds something else,
 *                             or could not be read; never written
 *   TFW_ERR_UNSUPPORTED       the boot ROM has no otp_access
 *   TFW_ERR_CRYPTO, TFW_ERR_TIMEOUT
 *                             the generator failed (rp_trng.h); nothing written
 *   TFW_ERR_INTERNAL          a write failed or did not read back. A page that
 *                             then reads blank can be written by another run.
 *                             One that is not whole, or cannot be read, is
 *                             locked and closed to every state until the
 *                             reset, and refused after it
 */
tfw_status_t rp_otp_provision(void);

#endif /* TFW_BOOT_RP2350_OTP_PROV_H */
