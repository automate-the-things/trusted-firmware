/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * The version-3 claims set (#1555), the layout of the claims-layout ADR:
 * eat_nonce, ueid, oemid (PEN 29377, uint), hwmodel and
 * measurements (273) with one CoSWID and one file-entry per layer, and submods
 * (266) with the HSM's Detached Submodule Digest on an HSM image. Pins the
 * fw, fw+app, fw+app+HSM, fw+s and fw+app+s vectors byte for byte, and checks that versions 1 and 2, built
 * beside it with -DTFW_FEATURE_HSM=1, keep the bytes TFWV_UCCS and TFWV_UCCS_V2
 * pin. The tag-id is the caller's, the image's reference CoSWID's.
 */
#include <string.h>
#include "unity.h"
#include "uccs.h"
#include "uccs_v2.h"
#include "uccs_v3.h"
#include "uccs_vectors.h"
#include "tfw/boot.h"
#include "tfw/protocol.h"
#include "hsm_digest.h"
#include "hsm_record.h"

static const uint8_t NONCE[]   = TFWV_UCCS_NONCE;
static const uint8_t UEID[]    = TFWV_UCCS_UEID;
static const uint8_t FWHASH[]  = TFWV_UCCS_FWHASH;
static const uint8_t APPHASH[] = TFWV_UCCS_APPHASH;
static const uint8_t SHASH[]   = TFWV_UCCS_SHASH;
static const uint8_t HWMODEL[] = TFWV_UCCS_HWMODEL;
static const uint8_t TAG_ID[]  = TFWV_UCCS_V3_TAG_ID;
static const uint8_t SWVER[]   = TFWV_UCCS_V3_SWVER;
static const uint8_t V1[]      = TFWV_UCCS;
static const uint8_t V2[]      = TFWV_UCCS_V2;
static const uint8_t V3_FW[]   = TFWV_UCCS_V3_FW;
static const uint8_t V3_APP[]  = TFWV_UCCS_V3_FW_APP;
static const uint8_t V3_HSM[]  = TFWV_UCCS_V3_FW_APP_HSM;
static const uint8_t V3_S[]    = TFWV_UCCS_V3_FW_S;
static const uint8_t V3_APP_S[] = TFWV_UCCS_V3_FW_APP_S;

/* Offsets from the ADR's decision 4 table: map 1, nonce 35, ueid 21. */
#define OFF_OEMID    57u
#define OFF_HWMODEL  63u
#define OFF_MEAS     70u
#define OFF_TAG_ID   83u   /* measurements 10, CoSWID map head, key, bstr head */
/* The image's lengths, its layer set and its version. */
#define LEN_FW       ((uint16_t)TFW_UCCS_V3_LEN(0u, 0u, TFWV_UCCS_V3_SWVER_LEN))
#define LEN_FW_APP   ((uint16_t)TFW_UCCS_V3_LEN(1u, 0u, TFWV_UCCS_V3_SWVER_LEN))
#define LEN_HSM      ((uint16_t)TFW_UCCS_V3_LEN(1u, 1u, TFWV_UCCS_V3_SWVER_LEN))
#define LEN_FW_S     ((uint16_t)TFW_UCCS_V3_S_LEN(0u, 0u, TFWV_UCCS_V3_SWVER_LEN))
#define LEN_FW_APP_S ((uint16_t)TFW_UCCS_V3_S_LEN(1u, 0u, TFWV_UCCS_V3_SWVER_LEN))

static uint8_t        buf[320];
static tfw_writer16_t w;

void setUp(void)
{
    memset(buf, 0xCC, sizeof buf);
    tfw_writer16_init(&w, buf, LEN_FW_APP);
}

void tearDown(void) {}

static tfw_uccs_v3_t parts(const uint8_t *app)
{
    tfw_uccs_v3_t p = {
        NONCE, TFW_ALIAS_NONCE_LEN, UEID, HWMODEL, TAG_ID,
        SWVER, TFWV_UCCS_V3_SWVER_LEN, FWHASH, app, NULL, NULL
    };
    return p;
}

static tfw_status_t encode_v3(tfw_writer16_t *wr, const uint8_t *app)
{
    tfw_uccs_v3_t p = parts(app);
    return tfw_uccs_encode_v3(wr, &p);
}

static void test_v3_fw_is_the_bytes_the_vector_pins(void)
{
    TEST_ASSERT_EQUAL_UINT(TFWV_UCCS_V3_FW_LEN, LEN_FW);
    tfw_uccs_v3_t p = parts(NULL);

    TEST_ASSERT_EQUAL_UINT(LEN_FW, tfw_uccs_v3_len(&p));
    TEST_ASSERT_EQUAL(TFW_OK, encode_v3(&w, NULL));
    TEST_ASSERT_EQUAL_UINT(LEN_FW, tfw_writer16_len(&w));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(V3_FW, buf, TFWV_UCCS_V3_FW_LEN);
}

static void test_v3_fw_app_is_the_bytes_the_vector_pins(void)
{
    TEST_ASSERT_EQUAL_UINT(TFWV_UCCS_V3_FW_APP_LEN, LEN_FW_APP);
    tfw_uccs_v3_t p = parts(APPHASH);

    TEST_ASSERT_EQUAL_UINT(LEN_FW_APP, tfw_uccs_v3_len(&p));
    TEST_ASSERT_EQUAL(TFW_OK, encode_v3(&w, APPHASH));
    TEST_ASSERT_EQUAL_UINT(LEN_FW_APP, tfw_writer16_len(&w));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(V3_APP, buf, TFWV_UCCS_V3_FW_APP_LEN);
}

/* The secure side under TF-M: "s" is the last file-entry, and an image without
 * an application still sends an array, of two. */
static void secure_side(const uint8_t *app, const uint8_t *want, uint16_t want_len, uint16_t len)
{
    tfw_uccs_v3_t p = parts(app);

    p.s_hash = SHASH;
    TEST_ASSERT_EQUAL_UINT(want_len, len);
    TEST_ASSERT_EQUAL_UINT(len, tfw_uccs_v3_len(&p));
    tfw_writer16_init(&w, buf, len);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode_v3(&w, &p));
    TEST_ASSERT_EQUAL_UINT(len, tfw_writer16_len(&w));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, buf, want_len);

    tfw_writer16_init(&w, buf, (uint16_t)(len - 1u));
    TEST_ASSERT_EQUAL(TFW_ERR_TOO_LONG, tfw_uccs_encode_v3(&w, &p));
}

