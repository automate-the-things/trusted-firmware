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
#define CO_FILE         17u
#define CO_FS_NAME      24u
#define CO_ENTITY_NAME  31u
#define CO_ROLE         33u
#define ROLE_TAG_CREATOR 1u

/* IANA Named Information Hash Algorithm registry: 1 is sha-256. */
#define NI_SHA256 1u

/* The software's identity, the same values as version 1's (uccs.c): the
 * tag-id is the reference CoSWID's, so it does not change with the layout.
 * test_uccs_v3 checks the bytes against version 1's vector. */
static const uint8_t TAG_ID[16] TFW_PROGMEM = {
    0xBC, 0xC7, 0x10, 0x07, 0x1A, 0x66, 0x53, 0xC1,
    0x96, 0x7E, 0xF0, 0xD3, 0xD5, 0xED, 0xE4, 0x21
};
static const uint8_t SW_NAME[3] TFW_PROGMEM = { 't', 'f', 'w' };

/* The layer fs-names the ADR fixes (decision 2). */
static const uint8_t FS_FW[2]  TFW_PROGMEM = { 'f', 'w' };
static const uint8_t FS_APP[3] TFW_PROGMEM = { 'a', 'p', 'p' };

/* The ADR's decision 4 table, row by row. */
#define V3_HEAD_LEN    (1u + (1u + 2u + TFW_ALIAS_NONCE_LEN) + (3u + 1u + TFW_UCCS_UEID_LEN))
#define V3_OEMID_LEN   (3u + 3u)
#define V3_HWMODEL_LEN (3u + 1u + TFW_UCCS_V3_HWMODEL_LEN)
#define V3_MEAS_WRAP   (3u + 1u + 1u + 3u + 2u)
/* CoSWID: map head, tag-id, software-name (24); entity (11); evidence and
 * the file array head (4); tag-version (2). */
#define V3_COSWID_BASE (24u + 11u + 4u + 2u)
/* One file-entry: map, hash key, [1, bstr 32], fs-name key and its text. */
#define V3_FILE_LEN(n) (1u + 1u + 1u + 1u + 2u + TFW_SHA256_LEN + 2u + 1u + (n))
#define V3_COSWID_FW     (V3_COSWID_BASE + V3_FILE_LEN(sizeof FS_FW))
#define V3_COSWID_FW_APP (V3_COSWID_FW + V3_FILE_LEN(sizeof FS_APP))
#define V3_ENVELOPE    (V3_HEAD_LEN + V3_OEMID_LEN + V3_HWMODEL_LEN + V3_MEAS_WRAP)

_Static_assert(TFW_UCCS_V3_OEMID_PEN >= 256u && TFW_UCCS_V3_OEMID_PEN < 65536u,
               "oemid is a 3-byte CBOR uint in the decision 4 table");
_Static_assert(V3_HEAD_LEN == TFW_UCCS_V3_OFF_UEID + TFW_UCCS_UEID_LEN,
               "version 3 moved the UEID the possession CSR reads");
_Static_assert(V3_COSWID_FW >= 24u && V3_COSWID_FW_APP < 256u,
               "the CoSWID bstr head is the two-byte form the wrapper counts");
_Static_assert(TFW_UCCS_V3_LEN_FW == V3_ENVELOPE + V3_COSWID_FW,
               "the fw set's length and its parts disagree");
_Static_assert(TFW_UCCS_V3_LEN_FW_APP == V3_ENVELOPE + V3_COSWID_FW_APP,
               "the fw+app set's length and its parts disagree");
_Static_assert(TFW_UCCS_V3_LEN_FW_APP <= 255u,
               "the writer's cap is a uint8_t: widen it before a longer set");

uint16_t tfw_uccs_v3_len(uint8_t has_app)
{
    return has_app ? TFW_UCCS_V3_LEN_FW_APP : TFW_UCCS_V3_LEN_FW;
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

/* The evidence CoSWID: version 1's four required items, and evidence whose
 * file item is an array of one file-entry per layer (RFC 9393 allows one
 * entry or an array; the array keeps one shape for every layer set). */
static void coswid(tfw_writer_t *w, const uint8_t *fw_hash, const uint8_t *app_hash)
{
    tfw_uccs_head(w, MT_MAP, 5u);

    tfw_uccs_head(w, MT_UINT, CO_TAG_ID);
    tfw_uccs_str_pgm(w, MT_BSTR, TAG_ID, (uint8_t)sizeof TAG_ID);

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
    tfw_uccs_head(w, MT_ARRAY, (app_hash != NULL) ? 2u : 1u);
    file_entry(w, fw_hash, FS_FW, (uint8_t)sizeof FS_FW);
    if (app_hash != NULL) {
        file_entry(w, app_hash, FS_APP, (uint8_t)sizeof FS_APP);
    }

    tfw_uccs_head(w, MT_UINT, CO_TAG_VERSION);
    tfw_uccs_head(w, MT_UINT, 0u);
}

tfw_status_t tfw_uccs_encode_v3(tfw_writer_t *w,
                                const uint8_t *nonce, uint8_t nonce_len,
                                const uint8_t *ueid,
                                const uint8_t hwmodel[TFW_UCCS_V3_HWMODEL_LEN],
                                const uint8_t *fw_hash,
                                const uint8_t *app_hash)
{
    if (nonce_len != TFW_ALIAS_NONCE_LEN) {
        return TFW_ERR_RANGE;
    }

    tfw_uccs_head(w, MT_MAP, 5u);
    tfw_uccs_nonce_ueid(w, nonce, ueid);

    tfw_uccs_head(w, MT_UINT, CLAIM_OEMID);
    tfw_uccs_head(w, MT_UINT, (uint16_t)TFW_UCCS_V3_OEMID_PEN);

    tfw_uccs_head(w, MT_UINT, CLAIM_HWMODEL);
    tfw_uccs_head(w, MT_BSTR, TFW_UCCS_V3_HWMODEL_LEN);
    tfw_write_blob(w, hwmodel, TFW_UCCS_V3_HWMODEL_LEN);

    tfw_uccs_head(w, MT_UINT, CLAIM_MEASUREMENTS);
    tfw_uccs_head(w, MT_ARRAY, 1u);          /* measurements-type = [+ format] */
    tfw_uccs_head(w, MT_ARRAY, 2u);          /* [content-type, content] */
    tfw_uccs_head(w, MT_UINT, CF_SWID_CBOR);
    tfw_uccs_head(w, MT_BSTR, (uint16_t)((app_hash != NULL) ? V3_COSWID_FW_APP : V3_COSWID_FW));
    coswid(w, fw_hash, app_hash);

    if (!tfw_writer_ok(w)) {
        return TFW_ERR_TOO_LONG;
    }
    return TFW_OK;
}
