/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* The tamper-event record (hsm_notice.h). */
#include "crc32.h"
#include "hsm_notice.h"
#include "hsm_port.h"

#define OFF_CODE 8u
#define OFF_SEQ  12u
#define OFF_CRC  24u

static void put_le(uint8_t *p, uint64_t v, uint8_t n)
{
    for (uint8_t i = 0u; i < n; i++) {
        p[i] = (uint8_t)(v >> (8u * i));
    }
}

void tfw_hsm_notice_send(tfw_hsm_notice_t *n, uint16_t code)
{
    /* Magic, version 1, the length, and the source; the rest is filled in or
     * stays zero. */
    uint8_t rec[TFW_HSM_NOTICE_LEN] = {
        0x54u, 0x41u, 0x4Du, 0x50u, 0x01u, 0x00u, TFW_HSM_NOTICE_LEN, 0x00u,
        0x00u, 0x00u, 0x01u,
    };

    n->seq++;
    n->code = code;
    put_le(&rec[OFF_CODE], code, 2u);
    put_le(&rec[OFF_SEQ], n->seq, 8u);
    put_le(&rec[OFF_CRC], tfw_crc32(0u, rec, OFF_CRC), 4u);
    (void)tfw_hsm_port_notice(rec, sizeof rec);
}
