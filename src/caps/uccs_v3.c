/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The version-3 UCCS claims set (#1555), over uccs.c's encoder pieces: the
 * layout of the claims-layout ADR (owner ruling 2040). Every key is a
 * registered one: oemid 258 and hwmodel 259 (RFC 9711 sections 4.2.3 and
 * 4.2.4), measurements 273 (section 4.2.16), and in the CoSWID the RFC 9393
 * items uccs.c names. Core-deterministic CBOR as uccs.c: definite lengths,
 * shortest heads, map keys ascending.
 */

#include <stddef.h>
#include "uccs.h"
#include "uccs_v3.h"
#include "tfw/crypto.h"
#include "tfw/progmem.h"
#include "tfw/protocol.h"

/* CBOR major types, RFC 8949 section 3.1. */
#define MT_UINT  0u
#define MT_BSTR  2u
#define MT_TSTR  3u
#define MT_ARRAY 4u
#define MT_MAP   5u

/* CWT claim keys, RFC 9711 section 10.2. */
#define CLAIM_OEMID        258u
#define CLAIM_HWMODEL      259u
#define CLAIM_MEASUREMENTS 273u

/* CoAP Content-Format for application/swid+cbor, RFC 9393 section 6.4. */
#define CF_SWID_CBOR 258u

/* CoSWID map keys, RFC 9393 section 2.3. */
#define CO_TAG_ID        0u
#define CO_SOFTWARE_NAME 1u
#define CO_ENTITY        2u
#define CO_EVIDENCE      3u
#define CO_HASH          7u
#define CO_TAG_VERSION  12u
#define CO_SOFTWARE_VERSION 13u
#define CO_FILE         17u
#define CO_FS_NAME      24u
#define CO_ENTITY_NAME  31u
#define CO_ROLE         33u
#define ROLE_TAG_CREATOR 1u

/* IANA Named Information Hash Algorithm registry: 1 is sha-256. */
#define NI_SHA256 1u

/* The software's name. The tag-id is the image's, the caller's (ADR
 * decision 2): no fixed product-wide value. */
static const uint8_t SW_NAME[3] TFW_PROGMEM = { 't', 'f', 'w' };

/* The layer fs-names the ADR fixes (decision 2). */
static const uint8_t FS_FW[2]  TFW_PROGMEM = { 'f', 'w' };
static const uint8_t FS_APP[3] TFW_PROGMEM = { 'a', 'p', 'p' };

/* The ADR's decision 4 table, row by row: the pieces TFW_UCCS_V3_LEN adds. */
#define V3_HEAD_LEN    (1u + (1u + 2u + TFW_ALIAS_NONCE_LEN) + (3u + 1u + TFW_UCCS_UEID_LEN))
#define V3_OEMID_LEN   (3u + 3u)
#define V3_HWMODEL_LEN (3u + 1u + TFW_UCCS_V3_HWMODEL_LEN)
/* CoSWID: map head, tag-id, software-name (24); entity (11). */
#define V3_COSWID_ID   ((1u + 1u + 1u + TFW_UCCS_V3_TAG_ID_LEN) + (1u + 1u + sizeof SW_NAME) + \
                        (1u + 1u + 2u + 1u + sizeof SW_NAME + 2u + 1u))
/* One file-entry: map, hash key, [1, bstr 32], fs-name key and its text. */
#define V3_FILE_LEN(n) (1u + 1u + 1u + 1u + 2u + TFW_SHA256_LEN + 2u + 1u + (n))

_Static_assert(TFW_UCCS_V3_OEMID_PEN >= 256u && TFW_UCCS_V3_OEMID_PEN < 65536u,
               "oemid is a 3-byte CBOR uint in the decision 4 table");
_Static_assert(V3_HEAD_LEN == TFW_UCCS_V3_OFF_UEID + TFW_UCCS_UEID_LEN,
               "version 3 moved the UEID the possession CSR reads");
_Static_assert(V3_HEAD_LEN + V3_OEMID_LEN + V3_HWMODEL_LEN == 75u,
               "TFW_UCCS_V3_LEN's claims before measurements disagree with the encoder");
_Static_assert(V3_COSWID_ID == 24u + 11u,
               "TFW_UCCS_V3_COSWID_LEN's identity items disagree with the encoder");
_Static_assert(V3_FILE_LEN(sizeof FS_FW) == 43u && V3_FILE_LEN(sizeof FS_APP) == 44u,
               "TFW_UCCS_V3_COSWID_LEN's file-entries disagree with the encoder");

uint16_t tfw_uccs_v3_len(const tfw_uccs_v3_t *p)
{
    return (uint16_t)TFW_UCCS_V3_LEN(p->app_hash != NULL, (uint16_t)p->sw_version_len);
}

