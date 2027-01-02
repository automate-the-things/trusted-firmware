/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
#ifndef TFW_CAPS_UCCS_V3_H
#define TFW_CAPS_UCCS_V3_H

#include <stdint.h>
#include "tfw/status.h"
#include "../core/writer16.h"

/*
 * The version-3 claims set (#1555), the layout of the claims-layout ADR
 * (docs/manifest-device-layers/adr-claims-layout.md):
 *
 *   {10: eat_nonce, 256: ueid, 258: oemid, 259: hwmodel,
 *    266: {"a6": Detached-Submodule-Digest},   -- an image with an HSM only
 *    273: [[258, CoSWID]]}
 *
 * oemid is the IANA Private Enterprise Number 29377 as a CBOR unsigned
 * integer; hwmodel is the caller's 3 bytes, the go-xkms EAT profile's value
 * (its section 3): the board number, 16-bit big-endian, then the crypto tier;
 * measurements holds ONE evidence CoSWID whose file item holds one file-entry
 * per layer: "fw" always, "app" when the image has one, and "s", the secure
 * image under TF-M, when the secure side writes the set. One layer is the bare
 * file-entry and two or more an array of them, RFC 9393's one-or-more (an
 * array of one is not valid). On an image with an HSM, submods (266) carries the
 * HSM's Detached Submodule Digest under "a6", as version 2 does (RFC 9711
 * section 4.2.18): the same 36 bytes, the same submodule name.
 *
 * eat_profile (265) is not written: go-xkms's published profile refuses the
 * software-version (13) this CoSWID carries (the ADR's open question 8).
 * A verifier tells this set from versions 1 and 2 by oemid and hwmodel
 * beside measurements (273) and by its "fw" file.
 *
 * Its own translation unit, like version 2 (no preprocessor conditional in
 * src/): versions 1 and 2 are not touched and keep their bytes.
 *
 * The length is a uint16_t for this layout only (ADR decision 4). Each image
 * (its layer set and its version) has one constant length, so a template can
 * bake its DER heads. The encoder writes through tfw_writer16_t, a 16-bit
 * bounded cursor, since a set outgrows 255 bytes (fw+app on an HSM image,
 * eat_profile, a third layer); tfw_writer_t's 8-bit cap is not this path's.
 */
#define TFW_UCCS_V3_OEMID_PEN   29377u
#define TFW_UCCS_V3_HWMODEL_LEN 3u
/* The size of a CBOR head whose argument is n (RFC 8949 section 3). */
#define TFW_UCCS_V3_HEAD_LEN(n) ((n) < 24u ? 1u : ((n) < 256u ? 2u : 3u))
/* The evidence CoSWID, for a software-version of ver_len bytes: map head,
 * tag-id and software-name (24); entity (11); evidence, its map and the file
 * key (3); the "fw" file-entry (43) and, with an application, the array
 * head (1) and the "app" file-entry (44); tag-version (2); software-version (key 1,
 * the text's head and ver_len). */
#define TFW_UCCS_V3_COSWID_LEN(has_app, ver_len)                          \
    (24u + 11u + 3u + 43u + ((has_app) ? (1u + 44u) : 0u) + 2u +            \
     1u + TFW_UCCS_V3_HEAD_LEN(ver_len) + (ver_len))
/* submods on an HSM image: key 266 (3), a map of one (1), "a6" (3) and the
 * 36-byte Detached Submodule Digest, as version 2 writes it. */
#define TFW_UCCS_V3_SUBMODS_LEN 43u
/* The set: map head, eat_nonce, ueid, oemid, hwmodel (70); submods on an
 * HSM image (43); measurements' key, both array heads and content-format 258
 * (8); the CoSWID's bstr head and the CoSWID. One constant per image: its
 * layers, its HSM and its version are its own. */
