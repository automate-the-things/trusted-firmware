/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The template walker's signing pass (src/caps/tmpl.c): the SHA-256 the
 * walker feeds. It is a file of its own so the walker names no hash: the
 * TF-M DICE partition (src/tz/tfm/CMakeLists.txt) links tmpl.c for the
 * certificate and CSR windows, hashes through its PSA provider, and leaves
 * this file and src/crypto/ out of the secure image.
 */

#include <string.h>
#include "tmpl.h"

static void put(tfw_sha256_t *h, uint8_t b)
{
    tfw_sha256_update(h, &b, 1u);
}

void tfw_emit_hash(tfw_emit_t *e, tfw_sha256_t *h)
{
    e->hash     = h;
    e->hash_put = h ? put : NULL;
}

void tfw_tmpl_digest(const tfw_tmpl_step_t *steps, uint8_t count,
                     const uint8_t *const *src, uint8_t out[TFW_SHA256_LEN])
{
    tfw_sha256_t c;
    tfw_emit_t   e;

    memset(&e, 0, sizeof e);
    tfw_sha256_init(&c);
    tfw_emit_hash(&e, &c);
    tfw_tmpl_emit(&e, steps, count, src);
    tfw_sha256_final(&c, out);
}