static void test_v3_fw_s_is_the_bytes_the_vector_pins(void)
{
    secure_side(NULL, V3_S, TFWV_UCCS_V3_FW_S_LEN, LEN_FW_S);
}

static void test_v3_fw_app_s_is_the_bytes_the_vector_pins(void)
{
    secure_side(APPHASH, V3_APP_S, TFWV_UCCS_V3_FW_APP_S_LEN, LEN_FW_APP_S);
}

static void test_v3_oemid_is_pen_29377_and_hwmodel_the_callers(void)
{
    static const uint8_t oemid[] = { 0x19, 0x01, 0x02, 0x19, 0x72, 0xC1 };
    static const uint8_t hwm[]   = { 0x19, 0x01, 0x03, 0x43 };   /* bstr of 3 */

    TEST_ASSERT_EQUAL(TFW_OK, encode_v3(&w, NULL));
    TEST_ASSERT_EQUAL_HEX8(0xA5u, buf[0]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(oemid, &buf[OFF_OEMID], sizeof oemid);
    TEST_ASSERT_EQUAL_UINT(29377u, ((unsigned)buf[OFF_OEMID + 4u] << 8) | buf[OFF_OEMID + 5u]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(hwm, &buf[OFF_HWMODEL], sizeof hwm);
    TEST_ASSERT_EQUAL_MEMORY(HWMODEL, &buf[OFF_HWMODEL + sizeof hwm], TFW_UCCS_V3_HWMODEL_LEN);
}

static void test_v3_length_heads_follow_the_layer_set(void)
{
    /* 273: [[258, bstr]] with the CoSWID's length in its head, then the
     * evidence file: RFC 9393's one-or-more<file-entry> is one bare entry or
     * an array of at least two, so one layer is the file-entry's own map
     * head (A2) and two are an array head (82) then A2. Never 81. */
    static const uint8_t wrap[] = { 0x19, 0x01, 0x11, 0x81, 0x82, 0x19, 0x01, 0x02, 0x58 };
    static const uint8_t file_head[] = { 0x03, 0xA1, 0x11 };

    TEST_ASSERT_EQUAL(TFW_OK, encode_v3(&w, NULL));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(wrap, &buf[OFF_MEAS], sizeof wrap);
    TEST_ASSERT_EQUAL_HEX8(LEN_FW - OFF_MEAS - 10u, buf[OFF_MEAS + 9u]);
    TEST_ASSERT_EQUAL_HEX8(0x5Au, buf[OFF_MEAS + 9u]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(file_head, &buf[OFF_MEAS + 10u + 35u], sizeof file_head);
    TEST_ASSERT_EQUAL_HEX8(0xA2u, buf[OFF_MEAS + 10u + 38u]);
    TEST_ASSERT_EQUAL_HEX8(0x07u, buf[OFF_MEAS + 10u + 39u]);

    tfw_writer16_init(&w, buf, LEN_FW_APP);
    TEST_ASSERT_EQUAL(TFW_OK, encode_v3(&w, APPHASH));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(wrap, &buf[OFF_MEAS], sizeof wrap);
    TEST_ASSERT_EQUAL_HEX8(LEN_FW_APP - OFF_MEAS - 10u, buf[OFF_MEAS + 9u]);
    TEST_ASSERT_EQUAL_HEX8(0x87u, buf[OFF_MEAS + 9u]);
    TEST_ASSERT_EQUAL_HEX8(0x82u, buf[OFF_MEAS + 10u + 38u]);
    TEST_ASSERT_EQUAL_HEX8(0xA2u, buf[OFF_MEAS + 10u + 39u]);
    TEST_ASSERT_EQUAL_UINT(LEN_FW + 1u + 44u, LEN_FW_APP);
}

static void test_v3_keeps_the_ueid(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, encode_v3(&w, NULL));
    TEST_ASSERT_EQUAL_HEX8(0x01u, buf[TFW_UCCS_V3_OFF_UEID]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(UEID, &buf[TFW_UCCS_V3_OFF_UEID + 1u], TFW_UCCS_UEID_LEN - 1u);
}

/* The tag-id is the image's reference tag's, the caller's: another value in
 * gives another tag-id out, and only those 16 bytes move. */
static void test_v3_tag_id_is_the_callers(void)
{
    static const uint8_t other[TFW_UCCS_V3_TAG_ID_LEN] = {
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x47, 0x77,
        0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF
    };
    static const uint8_t legacy[TFW_UCCS_V3_TAG_ID_LEN] = {
        0xBC, 0xC7, 0x10, 0x07, 0x1A, 0x66, 0x53, 0xC1,
        0x96, 0x7E, 0xF0, 0xD3, 0xD5, 0xED, 0xE4, 0x21
    };
    uint8_t       first[LEN_FW];
    tfw_uccs_v3_t p = parts(NULL);
    uint16_t      i;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode_v3(&w, &p));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(TAG_ID, &buf[OFF_TAG_ID], TFW_UCCS_V3_TAG_ID_LEN);
    TEST_ASSERT_TRUE(memcmp(legacy, &buf[OFF_TAG_ID], TFW_UCCS_V3_TAG_ID_LEN) != 0);
    memcpy(first, buf, sizeof first);

    p.tag_id = other;
    tfw_writer16_init(&w, buf, LEN_FW_APP);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode_v3(&w, &p));
    TEST_ASSERT_EQUAL_UINT(LEN_FW, tfw_writer16_len(&w));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(other, &buf[OFF_TAG_ID], TFW_UCCS_V3_TAG_ID_LEN);
    for (i = 0u; i < LEN_FW; i++) {
        if (i < OFF_TAG_ID || i >= OFF_TAG_ID + TFW_UCCS_V3_TAG_ID_LEN) {
            TEST_ASSERT_EQUAL_HEX8(first[i], buf[i]);
        }
    }

    p.tag_id = NULL;
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_uccs_encode_v3(&w, &p));
}

