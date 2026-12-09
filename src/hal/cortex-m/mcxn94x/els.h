/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The MCXN947 EdgeLock Secure subsystem (ELS) driver (row #426,
 * docs/plans/426.md slice 3): bring-up, one command at a time with a
 * bounded wait, key derivation into a slot, deterministic P-256 key
 * generation in a slot (whose output is the public key: ELS has no separate
 * public-key export), ECDSA signing of a digest, and slot deletion. Register
 * access goes through TFW_CM_REG (els_regs.h), so the host test runs it
 * against a register model (test/unit/test_mcxn94x_els.c).
 *
 * Failure leaves no key behind: a command that creates or uses a key and
 * times out or sets an error bit is followed by a KDELETE of that slot, and
 * its output buffer is zeroed. A private key never leaves ELS.
 */
#ifndef TFW_MCXN_ELS_H
#define TFW_MCXN_ELS_H

#include <stddef.h>
#include <stdint.h>

#include "tfw/status.h"

/* Twenty key slots (Types.h 50). */
#define TFW_ELS_SLOTS            20u

/* Operand sizes. */
#define TFW_ELS_CKDF_DATA_LEN    12u  /* Kdf.h 64 */
#define TFW_ELS_HKDF_DATA_LEN    32u  /* Kdf.h 70 */
#define TFW_ELS_P256_PUB_LEN     64u  /* Ecc.h 151 */
#define TFW_ELS_P256_SIG_LEN     64u  /* Ecc.h 152 */
#define TFW_ELS_DIGEST_LEN       32u  /* a SHA-256 digest, ECSIGN's hashed input (Ecc.h 60) */

/* Key properties, as requested through ELS_KPROPIN (Types.h) and read back
 * in ELS_KSn (dev.h), the same bits (board page "Key slots and
 * properties"). Which properties ELS refuses together is not confirmed. */
#define TFW_ELS_KP_SIZE_128      0x0u         /* bits 1:0, Types.h 57-60 */
#define TFW_ELS_KP_SIZE_256      0x1u         /* Types.h 57-60; KSIZE dev.h 62392 */
#define TFW_ELS_KP_ACTIVE        (1u << 5)    /* Types.h 62; KACT dev.h 62400 */
#define TFW_ELS_KP_GP            (1u << 7)    /* Types.h 64; FGP dev.h 62408 */
#define TFW_ELS_KP_UCKDF         (1u << 16)   /* Types.h 74; dev.h 62440 */
#define TFW_ELS_KP_UHKDF         (1u << 17)   /* Types.h 75; dev.h 62444 */
#define TFW_ELS_KP_UECSG         (1u << 18)   /* Types.h 76; dev.h 62448 */
#define TFW_ELS_KP_UKGSRC        (1u << 26)   /* Types.h 84; dev.h 62480 */
#define TFW_ELS_KP_UDUK          (1u << 29)   /* Types.h 87; dev.h 62492 */

typedef enum {
    TFW_ELS_KDF_CKDF = 0,  /* SP 800-108, 12 bytes of derivation data */
    TFW_ELS_KDF_HKDF = 1   /* RFC 5869, 32 bytes of derivation data */
} tfw_els_kdf_t;

/* Opens the ELS clocks (the GDET and TRNG reference clocks, the Css gate)
 * and enables the block, then waits for it. TFW_ERR_TIMEOUT if it stays
 * busy, TFW_ERR_CRYPTO on an error bit. */
tfw_status_t tfw_els_enable(void);

/* Derives into dst from the derivation key in key with the requested
 * properties props. data is TFW_ELS_CKDF_DATA_LEN bytes for CKDF, or
 * TFW_ELS_HKDF_DATA_LEN for HKDF. On failure dst is deleted. */
tfw_status_t tfw_els_kdf(tfw_els_kdf_t kdf, uint32_t key, uint32_t dst,
                         uint32_t props, const uint8_t *data);

/* Deterministic P-256 key generation in slot: the slot holds the
 * key-generation source on entry and the private key, with props, on
 * return (Ecc.h 302-303). pub receives the TFW_ELS_P256_PUB_LEN-byte public
 * key KEYGEN returns. On failure the slot is deleted and pub zeroed. */
tfw_status_t tfw_els_keygen(uint32_t slot, uint32_t props,
                            uint8_t pub[TFW_ELS_P256_PUB_LEN]);

/* Signs a TFW_ELS_DIGEST_LEN-byte digest with the private key in slot; sig
 * receives r || s. On failure the slot is deleted and sig zeroed. */
tfw_status_t tfw_els_sign(uint32_t slot, const uint8_t digest[TFW_ELS_DIGEST_LEN],
                          uint8_t sig[TFW_ELS_P256_SIG_LEN]);

/* Deletes slot. Touches no memory: KDELETE takes only the slot index. */
tfw_status_t tfw_els_delete(uint32_t slot);

#endif /* TFW_MCXN_ELS_H */
