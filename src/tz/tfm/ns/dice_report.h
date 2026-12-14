/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The non-secure application's DICE report (#608 slice 3): what our NS app
 * on TF-M asks the DICE partition through src/tz/tz_s_client.c, written as
 * lines a host checks (test/integration/cortex-m/qemu_tfm_test.sh, then
 * xkms/cmd/tfw-dice-check against go-xkms's dice verifier):
 *
 *   tfw-ns: dice nonce <64 hex>
 *   tfw-ns: dice deviceid-pub <128 hex>      X||Y
 *   tfw-ns: dice alias-pub <128 hex>         X||Y
 *   tfw-ns: dice alias-cert <hex>            the DER, every page in order
 *   tfw-ns: dice ok
 *
 * or, at the first call that fails, "tfw-ns: dice FAIL <what> <status>" and
 * nothing after it. Lines end in CRLF.
 */
#ifndef TFW_TZ_TFM_NS_DICE_REPORT_H
#define TFW_TZ_TFM_NS_DICE_REPORT_H

#include <stddef.h>
#include <stdint.h>

/* The nonce the report asks the alias certificate for: fixed, so a run is
 * reproducible; the host reads it from the nonce line. 32 bytes. */
#define TFW_NS_DICE_NONCE "tfw-ns-608-alias-cert-nonce-0001"

/* The page the NS side reads the certificate in, under the partition's
 * 255-byte page. */
#define TFW_NS_DICE_PAGE 128u

/* The longest certificate the report takes: past it is a FAIL. */
#define TFW_NS_DICE_CERT_MAX 2048u

/* put writes s (NUL-terminated, a fragment of a line or a whole one). */
typedef void (*tfw_ns_put_fn)(const char *s, void *ctx);

/* Writes the report through put; 0 when it ends in "ok", -1 at a FAIL. */
int tfw_ns_dice_report(tfw_ns_put_fn put, void *ctx);

#endif
