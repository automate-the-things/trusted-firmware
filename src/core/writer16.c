/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */

#include "writer16.h"

void tfw_writer16_init(tfw_writer16_t *w, uint8_t *buf, uint16_t cap)
{
    w->buf      = buf;
    w->cap      = cap;
    w->pos      = 0u;
    w->overflow = 0u;
}

uint8_t tfw_writer16_ok(const tfw_writer16_t *w)
{
    return (uint8_t)(w->overflow == 0u);
}

uint16_t tfw_writer16_len(const tfw_writer16_t *w)
{
    return w->pos;
}

/* Reserves n bytes and returns where to put them, or NULL if they do not fit.
 * The single place the bound is tested; cap - pos never wraps, since pos only
 * grows by what passed this check. writer.c has the same check at 8 bits: a
 * change to one goes into both. */
static uint8_t *give(tfw_writer16_t *w, uint16_t n)
{
    uint8_t *p;

    if (w->overflow) {
        return 0;
    }
    if (n > (uint16_t)(w->cap - w->pos)) {
        w->overflow = 1u;
        return 0;
    }
    p = &w->buf[w->pos];
    w->pos = (uint16_t)(w->pos + n);
    return p;
}

void tfw_write16_u8(tfw_writer16_t *w, uint8_t v)
{
    uint8_t *p = give(w, 1u);

    if (p) {
        p[0] = v;
    }
}

void tfw_write16_blob(tfw_writer16_t *w, const uint8_t *src, uint16_t n)
{
    uint8_t *p = give(w, n);

    if (p) {
        for (uint16_t i = 0u; i < n; i++) {
            p[i] = src[i];
        }
    }
}
