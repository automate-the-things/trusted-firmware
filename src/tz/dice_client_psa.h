/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The non-secure client of the DICE partition (#608 slice 5): the identity
 * backend of a board whose secure world is TF-M. It answers the three wire
 * commands ATTEST (0x60), ATTEST_CERT (0x63) and ATTEST_CSR (0x64) with the
 * bytes src/caps/attest.c, alias.c and csr.c answer them with, but every
 * DeviceID- and alias-key operation is a psa_call to the partition
 * (include/tfw/dice_psa.h); the non-secure side holds no key.
 *
 * The firmware links these as tfw_attest_cmd, tfw_alias_cmd and tfw_csr_cmd
 * (mk/firmware.mk, TFM_NS=1, by renaming at compile time, so commands.def
 * and the C carry no conditional); a host test links them under their own
 * names beside the soft builders the core uses.
 */
#ifndef TFW_DICE_CLIENT_PSA_H
#define TFW_DICE_CLIENT_PSA_H

#include "tfw/status.h"
#include "tfw/types.h"
#include "../core/reader.h"
#include "../core/writer.h"

/* The tier this backend reports in CAPS: the key sits in TrustZone-M's
 * secure state under TF-M (owner question 323). */
tfw_crypto_tier_t tfw_dice_client_tier(void);

/* ATTEST: [nonce:16] -> page 0, or [page:1] of the last evidence;
 * reply [page:1][len:1 = 164][bytes <= 48]. */
tfw_status_t tfw_dice_client_attest_cmd(tfw_reader_t *r, tfw_writer_t *w);
/* ATTEST_CERT: [nonce:32] -> page 0, or [page:1] of the last certificate;
 * reply [page:1][total:2][bytes <= 60]. */
tfw_status_t tfw_dice_client_cert_cmd(tfw_reader_t *r, tfw_writer_t *w);
/* ATTEST_CSR: [nonce:32] -> the DeviceID key's r||s, 64 bytes. */
tfw_status_t tfw_dice_client_csr_cmd(tfw_reader_t *r, tfw_writer_t *w);

/* Forgets the last evidence and certificate nonce (a test's setUp). */
void tfw_dice_client_reset(void);

#endif /* TFW_DICE_CLIENT_PSA_H */