/* One evidence file-entry: {7: [1, h'hash'], 24: name}. */
static void file_entry(tfw_writer_t *w, const uint8_t *hash,
                       const uint8_t *name, uint8_t name_len)
{
    tfw_uccs_head(w, MT_MAP, 2u);
    tfw_uccs_head(w, MT_UINT, CO_HASH);
    tfw_uccs_head(w, MT_ARRAY, 2u);          /* hash-entry = [hash-alg-id, hash-value] */
    tfw_uccs_head(w, MT_UINT, NI_SHA256);
    tfw_uccs_head(w, MT_BSTR, TFW_SHA256_LEN);
    tfw_write_blob(w, hash, TFW_SHA256_LEN);
    tfw_uccs_head(w, MT_UINT, CO_FS_NAME);
    tfw_uccs_str_pgm(w, MT_TSTR, name, name_len);
}

/* The evidence CoSWID: version 1's four required items, software-version,
 * and evidence whose
 * file item is one file-entry per layer. RFC 9393 section 2.9.2 types file as
 * one-or-more<file-entry>, a bare entry or an array of AT LEAST two (section
 * 2), so one layer is the bare map and two are an array: never an array of
 * one. */
static void coswid(tfw_writer_t *w, const tfw_uccs_v3_t *p)
{
    const uint8_t *app_hash = p->app_hash;

    tfw_uccs_head(w, MT_MAP, 6u);

    tfw_uccs_head(w, MT_UINT, CO_TAG_ID);
    tfw_uccs_str_pgm(w, MT_BSTR, p->tag_id, (uint8_t)TFW_UCCS_V3_TAG_ID_LEN);

    tfw_uccs_head(w, MT_UINT, CO_SOFTWARE_NAME);
    tfw_uccs_str_pgm(w, MT_TSTR, SW_NAME, (uint8_t)sizeof SW_NAME);

    tfw_uccs_head(w, MT_UINT, CO_ENTITY);
    tfw_uccs_head(w, MT_MAP, 2u);
    tfw_uccs_head(w, MT_UINT, CO_ENTITY_NAME);
    tfw_uccs_str_pgm(w, MT_TSTR, SW_NAME, (uint8_t)sizeof SW_NAME);
    tfw_uccs_head(w, MT_UINT, CO_ROLE);
    tfw_uccs_head(w, MT_UINT, ROLE_TAG_CREATOR);

    tfw_uccs_head(w, MT_UINT, CO_EVIDENCE);
    tfw_uccs_head(w, MT_MAP, 1u);
    tfw_uccs_head(w, MT_UINT, CO_FILE);
    if (app_hash != NULL) {
        tfw_uccs_head(w, MT_ARRAY, 2u);      /* one-or-more: two entries */
    }
    file_entry(w, p->fw_hash, FS_FW, (uint8_t)sizeof FS_FW);
    if (app_hash != NULL) {
        file_entry(w, app_hash, FS_APP, (uint8_t)sizeof FS_APP);
    }

    tfw_uccs_head(w, MT_UINT, CO_TAG_VERSION);
    tfw_uccs_head(w, MT_UINT, 0u);

    /* RFC 9393 section 2.3: neither corpus, patch nor supplemental, so the
     * tag MUST carry software-version. */
    tfw_uccs_head(w, MT_UINT, CO_SOFTWARE_VERSION);
    tfw_uccs_str_pgm(w, MT_TSTR, p->sw_version, p->sw_version_len);
}

tfw_status_t tfw_uccs_encode_v3(tfw_writer_t *w, const tfw_uccs_v3_t *p)
{
    const uint8_t *app_hash = p->app_hash;

    if (p->nonce_len != TFW_ALIAS_NONCE_LEN || p->tag_id == NULL ||
        p->sw_version == NULL || p->sw_version_len == 0u) {
        return TFW_ERR_RANGE;
    }

    tfw_uccs_head(w, MT_MAP, 5u);
    tfw_uccs_nonce_ueid(w, p->nonce, p->ueid);

    tfw_uccs_head(w, MT_UINT, CLAIM_OEMID);
    tfw_uccs_head(w, MT_UINT, (uint16_t)TFW_UCCS_V3_OEMID_PEN);

    tfw_uccs_head(w, MT_UINT, CLAIM_HWMODEL);
    tfw_uccs_head(w, MT_BSTR, TFW_UCCS_V3_HWMODEL_LEN);
    tfw_write_blob(w, p->hwmodel, TFW_UCCS_V3_HWMODEL_LEN);

    tfw_uccs_head(w, MT_UINT, CLAIM_MEASUREMENTS);
    tfw_uccs_head(w, MT_ARRAY, 1u);          /* measurements-type = [+ format] */
    tfw_uccs_head(w, MT_ARRAY, 2u);          /* [content-type, content] */
    tfw_uccs_head(w, MT_UINT, CF_SWID_CBOR);
    tfw_uccs_head(w, MT_BSTR, (uint16_t)TFW_UCCS_V3_COSWID_LEN(app_hash != NULL, (uint16_t)p->sw_version_len));
    coswid(w, p);

    if (!tfw_writer_ok(w)) {
        return TFW_ERR_TOO_LONG;
    }
    return TFW_OK;
}