#define TFW_UCCS_V3_LEN(has_app, has_hsm, ver_len)                        \
    (70u + ((has_hsm) ? TFW_UCCS_V3_SUBMODS_LEN : 0u) + 8u +                \
     TFW_UCCS_V3_HEAD_LEN(TFW_UCCS_V3_COSWID_LEN(has_app, ver_len)) +        \
     TFW_UCCS_V3_COSWID_LEN(has_app, ver_len))
/* The same two lengths for an image under TF-M: one more file-entry, "s" (42),
 * and, where the image has no application, the array head (1) the second entry
 * brings. */
#define TFW_UCCS_V3_COSWID_S_LEN(has_app, ver_len)                        \
    (TFW_UCCS_V3_COSWID_LEN(has_app, ver_len) + ((has_app) ? 42u : (1u + 42u)))
#define TFW_UCCS_V3_S_LEN(has_app, has_hsm, ver_len)                      \
    (70u + ((has_hsm) ? TFW_UCCS_V3_SUBMODS_LEN : 0u) + 8u +                \
     TFW_UCCS_V3_HEAD_LEN(TFW_UCCS_V3_COSWID_S_LEN(has_app, ver_len)) +      \
     TFW_UCCS_V3_COSWID_S_LEN(has_app, ver_len))
/* The UEID bstr's bytes: the map head is one byte, as in versions 1 and 2. */
#define TFW_UCCS_V3_OFF_UEID    40u

/* The reference CoSWID's tag-id: a 16-byte UUID (RFC 9393 section 2.3). */
#define TFW_UCCS_V3_TAG_ID_LEN  16u

/*
 * One image's inputs. nonce and ueid as tfw_uccs_encode; hwmodel is
 * TFW_UCCS_V3_HWMODEL_LEN bytes; tag_id is the tag-id of the image's
 * reference CoSWID (the one its build publishes, ADR decision 2), in flash
 * (TFW_PROGMEM): the Verifier finds the reference tag by it, so every image
 * with its own reference measurements has its own tag_id. sw_version is the
 * image's software version as text, sw_version_len bytes (1 to 255) in flash:
 * the CoSWID's software-version (13), which RFC 9393 section 2.3 requires of
 * a tag that is not a corpus, patch or supplemental one. fw_hash is the
 * firmware's SHA-256; app_hash the application's, or NULL for an image
 * without one (the layer set is the image's, never chosen per call). A
 * missing measurement in a layer the image has is passed as 32 zero bytes.
 * s_hash is the secure image's own hash under TF-M, NULL for every other
 * image; the secure side refuses to mint without it, and never passes zeros.
 * dsd is the HSM's Detached Submodule Digest, TFW_HSM_DSD_LEN bytes
 * (tfw_hsm_claims_dsd), taken fresh per call as in version 2; NULL on an
 * image without an HSM.
 */
typedef struct {
    const uint8_t *nonce;
    uint8_t        nonce_len;
    const uint8_t *ueid;
    const uint8_t *hwmodel;
    const uint8_t *tag_id;
    const uint8_t *sw_version;
    uint8_t        sw_version_len;
    const uint8_t *fw_hash;
    const uint8_t *app_hash;
    const uint8_t *s_hash;
    const uint8_t *dsd;
} tfw_uccs_v3_t;

/* The length of the set p encodes: TFW_UCCS_V3_LEN, or TFW_UCCS_V3_S_LEN with
 * "s", for its layers, its HSM and its version. */
uint16_t tfw_uccs_v3_len(const tfw_uccs_v3_t *p);

/*
 * Encodes the version-3 claims set of p into w.
 *
 * Returns TFW_ERR_RANGE for a nonce of any other width, a NULL tag_id, or
 * a NULL or empty sw_version, and
 * TFW_ERR_TOO_LONG if the writer could not take all tfw_uccs_v3_len() bytes.
 */
tfw_status_t tfw_uccs_encode_v3(tfw_writer16_t *w, const tfw_uccs_v3_t *p);

#endif /* TFW_CAPS_UCCS_V3_H */
