/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * A model of the RP2350's OTP block for the host tests, after [RP-DS] release
 * 8 (docs/reference/README.md); otp_model.c cites the section of each rule.
 * It holds the 4096 rows, the page locks, the four read aliases and the boot
 * ROM's otp_access, which it answers for tfw_rp_rom_func in place of
 * rp_rom_lookup.c.
 *
 * Its constants are its own and not rp_otp_calc.h's, so that a wrong one there
 * disagrees with the model instead of moving it.
 *
 * Not modelled: entering an access key, the RMA flag, the SBPI programming
 * registers and the critical flags. A store to a read alias is a bus fault on
 * the part; the model sees it only when the value differs from the one the
 * alias reads. rp_otp_reg answers NULL for a register it does not hold.
 */
#ifndef RP_OTP_MODEL_H
#define RP_OTP_MODEL_H

#include <stdint.h>

/* The security state of the code that makes the next accesses. */
typedef enum { RP_OTP_SECURE, RP_OTP_NONSECURE } rp_otp_state_t;

/* What otp_access answers (§5.4.3 table 466). */
#define RP_OTP_OK                       0
#define RP_OTP_NOT_PERMITTED            (-4)
#define RP_OTP_INVALID_ARG              (-5)
#define RP_OTP_BAD_ALIGNMENT            (-11)
#define RP_OTP_UNSUPPORTED_MODIFICATION (-18)

/* A part as the factory ships it, powered, reset and running Secure code. */
void rp_otp_blank(void);

/* A reset of the OTP block, with power back if it was cut. */
void rp_otp_reset(void);

void rp_otp_run_as(rp_otp_state_t state);

/* The register or read alias at addr, for the test's tfw_cm_model_reg. The
 * access takes effect at the next call into the model. */
volatile uint32_t *rp_otp_reg(uint32_t addr);

/* The bus faults since rp_otp_blank. The host has no fault to take: a read
 * that faults hands over all ones and the caller runs on. */
uint32_t rp_otp_faults(void);

/* A row's 24 bits as they are in the array, past every lock. */
uint32_t rp_otp_row(uint32_t row);

/* Flips these bits of a row as it is read, until the next rp_otp_blank: the
 * array is unchanged (E16). A mask of 0 ends it. */
void rp_otp_disturb(uint32_t row, uint32_t mask);

/* Cuts the power when n more bits have been programmed; 0 never does. The
 * host code runs on, but nothing it does reaches the array until
 * rp_otp_reset. */
void rp_otp_cut_after(uint32_t n);
int  rp_otp_powered(void);

#endif /* RP_OTP_MODEL_H */
