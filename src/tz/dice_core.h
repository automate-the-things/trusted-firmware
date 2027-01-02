/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE core: the DICE service's state and operations with
 * no CMSE in them, so the same code runs behind the TFW_NSC entries
 * (dice_service.c) and inside a TF-M partition, where the arguments arrive
 * through psa_read into secure buffers.
 *
 * Every pointer the core takes is a secure buffer the caller has already
 * checked and copied in; the core never range-checks a non-secure pointer.
 * Every hash, MAC and P-256 step is the provider's (dice_crypto.h). Any
 * provider refusal answers TFW_ERR_CRYPTO and clears the core, so a later
 * call answers TFW_ERR_NOT_PROVISIONED until the next init. An output is
 * written only when the call answers TFW_OK.
 */
#ifndef TFW_TZ_DICE_CORE_H
#define TFW_TZ_DICE_CORE_H

#include <stdint.h>
#include "tfw/protocol.h"
#include "tfw/status.h"
#include "tfw/types.h"
#include "dice_crypto.h"

#define TFW_DICE_KEY_LEN    64u  /* X||Y */
#define TFW_DICE_SIG_LEN    64u  /* r||s */
#define TFW_DICE_DIGEST_LEN 32u
#define TFW_DICE_NONCE_LEN  32u  /* TFW_ALIAS_NONCE_LEN */
#define TFW_DICE_PAGE_MAX   255u /* the most one certificate page returns */

/* The alias seed is HMAC-SHA256(CDI, TFW_DICE_ALIAS_LABEL): a key apart from
 * the DeviceID key, so no entry point reaches a DeviceID private-key operation. */
#define TFW_DICE_ALIAS_LABEL     "tfw-dice-alias-v1"
#define TFW_DICE_ALIAS_LABEL_LEN 17u

/* What secure boot hands the service. Copied in; the caller zeroes its own. */
typedef struct {
    const uint8_t    *uds;      /* 32 bytes */
    const uint8_t    *cdi;      /* 32 bytes */
    const uint8_t    *ueid;     /* TFW_ATTEST_ID_LEN */
    const uint8_t    *fw_hash;  /* 32 bytes, the alias certificate's claim 273 */
    tfw_crypto_tier_t tier;
    /* Nonzero for fixed, public development inputs (dice_inputs_dev.c): the
     * alias certificate and the CSR then carry development provenance
     * (DiceTcbInfo notSecure set, the software root type) whatever tier
     * holds the key, since a public UDS is no hardware root (SPEC.md). */
    uint8_t           dev_inputs;
    /* 32 bytes, the secure image's own hash: the layer "s" of a version 3
     * certificate (#1555). NULL when the boot record did not give it: a build
     * with that layer then mints no certificate and no CSR
     * (TFW_ERR_BAD_STATE). The version 1 certificate does not name it. */
    const uint8_t    *s_hash;
} tfw_dice_inputs_t;

/* Clears, then derives the DeviceID key from the UDS and the alias key from
 * the CDI through the provider. TFW_ERR_RANGE on a NULL provider or input. */
tfw_status_t tfw_dice_core_init(const tfw_dice_crypto_t *crypto,
                                const tfw_dice_inputs_t *in);
/* Zeroes every secret and forgets the provider's keys. */
void tfw_dice_core_clear(void);

tfw_status_t tfw_dice_core_deviceid_pub(uint8_t out[TFW_DICE_KEY_LEN]);
tfw_status_t tfw_dice_core_alias_pub(uint8_t out[TFW_DICE_KEY_LEN]);
/* Alias key only: a digest the caller chose is never signed by the DeviceID
 * key. */
tfw_status_t tfw_dice_core_alias_sign(const uint8_t digest[TFW_DICE_DIGEST_LEN],
                                      uint8_t sig[TFW_DICE_SIG_LEN]);
/* The window [off, off+cap) of the alias certificate for nonce: *total is the
 * whole certificate's length, *got the bytes written, at most cap and at most
 * TFW_DICE_PAGE_MAX: a larger cap is served as one full page, so out never
 * needs more than that. Past the end is TFW_ERR_RANGE. */
tfw_status_t tfw_dice_core_alias_cert(const uint8_t nonce[TFW_DICE_NONCE_LEN],
                                      uint16_t off, uint8_t *out, uint32_t cap,
                                      uint16_t *total, uint8_t *got);
/* The 164-byte ATTEST evidence frame for nonce (#608 slice 2), built here
 * from secure state and signed with the DeviceID key over the bytes before
 * its AlgID, as src/caps/attest.c builds it. boot and uptime_ms are the
 * secure caller's own monotonic counter (0 absent one) and clock: a TFW_NSC
 * entry reads them on the secure side and never passes the host's through. */
tfw_status_t tfw_dice_core_attest(const uint8_t nonce[TFW_ATTEST_NONCE_LEN],
                                  uint32_t boot, uint32_t uptime_ms,
                                  uint8_t out[TFW_ATTEST_LEN]);
/* ATTEST_CSR's answer for nonce (#608 slices 2 and 9g): the alias key's
 * signature over the PKCS#10 CertificationRequestInfo src/caps/csr.c builds,
 * with the alias public key as its subject, as in the alias certificate for
 * the same nonce, built here from secure state. The host rebuilds the same
 * bytes and wraps them in the CertificationRequest. */
tfw_status_t tfw_dice_core_csr(const uint8_t nonce[TFW_DICE_NONCE_LEN],
                               uint8_t sig[TFW_DICE_SIG_LEN]);

#endif /* TFW_TZ_DICE_CORE_H */