static void test_a_short_writer_is_refused(void)
{
    tfw_writer16_t small;

    tfw_writer16_init(&small, buf, (uint16_t)(LEN_FW - 1u));
    TEST_ASSERT_EQUAL(TFW_ERR_TOO_LONG, encode_v3(&small, NULL));
    TEST_ASSERT_FALSE(tfw_writer16_ok(&small));
    TEST_ASSERT_EQUAL_HEX8(0xCCu, buf[LEN_FW - 1u]);

    tfw_writer16_init(&small, buf, LEN_FW);
    TEST_ASSERT_EQUAL(TFW_ERR_TOO_LONG, encode_v3(&small, APPHASH));
}

/* The 16-bit cursor (ADR decision 4): a write that runs across byte 255 lands
 * whole, and one byte short stores nothing of the refused write and stays
 * refused. */
static void test_writer16_crosses_byte_255(void)
{
    uint8_t        src[200];
    tfw_writer16_t w16;
    uint16_t       i;

    for (i = 0u; i < sizeof src; i++) {
        src[i] = (uint8_t)(i ^ 0x5Au);
    }
    tfw_writer16_init(&w16, buf, 300u);
    tfw_write16_blob(&w16, src, 200u);
    tfw_write16_blob(&w16, src, 99u);
    tfw_write16_u8(&w16, 0xEEu);
    TEST_ASSERT_TRUE(tfw_writer16_ok(&w16));
    TEST_ASSERT_EQUAL_UINT(300u, tfw_writer16_len(&w16));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(src, &buf[200], 99u);
    TEST_ASSERT_EQUAL_HEX8(0xEEu, buf[299]);

    memset(buf, 0xCC, sizeof buf);
    tfw_writer16_init(&w16, buf, 299u);
    tfw_write16_blob(&w16, src, 200u);
    tfw_write16_blob(&w16, src, 100u);
    TEST_ASSERT_FALSE(tfw_writer16_ok(&w16));
    TEST_ASSERT_EQUAL_UINT(200u, tfw_writer16_len(&w16));
    TEST_ASSERT_EQUAL_HEX8(0xCCu, buf[200]);
    TEST_ASSERT_EQUAL_HEX8(0xCCu, buf[298]);
    tfw_write16_u8(&w16, 0x01u);   /* sticky: even a byte that fits is refused */
    TEST_ASSERT_EQUAL_UINT(200u, tfw_writer16_len(&w16));
    TEST_ASSERT_EQUAL_HEX8(0xCCu, buf[200]);
}

