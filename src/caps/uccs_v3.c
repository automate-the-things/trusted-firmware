/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The version-3 UCCS claims set (#1555), through a 16-bit bounded cursor
 * (writer16.h, ADR decision 4: the set outgrows tfw_writer_t's 255 bytes): the
 * layout of the claims-layout ADR. Every key is a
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
#include "../core/hsm_digest.h"
#include "../core/writer16.h"

/* CBOR major types, RFC 8949 section 3.1. */
#define MT_UINT  0u
#define MT_BSTR  2u
#define MT_TSTR  3u
#define MT_ARRAY 4u
#define MT_MAP   5u

/* CWT claim keys, RFC 9711 section 10.2. */
#define CLAIM_NONCE         10u
#define CLAIM_UEID         256u
#define CLAIM_OEMID        258u
#define CLAIM_HWMODEL      259u
#define CLAIM_SUBMODS      266u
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

/* RFC 9711 section 4.2.1: UEID type 0x01, RAND. */
#define UEID_TYPE_RAND 0x01u

/* The software's name. The tag-id is the image's, the caller's (ADR
 * decision 2): no fixed product-wide value. */
static const uint8_t SW_NAME[3] TFW_PROGMEM = { 't', 'f', 'w' };

/* The submodule's name, version 2's: "a6", after the record it digests. */
static const uint8_t SUBMOD_A6[2] TFW_PROGMEM = { 'a', '6' };

/* The layer fs-names the ADR fixes (decision 2). */
static const uint8_t FS_FW[2]  TFW_PROGMEM = { 'f', 'w' };
static const uint8_t FS_APP[3] TFW_PROGMEM = { 'a', 'p', 'p' };
static const uint8_t FS_S[1]   TFW_PROGMEM = { 's' };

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
_Static_assert(V3_HEAD_LEN + V3_OEMID_LEN + V3_HWMODEL_LEN == 70u,
               "TFW_UCCS_V3_LEN's claims before measurements disagree with the encoder");
_Static_assert(3u + 1u + 1u + sizeof SUBMOD_A6 + TFW_HSM_DSD_LEN == TFW_UCCS_V3_SUBMODS_LEN,
               "TFW_UCCS_V3_SUBMODS_LEN disagrees with the encoder");
_Static_assert(V3_COSWID_ID == 24u + 11u,
               "TFW_UCCS_V3_COSWID_LEN's identity items disagree with the encoder");
_Static_assert(V3_FILE_LEN(sizeof FS_FW) == 43u && V3_FILE_LEN(sizeof FS_APP) == 44u,
               "TFW_UCCS_V3_COSWID_LEN's file-entries disagree with the encoder");
_Static_assert(V3_FILE_LEN(sizeof FS_S) == 42u,
               "TFW_UCCS_V3_COSWID_S_LEN's file-entry disagrees with the encoder");

uint16_t tfw_uccs_v3_len(const tfw_uccs_v3_t *p)
{
    if (p->s_hash != NULL) {
        return (uint16_t)TFW_UCCS_V3_S_LEN(p->app_hash != NULL, p->dsd != NULL,
                                           (uint16_t)p->sw_version_len);
    }
    return (uint16_t)TFW_UCCS_V3_LEN(p->app_hash != NULL, p->dsd != NULL,
                                     (uint16_t)p->sw_version_len);
}

/* uccs.c's encoder pieces over the 16-bit cursor, the same bytes: one CBOR
 * head (RFC 8949 section 3) in the shortest form its argument needs. */
static void head(tfw_writer16_t *w, uint8_t major, uint16_t arg)
{
    uint8_t mt = (uint8_t)(major << 5);

    if (arg < 24u) {
        tfw_write16_u8(w, (uint8_t)(mt | (uint8_t)arg));
    } else if (arg < 256u) {
        tfw_write16_u8(w, (uint8_t)(mt | 24u));
        tfw_write16_u8(w, (uint8_t)arg);
    } else {
        tfw_write16_u8(w, (uint8_t)(mt | 25u));
        tfw_write16_u8(w, (uint8_t)(arg >> 8));
        tfw_write16_u8(w, (uint8_t)arg);
    }
}

/* A byte or text string whose content is in flash. */
static void str_pgm(tfw_writer16_t *w, uint8_t major, const uint8_t *p, uint8_t n)
{
    uint8_t i;

    head(w, major, n);
    for (i = 0u; i < n; i++) {
        tfw_write16_u8(w, tfw_pgm_u8(&p[i]));
    }
}

/* eat_nonce and ueid, the first two claims, as tfw_uccs_nonce_ueid. */
static void nonce_ueid(tfw_writer16_t *w, const uint8_t *nonce, const uint8_t *ueid)
{
    head(w, MT_UINT, CLAIM_NONCE);
    head(w, MT_BSTR, TFW_ALIAS_NONCE_LEN);
    tfw_write16_blob(w, nonce, TFW_ALIAS_NONCE_LEN);

    head(w, MT_UINT, CLAIM_UEID);
    head(w, MT_BSTR, TFW_UCCS_UEID_LEN);
    tfw_write16_u8(w, UEID_TYPE_RAND);
    tfw_write16_blob(w, ueid, TFW_ATTEST_ID_LEN);
}

/* One evidence file-entry: {7: [1, h'hash'], 24: name}. */
static void file_entry(tfw_writer16_t *w, const uint8_t *hash,
                       const uint8_t *name, uint8_t name_len)
{
    head(w, MT_MAP, 2u);
    head(w, MT_UINT, CO_HASH);
    head(w, MT_ARRAY, 2u);          /* hash-entry = [hash-alg-id, hash-value] */
    head(w, MT_UINT, NI_SHA256);
    head(w, MT_BSTR, TFW_SHA256_LEN);
    tfw_write16_blob(w, hash, TFW_SHA256_LEN);
    head(w, MT_UINT, CO_FS_NAME);
    str_pgm(w, MT_TSTR, name, name_len);
}

/* The evidence CoSWID: version 1's four required items, software-version,
 * and evidence whose
 * file item is one file-entry per layer. RFC 9393 section 2.9.2 types file as
 * one-or-more<file-entry>, a bare entry or an array of AT LEAST two (section
 * 2), so one layer is the bare map and two or three are an array: never an
 * array of one. */
static void coswid(tfw_writer16_t *w, const tfw_uccs_v3_t *p)
{
    const uint8_t *app_hash = p->app_hash;
    uint16_t       layers   = (uint16_t)(1u + (app_hash != NULL) + (p->s_hash != NULL));

    head(w, MT_MAP, 6u);

    head(w, MT_UINT, CO_TAG_ID);
    str_pgm(w, MT_BSTR, p->tag_id, (uint8_t)TFW_UCCS_V3_TAG_ID_LEN);

    head(w, MT_UINT, CO_SOFTWARE_NAME);
    str_pgm(w, MT_TSTR, SW_NAME, (uint8_t)sizeof SW_NAME);

    head(w, MT_UINT, CO_ENTITY);
    head(w, MT_MAP, 2u);
    head(w, MT_UINT, CO_ENTITY_NAME);
    str_pgm(w, MT_TSTR, SW_NAME, (uint8_t)sizeof SW_NAME);
    head(w, MT_UINT, CO_ROLE);
    head(w, MT_UINT, ROLE_TAG_CREATOR);

    head(w, MT_UINT, CO_EVIDENCE);
    head(w, MT_MAP, 1u);
    head(w, MT_UINT, CO_FILE);
    if (layers > 1u) {
        head(w, MT_ARRAY, layers);  /* one-or-more: at least two entries */
    }
    file_entry(w, p->fw_hash, FS_FW, (uint8_t)sizeof FS_FW);
    if (app_hash != NULL) {
        file_entry(w, app_hash, FS_APP, (uint8_t)sizeof FS_APP);
    }
    if (p->s_hash != NULL) {
        file_entry(w, p->s_hash, FS_S, (uint8_t)sizeof FS_S);
    }

    head(w, MT_UINT, CO_TAG_VERSION);
    head(w, MT_UINT, 0u);

    /* RFC 9393 section 2.3: neither corpus, patch nor supplemental, so the
     * tag MUST carry software-version. */
    head(w, MT_UINT, CO_SOFTWARE_VERSION);
    str_pgm(w, MT_TSTR, p->sw_version, p->sw_version_len);
}

tfw_status_t tfw_uccs_encode_v3(tfw_writer16_t *w, const tfw_uccs_v3_t *p)
{
    uint16_t coswid_len;

    if (p->nonce_len != TFW_ALIAS_NONCE_LEN || p->tag_id == NULL ||
        p->sw_version == NULL || p->sw_version_len == 0u) {
        return TFW_ERR_RANGE;
    }

    if (p->s_hash != NULL) {
        coswid_len = (uint16_t)TFW_UCCS_V3_COSWID_S_LEN(p->app_hash != NULL,
                                                        (uint16_t)p->sw_version_len);
    } else {
        coswid_len = (uint16_t)TFW_UCCS_V3_COSWID_LEN(p->app_hash != NULL,
                                                      (uint16_t)p->sw_version_len);
    }

    head(w, MT_MAP, (p->dsd != NULL) ? 6u : 5u);
    nonce_ueid(w, p->nonce, p->ueid);

    head(w, MT_UINT, CLAIM_OEMID);
    head(w, MT_UINT, (uint16_t)TFW_UCCS_V3_OEMID_PEN);

    head(w, MT_UINT, CLAIM_HWMODEL);
    head(w, MT_BSTR, TFW_UCCS_V3_HWMODEL_LEN);
    tfw_write16_blob(w, p->hwmodel, TFW_UCCS_V3_HWMODEL_LEN);

    if (p->dsd != NULL) {
        /* submods = { "a6": Detached-Submodule-Digest }, copied as handed
         * over: the caller takes it fresh per call. */
        head(w, MT_UINT, CLAIM_SUBMODS);
        head(w, MT_MAP, 1u);
        str_pgm(w, MT_TSTR, SUBMOD_A6, (uint8_t)sizeof SUBMOD_A6);
        tfw_write16_blob(w, p->dsd, TFW_HSM_DSD_LEN);
    }

    head(w, MT_UINT, CLAIM_MEASUREMENTS);
    head(w, MT_ARRAY, 1u);          /* measurements-type = [+ format] */
    head(w, MT_ARRAY, 2u);          /* [content-type, content] */
    head(w, MT_UINT, CF_SWID_CBOR);
    head(w, MT_BSTR, coswid_len);
    coswid(w, p);

    if (!tfw_writer16_ok(w)) {
        return TFW_ERR_TOO_LONG;
    }
    return TFW_OK;
}
