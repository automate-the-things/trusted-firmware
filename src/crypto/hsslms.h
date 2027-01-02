/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_HSSLMS_H
#define TFW_HSSLMS_H

#include <stdint.h>
#include "tfw/status.h"

/* An HSS public key: u32 levels, then the first tree's LMS public key. */
#define TFW_HSSLMS_PUB_LEN 60u

/* The longest message read. It is hashed from the working buffer. */
#define TFW_HSSLMS_MSG_MAX 1056u

/* Verifies an HSS/LMS signature (RFC 8554 section 6.3) over msg, by the
 * image's tfw_crypto_sha256. Verify only: no private key and no signing.
 *
 * One to eight levels, each LMS_SHA256_M32_H5 to _H25 with
 * LMOTS_SHA256_N32_W8, as the public key names them.
 *
 * TFW_OK               the signature verifies.
 * TFW_ERR_UNSUPPORTED  the key names another number of levels or another
 *                      parameter set, as an erased key does; or a next level's
 *                      key, which the signature carries and the level above it
 *                      signed, names another parameter set; or msg is longer
 *                      than TFW_HSSLMS_MSG_MAX.
 * TFW_ERR_CRYPTO       anything else: a missing argument, a key or a signature
 *                      of the wrong length, a signature that does not verify.
 *
 * Not reentrant: the working buffer is static. */
tfw_status_t tfw_hsslms_verify(const uint8_t *pub, uint16_t pub_len,
                               const uint8_t *msg, uint16_t msg_len,
                               const uint8_t *sig, uint16_t sig_len);

#endif