/* A set longer than 255 bytes encodes whole through the v3 path: fw+app with
 * a 50-byte version is 261 bytes. Its exact length takes it; one byte short
 * is TFW_ERR_TOO_LONG. */
static void test_v3_encodes_a_set_past_byte_255(void)
{
    static const uint8_t ver[50] = "0.5.1+build.0123456789abcdef0123456789abcdef01234";
    tfw_uccs_v3_t  p = parts(APPHASH);
    tfw_writer16_t w16;

    p.sw_version     = ver;
    p.sw_version_len = (uint8_t)sizeof ver;
    TEST_ASSERT_EQUAL_UINT(261u, TFW_UCCS_V3_LEN(1u, 0u, 50u));
    TEST_ASSERT_EQUAL_UINT(261u, tfw_uccs_v3_len(&p));

    tfw_writer16_init(&w16, buf, 261u);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode_v3(&w16, &p));
    TEST_ASSERT_EQUAL_UINT(261u, tfw_writer16_len(&w16));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&V3_APP[0], &buf[0], OFF_MEAS + 8u);
    TEST_ASSERT_EQUAL_HEX8(0x58u, buf[OFF_MEAS + 8u]);
    TEST_ASSERT_EQUAL_HEX8(261u - OFF_MEAS - 10u, buf[OFF_MEAS + 9u]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&V3_APP[OFF_MEAS + 10u], &buf[OFF_MEAS + 10u],
                                 TFWV_UCCS_V3_FW_APP_LEN - OFF_MEAS - 10u - 5u - 2u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY("\x0D\x78\x32", &buf[261u - 53u], 3u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ver, &buf[261u - 50u], sizeof ver);

    memset(buf, 0xCC, sizeof buf);
    tfw_writer16_init(&w16, buf, 260u);
    TEST_ASSERT_EQUAL(TFW_ERR_TOO_LONG, tfw_uccs_encode_v3(&w16, &p));
    TEST_ASSERT_FALSE(tfw_writer16_ok(&w16));
    TEST_ASSERT_EQUAL_HEX8(0xCCu, buf[260]);   /* nothing past the cap */
}

