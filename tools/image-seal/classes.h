/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The signature class record: what each signature of an OTA stream covers,
 * its algorithm and its class, read from the sealed stream itself (seal.h has
 * the layout) and not from the build's variables.
 */
#ifndef TFW_TOOLS_IMAGE_SEAL_CLASSES_H
#define TFW_TOOLS_IMAGE_SEAL_CLASSES_H

#include <stdint.h>
#include "tfw/status.h"

/*
 * Points `json` at the record of `stream`, `total` bytes: an entry for the
 * trailer, and one for the manifest where the stream carries an envelope.
 * The two signatures of a hybrid manifest are one entry, their names joined
 * with `+`. The names are go-xkms's: ECDSA-SHA256, HSS-LMS.
 *
 * The envelope is read by the device's own tfw_suit_read, in this board's
 * signature class. The sealer holds no public key, so the record says what the
 * stream carries; that a signature verifies is the device's check.
 *
 * A refusal leaves `json` as it was:
 *   TFW_ERR_RANGE        the stream is not the length its image and envelope
 *                        make, or its padding is not erased
 *   TFW_ERR_UNSUPPORTED  another board's trailer, an envelope of another class
 *                        than the board's, or an algorithm with no name here
 *   anything else        the trailer parser's or the envelope reader's refusal
 */
tfw_status_t tfw_seal_classes(const uint8_t *stream, uint32_t total, const char **json);

#endif
