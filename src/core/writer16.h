/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * A bounded cursor with a 16-bit capacity and position: tfw_writer_t's rules
 * (every write range-checked, overflow STICKY, an overflowing write stores
 * NOTHING) over buffers longer than 255 bytes.
 *
 * tfw_writer_t stays the response writer, its uint8_t cursor sized to the
 * frame. This one is for a structure that outgrows it: the version-3 claims
 * set (#1555, claims-layout ADR decision 4: the cap widens to a uint16_t
 * length for the new layout only), whose fw+app set on an HSM image is
 * longer than 255 bytes.
 */
#ifndef TFW_CORE_WRITER16_H
#define TFW_CORE_WRITER16_H

#include <stdint.h>

typedef struct {
    uint8_t  *buf;
    uint16_t  cap;
    uint16_t  pos;
    uint8_t   overflow; /* sticky: set once, never cleared */
} tfw_writer16_t;

void tfw_writer16_init(tfw_writer16_t *w, uint8_t *buf, uint16_t cap);

void tfw_write16_u8(tfw_writer16_t *w, uint8_t v);
void tfw_write16_blob(tfw_writer16_t *w, const uint8_t *src, uint16_t n);

/* Bytes written so far; meaningful only when tfw_writer16_ok() is true. */
uint16_t tfw_writer16_len(const tfw_writer16_t *w);

/* True when every write so far fitted. */
uint8_t tfw_writer16_ok(const tfw_writer16_t *w);

#endif /* TFW_CORE_WRITER16_H */