/* The CoSWID's own length crosses byte 255 (#1641): fw+app with a 124-byte
 * version is a 255-byte CoSWID, head 58 FF, and a 125-byte version a 256-byte
 * one, head 59 01 00, one byte more of head. An encoder that kept the length
 * in eight bits would write 58 00 for the second and fail both totals. */
static void test_v3_coswid_head_crosses_byte_255(void)
{
    static uint8_t big[400];
    uint8_t        ver[125];
    tfw_uccs_v3_t  p = parts(APPHASH);
    tfw_writer16_t w16;

    memset(ver, '7', sizeof ver);
    p.sw_version = ver;

    p.sw_version_len = 124u;
    TEST_ASSERT_EQUAL_UINT(255u, TFW_UCCS_V3_COSWID_LEN(1u, 124u));
    TEST_ASSERT_EQUAL_UINT(OFF_MEAS + 8u + 2u + 255u, tfw_uccs_v3_len(&p));
    memset(big, 0xCC, sizeof big);
    tfw_writer16_init(&w16, big, (uint16_t)sizeof big);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode_v3(&w16, &p));
    TEST_ASSERT_EQUAL_UINT(335u, tfw_writer16_len(&w16));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&V3_APP[0], &big[0], OFF_MEAS + 8u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY("\x58\xFF", &big[OFF_MEAS + 8u], 2u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY("\x0D\x78\x7C", &big[335u - 127u], 3u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ver, &big[335u - 124u], 124u);
    TEST_ASSERT_EQUAL_HEX8(0xCCu, big[335]);

    p.sw_version_len = 125u;
    TEST_ASSERT_EQUAL_UINT(256u, TFW_UCCS_V3_COSWID_LEN(1u, 125u));
    TEST_ASSERT_EQUAL_UINT(OFF_MEAS + 8u + 3u + 256u, tfw_uccs_v3_len(&p));
    memset(big, 0xCC, sizeof big);
    tfw_writer16_init(&w16, big, (uint16_t)sizeof big);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode_v3(&w16, &p));
    TEST_ASSERT_EQUAL_UINT(337u, tfw_writer16_len(&w16));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&V3_APP[0], &big[0], OFF_MEAS + 8u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY("\x59\x01\x00", &big[OFF_MEAS + 8u], 3u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&V3_APP[OFF_MEAS + 10u], &big[OFF_MEAS + 11u],
                                 TFWV_UCCS_V3_FW_APP_LEN - OFF_MEAS - 10u - 5u - 2u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY("\x0D\x78\x7D", &big[337u - 128u], 3u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ver, &big[337u - 125u], 125u);
    TEST_ASSERT_EQUAL_HEX8(0xCCu, big[337]);

    tfw_writer16_init(&w16, big, 336u);
    TEST_ASSERT_EQUAL(TFW_ERR_TOO_LONG, tfw_uccs_encode_v3(&w16, &p));
}

