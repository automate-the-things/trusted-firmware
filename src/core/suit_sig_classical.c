/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The signature class of a classical board: one ES256 block, under the board's
 * image key. A second block is a member the profile does not list. In place of
 * src/core/suit_sig_hybrid.c, by file selection.
 */
#include "suit.h"
#include "suit_cbor.h"

tfw_status_t tfw_suit_image_auth(tfw_suit_cur_t auth, const tfw_suit_cur_t *wrapped,
                                 uint8_t tbs_hash[TFW_SHA256_LEN], uint8_t sig[TFW_SIG_LEN])
{
    return tfw_suit_auth(auth, wrapped, tbs_hash, sig);
}
