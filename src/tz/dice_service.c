/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The secure-world DICE service (#590 slice b): the row #590 TFW_NSC entries
 * over the DICE core (dice_core.c, #608 slice 1) and its soft provider.
 *
 * This file holds the CMSE side only: each entry checks the non-secure
 * pointers it was handed (TFW_NS_CHECK), copies the inputs into secure memory,
 * calls the core on secure buffers, and copies the answer out only once the
 * whole answer is ready, so a refusal writes nothing and the caller cannot
 * change an input mid-call. The keys, the alias certificate and the rule that
 * the DeviceID key never signs a caller's digest are the core's.
 */

#include <string.h>
#include "dice_service.h"
#include "dice_core.h"
#include "dice_crypto.h"

tfw_status_t tfw_dice_service_init(const tfw_dice_inputs_t *in)
{
    return tfw_dice_core_init(&tfw_dice_crypto_soft, in);
}

void tfw_dice_service_clear(void)
{
    tfw_dice_core_clear();
}

static tfw_status_t put_key(tfw_status_t (*get)(uint8_t *), uint8_t *out,
                            uint32_t cap)
{
    uint8_t      pub[TFW_DICE_KEY_LEN];
    tfw_status_t st;

    if (!TFW_NS_CHECK(out, cap) || cap < TFW_DICE_KEY_LEN) {
        return TFW_ERR_RANGE;
    }
    st = get(pub);
    if (st != TFW_OK) {
        return st;
    }
    memcpy(out, pub, sizeof pub);
    return TFW_OK;
}

tfw_status_t tfw_dice_deviceid_pub(uint8_t *out, uint32_t cap)
{
    return put_key(tfw_dice_core_deviceid_pub, out, cap);
}

tfw_status_t tfw_dice_alias_pub(uint8_t *out, uint32_t cap)
{
    return put_key(tfw_dice_core_alias_pub, out, cap);
}

tfw_status_t tfw_dice_alias_sign(const uint8_t *digest, uint32_t dlen,
                                         uint8_t *sig, uint32_t cap)
{
    uint8_t      d[TFW_DICE_DIGEST_LEN];
    uint8_t      s[TFW_DICE_SIG_LEN];
    tfw_status_t st;

    if (dlen != TFW_DICE_DIGEST_LEN || !TFW_NS_CHECK_READ(digest, dlen) ||
        !TFW_NS_CHECK(sig, cap) || cap < TFW_DICE_SIG_LEN) {
        return TFW_ERR_RANGE;
    }
    memcpy(d, digest, sizeof d);
    st = tfw_dice_core_alias_sign(d, s);
    if (st != TFW_OK) {
        return st;
    }
    memcpy(sig, s, sizeof s);
    return TFW_OK;
}

tfw_status_t tfw_dice_alias_cert(tfw_dice_cert_page_t *req)
{
    tfw_dice_cert_page_t r;
    uint8_t              page[TFW_DICE_PAGE_MAX];
    uint16_t             t = 0u;
    uint8_t              g = 0u;
    tfw_status_t         st;

    if (!TFW_NS_CHECK(req, sizeof *req)) {
        return TFW_ERR_RANGE;
    }
    /* Copied in once: the caller cannot move out or cap after the check. */
    memcpy(&r, req, sizeof r);
    if (!TFW_NS_CHECK(r.out, r.cap) || r.off > UINT16_MAX) {
        return TFW_ERR_RANGE;
    }
    st = tfw_dice_core_alias_cert(r.nonce, (uint16_t)r.off, page,
                                  (uint8_t)(r.cap < TFW_DICE_PAGE_MAX ? r.cap : TFW_DICE_PAGE_MAX),
                                  &t, &g);
    if (st != TFW_OK) {
        return st;
    }
    memcpy(r.out, page, g);
    req->total = t;
    req->got   = g;
    return TFW_OK;
}
