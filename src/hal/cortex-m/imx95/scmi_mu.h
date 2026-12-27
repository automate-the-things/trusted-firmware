/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The SCMI transport from the i.MX 95 M7 to the System Manager: a shared
 * memory channel (Arm DEN0056E, section 5.1, Shared memory based transport) whose
 * doorbell is a general-purpose interrupt of a Messaging Unit. Polled, with a
 * bounded wait: the completion interrupt is never asked for, and nothing
 * sleeps.
 *
 * Which MU, which doorbell bit and which shared memory are the M7 agent's is
 * the System Manager configuration's (trusted-imx95's), and no document this
 * project holds gives them (docs/multi-arch/imx95-design.md question 21). So
 * the channel is the caller's data, and this file names no instance.
 */
#ifndef TFW_CM_IMX95_SCMI_MU_H
#define TFW_CM_IMX95_SCMI_MU_H

#include <stdint.h>

#include "scmi.h"

/* The shared memory area's layout (DEN0056E, section 5.1.2, Table 25):
 * channel_status bit 0 channel free, bit 1 channel error; channel_flags bit 0
 * the completion interrupt (Table 26); length is the header's 4 bytes plus the payload. */
#define TFW_SCMI_SHM_STATUS  0x04u
#define TFW_SCMI_SHM_CRC     0x0Cu   /* imx-sm's impCrc, a reserved word in SMT */
#define TFW_SCMI_SHM_FLAGS   0x10u
#define TFW_SCMI_SHM_LENGTH  0x14u
#define TFW_SCMI_SHM_HEADER  0x18u
#define TFW_SCMI_SHM_PAYLOAD 0x1Cu
#define TFW_SCMI_SHM_FREE    0x1u
#define TFW_SCMI_SHM_ERROR   0x2u

/* The MU's general-purpose control register (GCR), at 0x114 (IMX95RM Rev. 7,
 * section 55.7.1.1, p. 2757). Its low four bits are the requests for the
 * other side's four general-purpose interrupts: setting bit n raises the other
 * side's interrupt n, and the bit falls back to 0 only once the other side has
 * taken that interrupt, which is how this side learns it was accepted. So a
 * bit must read 0 before it is set again; the bits above are reserved
 * (section 55.7.1.13, pp. 2773-2774). Linux v6.12,
 * drivers/mailbox/imx-mailbox.c, agrees, as the secondary source:
 * "fsl,imx95-mu" takes imx_mu_cfg_imx8ulp, an IMX_MU_V2 whose control
 * registers are { 0x8, 0x110, 0x114, 0x120, 0x128 }, the third the GCR, with
 * IMX_MU_xCR_GIRn(type, n) BIT(n) on V2. */
#define TFW_IMX95_MU_GCR 0x114u
/* The general-purpose interrupts these MUs have (section 55.7.1.3, p. 2759). */
#define TFW_IMX95_MU_GIRS 4u

/* How many times the channel's status is read before the wait gives up, while
 * the channel is busy before a send and after it. A count, not a time: no
 * clock is assumed. */
#define TFW_IMX95_SCMI_POLLS 100000u

struct tfw_scmi_chan {
    uintptr_t mu;        /* the MU's base */
    uintptr_t shm;       /* the shared memory area's base */
    uint32_t  shm_len;   /* its length in bytes */
    uint32_t  doorbell;  /* the GCR bit, below TFW_IMX95_MU_GIRS */
    uint32_t  token;     /* the next token */
    uint32_t  crc;       /* 1: the channel checks CRC-32 (imx-sm check=crc32) */
};

/* The next token, ten bits, wrapping. */
uint32_t tfw_scmi_token(struct tfw_scmi_chan *c);

/* Send `cmd`, wait for the platform's reply, and copy it to `rsp`. Returns
 * tfw_scmi_check's result, or TFW_SCMI_E_TIMEOUT when the channel is busy past
 * TFW_IMX95_SCMI_POLLS before or after the send, TFW_SCMI_E_TOO_LONG when a
 * message either way is longer than the channel or than `rsp`, TFW_SCMI_E_SHORT
 * when the reply has no header, and TFW_SCMI_E_CHANNEL when the platform set
 * channel error. A channel shorter than its header, or the payload room past
 * its last whole word, counts as too long. With nothing written, it returns
 * TFW_SCMI_E_CHANNEL when the doorbell is not one of the MU's four, and
 * TFW_SCMI_E_TIMEOUT when this doorbell's earlier request is still not taken
 * after TFW_IMX95_SCMI_POLLS reads of the GCR. */
int32_t tfw_scmi_xfer(const struct tfw_scmi_chan *c, const struct tfw_scmi_msg *cmd,
                      struct tfw_scmi_msg *rsp);

/* CRC-32 (IEEE 802.3, reflected, polynomial 0xEDB88320, initial and final
 * value all ones) over `n` bytes, as `seed` continues it: pass 0 to start.
 * With c->crc set, tfw_scmi_xfer writes it over the header and payload to
 * TFW_SCMI_SHM_CRC and checks the response's the same way, else
 * TFW_SCMI_E_CRC. It is the SM's own: imx-sm rel_imx_sm_2026q3
 * components/crc/sm_crc.c CRC_Crc32, which sm/rpc/smt/rpc_smt.c computes over
 * the header and payload, `length` bytes. Host tests pin imx-sm's vectors
 * (test_imx95_console_pins.c); a bench exchange is still unrecorded. */
uint32_t tfw_scmi_crc32(uint32_t seed, const uint8_t *p, uint32_t n);

#endif /* TFW_CM_IMX95_SCMI_MU_H */