/* RFC 9393 section 2.3: a tag that is neither corpus, patch nor supplemental
 * MUST carry software-version (13). None of 8, 9 and 11 is written, and the
 * set ends with 13: the image's version as text. */
static void test_v3_carries_the_software_version(void)
{
    static const uint8_t tail[] = { 0x0C, 0x00, 0x0D, 0x65, '0', '.', '5', '.', '1' };
    static const uint8_t longer[] = "1.22.333-alpha";
    tfw_uccs_v3_t p = parts(NULL);

    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode_v3(&w, &p));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(tail, &buf[LEN_FW - sizeof tail], sizeof tail);
    TEST_ASSERT_EQUAL_HEX8(0xA6u, buf[OFF_TAG_ID - 3u]);   /* six CoSWID items */

    /* Another version is another constant length, and its text lands. */
    p.sw_version     = longer;
    p.sw_version_len = (uint8_t)(sizeof longer - 1u);
    tfw_writer16_init(&w, buf, LEN_FW_APP);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode_v3(&w, &p));
    TEST_ASSERT_EQUAL_UINT(LEN_FW + 9u, tfw_uccs_v3_len(&p));
    TEST_ASSERT_EQUAL_UINT(tfw_uccs_v3_len(&p), tfw_writer16_len(&w));
    TEST_ASSERT_EQUAL_HEX8(0x6Eu, buf[LEN_FW + 9u - 15u]);
    TEST_ASSERT_EQUAL_MEMORY(longer, &buf[LEN_FW + 9u - 14u], 14u);

    p.sw_version_len = 0u;
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_uccs_encode_v3(&w, &p));
    p.sw_version     = NULL;
    p.sw_version_len = 5u;
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_uccs_encode_v3(&w, &p));
}

static void test_a_wrong_nonce_width_is_refused(void)
{
    tfw_uccs_v3_t p = parts(NULL);

    p.nonce_len = 31u;
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_uccs_encode_v3(&w, &p));
}

/* An image with an HSM: submods (266) = {"a6": DSD} between hwmodel and
 * measurements, the DSD tfw_hsm_claims_dsd takes from the record, as version
 * 2 carries it. 258 bytes, so the 16-bit writer carries it whole. */
static void test_v3_hsm_is_the_bytes_the_vector_pins(void)
{
    uint8_t        dsd[TFW_HSM_DSD_LEN];
    tfw_uccs_v3_t  p = parts(APPHASH);
    tfw_writer16_t w16;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_erase());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(dsd));
    p.dsd = dsd;
    TEST_ASSERT_EQUAL_UINT(TFWV_UCCS_V3_FW_APP_HSM_LEN, LEN_HSM);
    TEST_ASSERT_EQUAL_UINT(LEN_HSM, tfw_uccs_v3_len(&p));

    tfw_writer16_init(&w16, buf, LEN_HSM);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode_v3(&w16, &p));
    TEST_ASSERT_EQUAL_UINT(LEN_HSM, tfw_writer16_len(&w16));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(V3_HSM, buf, TFWV_UCCS_V3_FW_APP_HSM_LEN);
    TEST_ASSERT_EQUAL_HEX8(0xA6u, buf[0]);                    /* six claims */
    TEST_ASSERT_EQUAL_HEX8_ARRAY("\x19\x01\x0A\xA1\x62\x61\x36", &buf[OFF_MEAS], 7u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(dsd, &buf[OFF_MEAS + 7u], TFW_HSM_DSD_LEN);
    /* past the submods, the fw+app set's measurements, byte for byte */
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&V3_APP[OFF_MEAS], &buf[OFF_MEAS + TFW_UCCS_V3_SUBMODS_LEN],
                                 TFWV_UCCS_V3_FW_APP_LEN - OFF_MEAS);

    memset(buf, 0xCC, sizeof buf);
    tfw_writer16_init(&w16, buf, (uint16_t)(LEN_HSM - 1u));
    TEST_ASSERT_EQUAL(TFW_ERR_TOO_LONG, tfw_uccs_encode_v3(&w16, &p));
}

