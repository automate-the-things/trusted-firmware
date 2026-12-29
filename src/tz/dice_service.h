/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The secure-world DICE service: the DeviceID key, the alias key and the alias
 * certificate behind four non-secure-callable entry points.
 *
 * The service holds no secret itself. The core (dice_core.c) keeps the public
 * state, the UEID, the firmware hash and the certificate tier. At init it
 * passes its caller's pointers to the UDS and the CDI on to the provider's
 * derive (dice_crypto.h) and copies neither; clearing them is the caller's.
 * The provider holds the seeds or keys made from them, and no entry point
 * returns one. Every caller buffer is checked against the caller's size before
 * anything is written; a refusal leaves the buffer untouched.
 */
#ifndef TFW_TZ_DICE_SERVICE_H
#define TFW_TZ_DICE_SERVICE_H

#include <stdint.h>
#include <stddef.h>
#include "tfw/status.h"
#include "tfw/types.h"
/* TFW_NSC, TFW_NS_CHECK and TFW_NS_CHECK_READ: CMSE under -mcmse, plain on host. */
#include "../hal/cortex-m/cm_nsc.h"
/* The lengths, the alias label and tfw_dice_inputs_t are the core's. */
#include "dice_core.h"

/* Secure-only (not NSC). TFW_ERR_RANGE on a NULL input. */
tfw_status_t tfw_dice_service_init(const tfw_dice_inputs_t *in);
/* Secure-only. Zeroes every secret; later calls answer TFW_ERR_NOT_PROVISIONED. */
void tfw_dice_service_clear(void);

/* The non-secure API. Each answers TFW_ERR_RANGE for a NULL or short buffer
 * or a wrong digest length, TFW_ERR_NOT_PROVISIONED before init, and writes
 * nothing unless it answers TFW_OK. */
TFW_NSC tfw_status_t tfw_dice_deviceid_pub(uint8_t *out, uint32_t cap);
TFW_NSC tfw_status_t tfw_dice_alias_pub(uint8_t *out, uint32_t cap);
/* One page of the alias certificate. A struct because an NSC entry point
 * takes at most four register arguments (cmse_nonsecure_entry refuses
 * stack-passed ones). The caller fills nonce, off, out and cap; on TFW_OK the
 * service has written bytes [off, off+got) to out and set total (the full
 * length) and got (<= min(cap, TFW_DICE_PAGE_MAX)). Past the end is
 * TFW_ERR_RANGE. */
typedef struct {
    uint8_t   nonce[TFW_DICE_NONCE_LEN];
    uint32_t  off;
    uint8_t  *out;
    uint32_t  cap;
    uint32_t  total;
    uint32_t  got;
} tfw_dice_cert_page_t;

TFW_NSC tfw_status_t tfw_dice_alias_cert(tfw_dice_cert_page_t *page);
TFW_NSC tfw_status_t tfw_dice_alias_sign(const uint8_t *digest, uint32_t dlen,
                                         uint8_t *sig, uint32_t cap);

#endif
