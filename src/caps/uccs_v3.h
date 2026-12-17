/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_UCCS_V3_H
#define TFW_CAPS_UCCS_V3_H

#include <stdint.h>
#include "tfw/status.h"
#include "../core/writer.h"

/*
 * The version-3 claims set (#1555), the layout of the claims-layout ADR
 * (docs/manifest-device-layers/adr-claims-layout.md, owner ruling 2040):
 *
 *   {10: eat_nonce, 256: ueid, 258: oemid, 259: hwmodel,
 *    273: [[258, CoSWID]]}
 *
 * oemid is the IANA Private Enterprise Number 29377 as a CBOR unsigned
 * integer; hwmodel is the caller's 8 bytes (one value per board and root);
 * measurements holds ONE evidence CoSWID whose file item is an array with
 * one file-entry per layer: "fw" always, "app" when the image has one.
 *
 * eat_profile (265) is not written: its identifier is pending go-xkms#2933.
 * A verifier tells this set from versions 1 and 2 by oemid and hwmodel
 * beside measurements (273) and by the file array.
 *
 * Its own translation unit, like version 2 (no preprocessor conditional in
 * src/): versions 1 and 2 are not touched and keep their bytes.
 *
 * The length is a uint16_t for this layout only (ADR decision 4). Each layer
 * set has one constant length, so a template can bake its DER heads. Both
 * sets here fit the writer's 8-bit cap; a set that does not (a third layer,
 * or eat_profile) widens the writer first, and the static assertions in
 * uccs_v3.c stop the build until it does.
 */
#define TFW_UCCS_V3_OEMID_PEN   29377u
#define TFW_UCCS_V3_HWMODEL_LEN 8u
#define TFW_UCCS_V3_LEN_FW      ((uint16_t)169u)
#define TFW_UCCS_V3_LEN_FW_APP  ((uint16_t)213u)
/* The UEID bstr's bytes: the map head is one byte, as in versions 1 and 2. */
#define TFW_UCCS_V3_OFF_UEID    40u

/* The reference CoSWID's tag-id: a 16-byte UUID (RFC 9393 section 2.3). */
#define TFW_UCCS_V3_TAG_ID_LEN  16u

/*
 * One image's inputs. nonce and ueid as tfw_uccs_encode; hwmodel is
 * TFW_UCCS_V3_HWMODEL_LEN bytes; tag_id is the tag-id of the image's
 * reference CoSWID (the one its build publishes, ADR decision 2), in flash
 * (TFW_PROGMEM): the Verifier finds the reference tag by it, so every image
 * with its own reference measurements has its own tag_id. fw_hash is the
 * firmware's SHA-256; app_hash the application's, or NULL for an image
 * without one (the layer set is the image's, never chosen per call). A
 * missing measurement in a layer the image has is passed as 32 zero bytes.
 */
typedef struct {
    const uint8_t *nonce;
    uint8_t        nonce_len;
    const uint8_t *ueid;
    const uint8_t *hwmodel;
    const uint8_t *tag_id;
    const uint8_t *fw_hash;
    const uint8_t *app_hash;
} tfw_uccs_v3_t;

/* The length of the set for an image with (has_app != 0) or without an
 * application layer. */
uint16_t tfw_uccs_v3_len(uint8_t has_app);

/*
 * Encodes the version-3 claims set of p into w.
 *
 * Returns TFW_ERR_RANGE for a nonce of any other width or a NULL tag_id, and
 * TFW_ERR_TOO_LONG if the writer could not take all tfw_uccs_v3_len() bytes.
 */
tfw_status_t tfw_uccs_encode_v3(tfw_writer_t *w, const tfw_uccs_v3_t *p);

#endif /* TFW_CAPS_UCCS_V3_H */