/* The submods carry the record's digest as it stands, not the erased
 * record's (#1641): after a security event the DSD moves, the "a6" value is
 * the new one and the measurements past it are the same bytes. */
static void test_v3_hsm_binds_the_record_after_an_event(void)
{
    uint8_t        erased[TFW_HSM_DSD_LEN];
    uint8_t        dsd[TFW_HSM_DSD_LEN];
    tfw_uccs_v3_t  p = parts(APPHASH);
    tfw_writer16_t w16;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_erase());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(erased));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_append(TFW_HSM_REC_ACTION, 2u, TFW_OK, 7u));
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(dsd));
    TEST_ASSERT_TRUE(memcmp(erased, dsd, TFW_HSM_DSD_LEN) != 0);
    p.dsd = dsd;

    tfw_writer16_init(&w16, buf, LEN_HSM);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode_v3(&w16, &p));
    TEST_ASSERT_EQUAL_UINT(LEN_HSM, tfw_writer16_len(&w16));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(V3_HSM, buf, OFF_MEAS + 7u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(dsd, &buf[OFF_MEAS + 7u], TFW_HSM_DSD_LEN);
    TEST_ASSERT_TRUE(memcmp(&V3_HSM[OFF_MEAS + 7u], &buf[OFF_MEAS + 7u], TFW_HSM_DSD_LEN) != 0);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&V3_HSM[OFF_MEAS + TFW_UCCS_V3_SUBMODS_LEN],
                                 &buf[OFF_MEAS + TFW_UCCS_V3_SUBMODS_LEN],
                                 TFWV_UCCS_V3_FW_APP_HSM_LEN - OFF_MEAS - TFW_UCCS_V3_SUBMODS_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_erase());
}

/* A stage never measures itself, so an image names "boot" only where something
 * that ran before the boot stage handed its hash over. The hand-off block has
 * no such field: these are all of its bytes, and the one measurement is the
 * application image's, "fw". A field added to the block fails the sum below,
 * and "boot" in a layer set fails the walk. */
static void test_no_layer_set_names_boot_without_a_hand_over(void)
{
    static const uint8_t handoff[][2] = {   /* offset, width */
        { TFW_BOOT_HO_MAGIC, 4u },        { TFW_BOOT_HO_VERSION, 1u },
        { TFW_BOOT_HO_TIER, 1u },         { TFW_BOOT_HO_FLAGS, 2u },
        { TFW_BOOT_HO_CDI, 32u },         { TFW_BOOT_HO_MEASUREMENT, TFW_BOOT_MEASURE_LEN },
        { TFW_BOOT_HO_IMAGE_VER, 4u },    { TFW_BOOT_HO_RESET_CAUSE, 1u },
        { TFW_BOOT_HO_RESERVED0, 1u },    { TFW_BOOT_HO_CRC, 2u },
        { TFW_BOOT_HO_DEVICE_SEED, TFW_BOOT_SEED_LEN },
    };
    static const uint8_t dsd[TFW_HSM_DSD_LEN] = { 0 };
    unsigned             at = 0u;

    for (unsigned i = 0u; i < sizeof handoff / sizeof handoff[0]; i++) {
        TEST_ASSERT_EQUAL_UINT(at, handoff[i][0]);
        at += handoff[i][1];
    }
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TFW_BOOT_HANDOFF_LEN, at, "a new hand-off field: is it the boot stage's hash?");

    for (unsigned set = 0u; set < 5u; set++) {   /* fw, fw+app, fw+app+HSM, fw+s, fw+app+s */
        tfw_uccs_v3_t p = parts(set == 0u || set == 3u ? NULL : APPHASH);
        unsigned      layers = 1u;

        p.dsd    = set == 2u ? dsd : NULL;
        p.s_hash = set >= 3u ? SHASH : NULL;
        tfw_writer16_init(&w, buf, sizeof buf);
        TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode_v3(&w, &p));
        /* The evidence's file item: one bare file-entry, or an array of them. */
        at = OFF_MEAS + (set == 2u ? TFW_UCCS_V3_SUBMODS_LEN : 0u) + 10u + 38u;
        if ((buf[at] & 0xE0u) == 0x80u) {
            layers = buf[at++] & 0x1Fu;
        }
        for (; layers > 0u; layers--) {
            at += 40u;   /* {7: [1, h'32 bytes'], 24: and then the fs-name */
            TEST_ASSERT_EQUAL_HEX8(0x60u, buf[at] & 0xE0u);
            unsigned n = buf[at++] & 0x1Fu;
            TEST_ASSERT_FALSE_MESSAGE(n == 4u && memcmp(&buf[at], "boot", 4u) == 0,
                                      "\"boot\" is a layer and nothing hands its hash over");
            at += n;
        }
        TEST_ASSERT_EQUAL_HEX8(0x0Cu, buf[at]);   /* every layer read: tag-version is next */
    }
}

