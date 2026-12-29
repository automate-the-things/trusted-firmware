/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The tamper-event record the M7 sends the A55 before it acts (docs/
 * hsm-self-defence/architecture.md section 3, "The notice to the A55"):
 * version 1 of the contract, TFW_HSM_NOTICE_LEN bytes, little-endian.
 *
 *   0   magic "TAMP"         12  sequence, u64
 *   4   version, u16 = 1     20  reserved, u32 = 0
 *   6   length, u16 = 28     24  CRC-32 over bytes 0 to 23
 *   8   event code, u16
 *   10  source, u8 = 1 (the M7)
 *   11  flags, u8 = 0
 *
 * It is a notice only: no key signs it, and the CRC finds a torn record, not a
 * forged one. So it can cause the A55 to quarantine itself and nothing more.
 */
#ifndef TFW_CORE_HSM_NOTICE_H
#define TFW_CORE_HSM_NOTICE_H

#include <stdint.h>

#define TFW_HSM_NOTICE_LEN 28u

/* The contract's event codes the M7 sends. It never sends 0x0002 or 0x0003,
 * zeroisation started and done: the wipe tells the A55 nothing of itself. */
#define TFW_HSM_NOTICE_TAMPER_ASSERTED   0x0001u
#define TFW_HSM_NOTICE_SHUTDOWN_IMMINENT 0x0004u

/* The sender's state, all zero at reset. */
typedef struct {
    uint64_t seq;   /* the last number sent; the first is 1 */
    uint16_t code;  /* the last code sent */
} tfw_hsm_notice_t;

/* Send `code` under the next sequence number, through tfw_hsm_port_notice.
 * The port's answer is ignored and nothing is waited for: a notice never holds
 * up or changes a response. */
void tfw_hsm_notice_send(tfw_hsm_notice_t *n, uint16_t code);

#endif