static void test_v1_is_unchanged(void)
{
    uint8_t      one[TFW_UCCS_LEN];
    tfw_writer_t w1;

    tfw_writer_init(&w1, one, TFW_UCCS_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode(&w1, NONCE, TFW_ALIAS_NONCE_LEN, UEID, FWHASH));
    TEST_ASSERT_EQUAL_UINT8(TFWV_UCCS_LEN, tfw_writer_len(&w1));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(V1, one, TFWV_UCCS_LEN);
}

static void test_v2_is_unchanged(void)
{
    uint8_t      two[TFW_UCCS_V2_LEN];
    uint8_t      dsd[TFW_HSM_DSD_LEN];
    tfw_writer_t w2;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_erase());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_claims_dsd(dsd));
    tfw_writer_init(&w2, two, TFW_UCCS_V2_LEN);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_uccs_encode_v2(&w2, NONCE, TFW_ALIAS_NONCE_LEN, UEID, FWHASH, dsd));
    TEST_ASSERT_EQUAL_UINT8(TFWV_UCCS_V2_LEN, tfw_writer_len(&w2));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(V2, two, TFWV_UCCS_V2_LEN);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_v3_fw_is_the_bytes_the_vector_pins);
    RUN_TEST(test_v3_fw_app_is_the_bytes_the_vector_pins);
    RUN_TEST(test_v3_fw_s_is_the_bytes_the_vector_pins);
    RUN_TEST(test_v3_fw_app_s_is_the_bytes_the_vector_pins);
    RUN_TEST(test_v3_oemid_is_pen_29377_and_hwmodel_the_callers);
    RUN_TEST(test_v3_length_heads_follow_the_layer_set);
    RUN_TEST(test_v3_keeps_the_ueid);
    RUN_TEST(test_v3_tag_id_is_the_callers);
    RUN_TEST(test_v3_carries_the_software_version);
    RUN_TEST(test_a_short_writer_is_refused);
    RUN_TEST(test_writer16_crosses_byte_255);
    RUN_TEST(test_v3_encodes_a_set_past_byte_255);
    RUN_TEST(test_v3_coswid_head_crosses_byte_255);
    RUN_TEST(test_a_wrong_nonce_width_is_refused);
    RUN_TEST(test_v3_hsm_is_the_bytes_the_vector_pins);
    RUN_TEST(test_v3_hsm_binds_the_record_after_an_event);
    RUN_TEST(test_no_layer_set_names_boot_without_a_hand_over);
    RUN_TEST(test_v1_is_unchanged);
    RUN_TEST(test_v2_is_unchanged);
    return UNITY_END();
}
