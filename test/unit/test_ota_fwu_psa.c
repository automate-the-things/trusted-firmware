/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The stager over the PSA Firmware Update API (src/tz/ota_fwu_psa.c, #1692)
 * against the fake service (test/mock/psa_fwu_fake.c), which holds the
 * specification's state machine and the bytes written.
 *
 * The oracle is the command mapping of the row: BEGIN empties the component
 * and starts it, DATA writes what lies before the tail window and nothing of
 * the window, END holds the trailer against the image, the board and the floor,
 * and writes the image's rest and nothing of the envelope, the padding or the
 * trailer, ACTIVATE installs only what an authorization, the trailer's
 * signature and the manifest all name, and a session that fails leaves the
 * component READY. The stream is composed here as the row lays it out, its trailer by
 * tfw_boot_trailer_serialise and its image from the MCUboot layout that
 * src/tz/mcuboot_image.h cites.
 *
 * The gate and its P-256 verify are the real ones: the trailer, the envelope
 * and the authorizations are signed here with a derived key.
 */
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "tfw/boot.h"
#include "tfw/config.h"
#include "tfw/crypto.h"
#include "tfw/protocol.h"
#include "boot_image.h"
#include "boot_platform.h"
#include "boot_verify.h"
#include "reader.h"
#include "writer.h"
#include "dispatch.h"
#include "ota_auth.h"
#include "ota_ctl.h"
#include "ota_stage.h"
#include "psa_fwu_fake.h"
#include "sha256.h"
#include "suit.h"
#include "uECC.h"
#include "emit.h"
#include "../../src/tz/mcuboot_image.h"
#include "../../src/tz/ota_fwu_psa.h"

#define PAGE         256u
/* An image whose length is off the write alignment, and whose rest at OTA_END
 * is larger than one psa_fwu_write. */
#define IMAGE_LEN    5003u
#define ALIGN        (1u << PSA_FWU_LOG2_WRITE_ALIGN)
/* A frame's bytes, off the write alignment too. */
#define FRAME        59u
/* The image's version, and so its security counter. */
#define VERSION      7u
/* Its protected TLV area, the counter alone, and the other, a hash alone. */
#define PROT_LEN     (2u * TFW_MCUBOOT_TLV_LEN + 4u)
#define TLV_LEN      (2u * TFW_MCUBOOT_TLV_LEN + 32u)
#define TLV_HASH     0x10u

/* src/core/ota_auth.c's view of the dispatcher: the command before this one,
 * and whether it succeeded. */
static uint8_t last;
static uint8_t last_ok;
uint8_t tfw_dispatch_last(void) { return last; }
uint8_t tfw_dispatch_last_ok(void) { return last_ok; }

/* What the image that links the adapter gives it: the hash, over the
 * project's own SHA-256, and the floor. Each fails while its status is set. */
static tfw_sha256_t hash;
static tfw_status_t hash_begin_st;
static tfw_status_t hash_add_st;
static tfw_status_t hash_end_st;
static uint32_t     floor_version;
static tfw_status_t floor_st;

tfw_status_t tfw_fwu_hash_begin(void)
{
    tfw_sha256_init(&hash);
    return hash_begin_st;
}

tfw_status_t tfw_fwu_hash_add(const uint8_t *p, uint32_t len)
{
    tfw_sha256_update(&hash, p, (uint16_t)len);
    return hash_add_st;
}

tfw_status_t tfw_fwu_hash_end(uint8_t out[TFW_BOOT_MEASURE_LEN])
{
    tfw_sha256_final(&hash, out);
    return hash_end_st;
}

tfw_status_t tfw_fwu_floor(uint32_t *out)
{
    *out = floor_version;
    return floor_st;
}

/* And the crypto: the image key's verify through the soft tier's P-256. */
const uint8_t tfw_boot_cose_alg = 0x26u;   /* ES256 */

static uint8_t  priv[32];
static uint8_t  pub[64];
static uint32_t seed;

tfw_status_t tfw_crypto_sha256(const uint8_t *p, uint16_t len, uint8_t out[TFW_SHA256_LEN])
{
    tfw_sha256(p, len, out);
    return TFW_OK;
}

tfw_status_t tfw_crypto_verify_image(const uint8_t digest[32], const uint8_t sig[64])
{
    return tfw_crypto_verify_operator(digest, sig, pub);
}

static int ecdsa_rng(uint8_t *d, unsigned n)
{
    for (unsigned i = 0u; i < n; i++) {
        seed = seed * 1103515245u + 12345u;
        d[i] = (uint8_t)(seed >> 16);
    }
    return 1;
}

static void sign(const uint8_t *p, uint32_t len, uint8_t sig[64])
{
    uint8_t h[32];

    tfw_sha256(p, (uint16_t)len, h);
    TEST_ASSERT_EQUAL_INT(1, uECC_sign(priv, h, 32u, sig, uECC_secp256r1()));
}

static const uint8_t VENDOR[TFW_SUIT_ID_LEN] = TFW_SUIT_VENDOR_ID;
static const uint8_t CLASS[TFW_SUIT_ID_LEN]  = TFW_SUIT_CLASS_ID;

static uint8_t            stream[PSA_FWU_FAKE_MAX_SIZE];
static uint32_t           stream_len;
static tfw_boot_trailer_t trailer;

/* The trailer at the stream's end, signed as it now stands. */
static void seal(void)
{
    uint8_t *raw = &stream[stream_len - (uint32_t)TFW_BOOT_TRAILER_LEN];

    tfw_boot_trailer_serialise(&trailer, raw);
    sign(raw, TFW_BOOT_TR_SIGNED_LEN, trailer.signature);
    tfw_boot_trailer_serialise(&trailer, raw);
}

static void put_tlv(uint32_t at, uint16_t type, uint32_t len)
{
    tfw_boot_wr_u16(&stream[at], type);
    tfw_boot_wr_u16(&stream[at + 2u], (uint16_t)len);
}

/* An MCUboot image of len bytes at the stream's start. */
static void compose_image(uint32_t len)
{
    const uint32_t tlv_at  = len - TLV_LEN;
    const uint32_t prot_at = tlv_at - PROT_LEN;

    for (uint32_t i = 0u; i < len; i++) {
        stream[i] = (uint8_t)(i * 31u + (i >> 8));
    }
    tfw_boot_wr_u32(&stream[TFW_MCUBOOT_HDR_MAGIC], TFW_MCUBOOT_MAGIC);
    tfw_boot_wr_u16(&stream[TFW_MCUBOOT_HDR_SIZE], TFW_MCUBOOT_HDR_LEN);
    tfw_boot_wr_u16(&stream[TFW_MCUBOOT_HDR_PROT_SIZE], PROT_LEN);
    tfw_boot_wr_u32(&stream[TFW_MCUBOOT_HDR_IMG_SIZE], prot_at - TFW_MCUBOOT_HDR_LEN);
    tfw_boot_wr_u32(&stream[TFW_MCUBOOT_HDR_VERSION], (uint32_t)VERSION << 16);
    tfw_boot_wr_u32(&stream[TFW_MCUBOOT_HDR_BUILD], 0u);
    put_tlv(prot_at, TFW_MCUBOOT_TLV_PROT_MAGIC, PROT_LEN);
    put_tlv(prot_at + TFW_MCUBOOT_TLV_LEN, TFW_MCUBOOT_TLV_SEC_CNT, 4u);
    tfw_boot_wr_u32(&stream[prot_at + 2u * TFW_MCUBOOT_TLV_LEN], VERSION);
    put_tlv(tlv_at, TFW_MCUBOOT_TLV_MAGIC, TLV_LEN);
    put_tlv(tlv_at + TFW_MCUBOOT_TLV_LEN, TLV_HASH, 32u);
}

/* The signed envelope, behind its length, of the first image_len bytes of the
 * stream, for a board of class_id. Returns the envelope's length. */
static uint32_t put_envelope(uint32_t image_len, const uint8_t class_id[TFW_SUIT_ID_LEN])
{
    uint8_t digest[32];
    uint8_t man[160];
    uint8_t tbs[192];
    uint8_t sig[64];
    size_t  mn;
    size_t  tn;
    size_t  n;

    tfw_sha256(stream, (uint16_t)image_len, digest);
    mn = tfw_suit_emit_manifest(man, sizeof man, digest, image_len, VERSION, VENDOR, class_id);
    tn = tfw_suit_emit_tbs(tbs, sizeof tbs, man, mn);
    TEST_ASSERT_NOT_EQUAL(0u, mn);
    TEST_ASSERT_NOT_EQUAL(0u, tn);
    sign(tbs, (uint32_t)tn, sig);
    n = tfw_suit_emit_envelope(&stream[image_len + 2u], TFW_SUIT_ENVELOPE_MAX, man, mn, sig);
    TEST_ASSERT_NOT_EQUAL(0u, n);
    tfw_boot_wr_u16(&stream[image_len], (uint16_t)n);
    return (uint32_t)n;
}

/* [image][u16 envelope length][envelope][0xFF padding][trailer v1], a whole
 * number of pages, for a trailer that says trailer_image_len and measures that
 * many bytes. */
static void compose(uint32_t image_len, uint32_t trailer_image_len)
{
    uint32_t used = image_len + 2u + (uint32_t)TFW_BOOT_TRAILER_LEN;

    TEST_ASSERT_LESS_OR_EQUAL_UINT32(sizeof stream - PAGE, used + TFW_SUIT_ENVELOPE_MAX);
    memset(stream, 0xFF, sizeof stream);
    compose_image(image_len);
    used += put_envelope(image_len, CLASS);
    stream_len = (used + PAGE - 1u) / PAGE * PAGE;
    memset(&trailer, 0, sizeof trailer);
    trailer.image_version = VERSION;
    trailer.image_len     = trailer_image_len;
    trailer.board_id      = (uint8_t)TFW_BOARD_ID;
    tfw_sha256(stream, (uint16_t)trailer_image_len, trailer.measurement);
    seal();
}

static uint8_t      reply[8];
static tfw_writer_t reply_w;

static tfw_status_t run(tfw_status_t (*cmd)(tfw_reader_t *, tfw_writer_t *),
                        const uint8_t *req, uint8_t len)
{
    tfw_reader_t r;

    tfw_reader_init(&r, req, len);
    tfw_writer_init(&reply_w, reply, (uint8_t)sizeof reply);
    return cmd(&r, &reply_w);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static tfw_status_t begin(uint32_t len)
{
    uint8_t req[4];

    put_u32(req, len);
    return run(tfw_stage_cmd_begin, req, (uint8_t)sizeof req);
}

static tfw_status_t data(uint32_t off, uint32_t from, uint8_t n)
{
    uint8_t req[4u + FRAME];

    put_u32(req, off);
    memcpy(&req[4], &stream[from], n);
    return run(tfw_stage_cmd_data, req, (uint8_t)(4u + n));
}

static tfw_status_t end(void)
{
    return run(tfw_stage_cmd_end, NULL, 0u);
}

/* The stream's bytes from..to, in frames. */
static void send(uint32_t from, uint32_t to)
{
    while (from < to) {
        uint8_t n = (uint8_t)(to - from < FRAME ? to - from : FRAME);

        TEST_ASSERT_EQUAL_HEX8(TFW_OK, data(from, from, n));
        from += n;
    }
}

static void assert_status(uint8_t state, uint32_t received)
{
    uint8_t want[5];

    want[0] = state;
    put_u32(&want[1], received);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, run(tfw_stage_cmd_status, NULL, 0u));
    TEST_ASSERT_EQUAL_UINT8(sizeof want, tfw_writer_len(&reply_w));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, reply, sizeof want);
}

/* The service holds the first len bytes of the stream, and no more. */
static void assert_staged(uint32_t len)
{
    size_t         got;
    const uint8_t *p = psa_fwu_fake_staged(&got);

    TEST_ASSERT_EQUAL_UINT32(len, got);
    if (len != 0u) {
        TEST_ASSERT_EQUAL_HEX8_ARRAY(stream, p, len);
    }
}

/* The session failed with st, and its candidate is gone. */
static void assert_failed(tfw_status_t st, tfw_status_t got)
{
    TEST_ASSERT_EQUAL_HEX8(st, got);
    TEST_ASSERT_EQUAL_UINT8(TFW_OK, run(tfw_stage_cmd_status, NULL, 0u));
    TEST_ASSERT_EQUAL_UINT8(TFW_STAGE_FAILED, reply[0]);
    TEST_ASSERT_EQUAL_UINT8(PSA_FWU_READY, psa_fwu_fake_state());
    assert_staged(0u);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BUSY, data(0u, 0u, 1u));
}

/* A new boot over an empty component and no floor, and the whole stream of an
 * image. */
static void fresh(void)
{
    psa_fwu_fake_reset();
    hash_begin_st = TFW_OK;
    hash_add_st   = TFW_OK;
    hash_end_st   = TFW_OK;
    floor_version = 0u;
    floor_st      = TFW_OK;
    last          = 0u;
    last_ok       = 0u;
    /* ota_auth.c holds nothing after a reset. */
    (void)tfw_ota_auth_take();
    tfw_ota_auth_settle();
    tfw_stage_init();
    compose(IMAGE_LEN, IMAGE_LEN);
}

static void upload(void)
{
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    send(0u, stream_len);
}

/* The composed stream arrives whole, and END refuses it before the finish. */
static void assert_end_refuses(tfw_status_t want)
{
    upload();
    assert_failed(want, end());
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_FINISH));
    fresh();
}

/* Where the window of the composed stream starts: the last aligned offset
 * that leaves at least the window behind it. */
static uint32_t window(void)
{
    return (stream_len - TFW_FWU_TAIL_MAX) / ALIGN * ALIGN;
}

/* The composed stream, staged. */
static void stage(void)
{
    upload();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
}

static uint8_t auth[TFW_OTA_AUTH_SIG_LEN];

/* The image key's authorization to install one image in one mode. */
static void sign_activate(const uint8_t measurement[TFW_BOOT_MEASURE_LEN], uint32_t version,
                          uint8_t mode)
{
    uint8_t tbs[TFW_BOOT_COSE_ACTIVATE_MAX];

    sign(tbs, tfw_boot_cose_activate(tbs, measurement, version, mode), auth);
}

static void send_auth(void)
{
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, run(tfw_ota_auth_cmd, auth, (uint8_t)sizeof auth));
    last    = TFW_CMD_OTA_AUTH;
    last_ok = 1u;
}

static tfw_status_t activate(uint8_t mode)
{
    tfw_status_t st = run(tfw_otactl_cmd_activate, &mode, 1u);

    last    = TFW_CMD_OTA_ACTIVATE;
    last_ok = st == TFW_OK;
    return st;
}

/* Nothing is installed, and the image waits for its authorization. */
static void assert_still_staged(void)
{
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));
    TEST_ASSERT_EQUAL_UINT8(PSA_FWU_CANDIDATE, psa_fwu_fake_state());
    assert_status(TFW_STAGE_COMPLETE, stream_len);
    assert_staged(IMAGE_LEN);
}

/* The composed stream is staged and rightly authorized, and ACTIVATE refuses
 * it: nothing is installed, now or by another authorization. */
static void assert_activate_refuses(tfw_status_t want)
{
    stage();
    sign_activate(trailer.measurement, VERSION, 0u);
    send_auth();
    assert_failed(want, activate(0u));
    send_auth();
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, activate(0u));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));
    fresh();
}

void setUp(void)
{
    seed = 0x1692u;
    for (uint8_t i = 0u; i < sizeof priv; i++) {
        priv[i] = (uint8_t)(0x21u + i);
    }
    uECC_set_rng(ecdsa_rng);
    TEST_ASSERT_EQUAL_INT(1, uECC_compute_public_key(priv, pub, uECC_secp256r1()));
    fresh();
}
void tearDown(void) {}

static void test_begin_starts_the_component(void)
{
    static const uint8_t busy[] = { PSA_FWU_STAGED, PSA_FWU_TRIAL, PSA_FWU_REJECTED };

    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    TEST_ASSERT_EQUAL_UINT8(PSA_FWU_WRITING, psa_fwu_fake_state());
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_START));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_CANCEL));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_CLEAN));
    assert_status(TFW_STAGE_RECEIVING, 0u);

    for (size_t i = 0u; i < sizeof busy; i++) {
        fresh();
        psa_fwu_fake_set_state(busy[i]);
        TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, begin(stream_len));
        TEST_ASSERT_EQUAL_UINT8(busy[i], psa_fwu_fake_state());
        TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_START));
        assert_status(TFW_STAGE_IDLE, 0u);
    }
}

static void test_begin_refuses_a_length_out_of_range(void)
{
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_RANGE, begin(0u));
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_RANGE, begin(TFW_BOOT_TRAILER_LEN));
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_RANGE, begin(PSA_FWU_FAKE_MAX_SIZE + 1u));
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_RANGE, begin(UINT32_MAX));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_START));
    assert_status(TFW_STAGE_IDLE, 0u);

    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(PAGE));
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(PSA_FWU_FAKE_MAX_SIZE));

    /* A refused length leaves the upload under way. */
    send(0u, FRAME);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_RANGE, begin(0u));
    assert_status(TFW_STAGE_RECEIVING, FRAME);
}

static void test_begin_refuses_a_partial_page(void)
{
    /* As often as the budget allows begins: a refusal spends none. */
    for (unsigned i = 0u; i < TFW_OTA_BEGIN_BUDGET; i++) {
        TEST_ASSERT_EQUAL_HEX8(TFW_ERR_RANGE, begin(stream_len - 1u));
        TEST_ASSERT_EQUAL_HEX8(TFW_ERR_RANGE, begin(stream_len + 1u));
    }
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_START));
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
}

static void test_begin_drops_a_left_over_candidate(void)
{
    static const uint8_t left[] = { PSA_FWU_WRITING, PSA_FWU_CANDIDATE };
    static const uint8_t over[] = { PSA_FWU_FAILED, PSA_FWU_UPDATED };

    /* At boot nothing is held for it, so it goes before any command. */
    for (size_t i = 0u; i < sizeof left; i++) {
        fresh();
        psa_fwu_fake_set_state(left[i]);
        tfw_stage_init();
        TEST_ASSERT_EQUAL_UINT8(PSA_FWU_READY, psa_fwu_fake_state());
        assert_status(TFW_STAGE_IDLE, 0u);
    }
    /* A finished update's state stays readable at boot; BEGIN cleans it. */
    for (size_t i = 0u; i < sizeof over; i++) {
        fresh();
        psa_fwu_fake_set_state(over[i]);
        tfw_stage_init();
        TEST_ASSERT_EQUAL_UINT8(over[i], psa_fwu_fake_state());
        TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
        TEST_ASSERT_EQUAL_UINT8(PSA_FWU_WRITING, psa_fwu_fake_state());
        TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_CANCEL));
    }
    /* This session's own: ended, then half sent. */
    fresh();
    upload();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    assert_staged(0u);
    send(0u, stream_len / 2u);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    TEST_ASSERT_EQUAL_UINT(2u, psa_fwu_fake_calls(PSA_FWU_FAKE_CANCEL));
    TEST_ASSERT_EQUAL_UINT(2u, psa_fwu_fake_calls(PSA_FWU_FAKE_CLEAN));
    assert_staged(0u);
    assert_status(TFW_STAGE_RECEIVING, 0u);
    /* The new session's stream is whole. */
    send(0u, stream_len);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
    assert_staged(IMAGE_LEN);
}

static void test_init_reports_a_left_over_it_cannot_drop(void)
{
    static const psa_fwu_fake_call_t call[] = { PSA_FWU_FAKE_QUERY, PSA_FWU_FAKE_CANCEL,
                                                PSA_FWU_FAKE_CLEAN };

    for (size_t i = 0u; i < sizeof call / sizeof call[0]; i++) {
        fresh();
        psa_fwu_fake_set_state(PSA_FWU_WRITING);
        psa_fwu_fake_fail(call[i], PSA_ERROR_STORAGE_FAILURE);
        tfw_stage_init();
        assert_status(TFW_STAGE_FAILED, 0u);
        TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BUSY, data(0u, 0u, 1u));
        /* BEGIN drops it. */
        TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
        assert_status(TFW_STAGE_RECEIVING, 0u);
    }
}

static void test_begin_budget_per_boot(void)
{
    for (unsigned i = 0u; i < TFW_OTA_BEGIN_BUDGET; i++) {
        TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    }
    send(0u, FRAME);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, begin(stream_len));
    TEST_ASSERT_EQUAL_UINT(TFW_OTA_BEGIN_BUDGET, psa_fwu_fake_calls(PSA_FWU_FAKE_START));
    /* The upload under way goes on. */
    send(FRAME, stream_len);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());

    tfw_stage_init();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
}

static void test_begin_with_a_failed_query_keeps_the_upload(void)
{
    psa_fwu_fake_fail(PSA_FWU_FAKE_QUERY, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, begin(stream_len));
    assert_status(TFW_STAGE_IDLE, 0u);

    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    send(0u, FRAME);
    psa_fwu_fake_fail(PSA_FWU_FAKE_QUERY, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, begin(stream_len));
    assert_status(TFW_STAGE_RECEIVING, FRAME);
    /* The same upload goes on to its end. */
    send(FRAME, stream_len);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
    assert_staged(IMAGE_LEN);

    /* Past the budget the answer is the budget's, whatever the service says. */
    for (unsigned i = 1u; i < TFW_OTA_BEGIN_BUDGET; i++) {
        TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    }
    send(0u, FRAME);
    psa_fwu_fake_fail(PSA_FWU_FAKE_QUERY, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, begin(stream_len));
    assert_status(TFW_STAGE_RECEIVING, FRAME);
    send(FRAME, stream_len);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
    assert_staged(IMAGE_LEN);
}

static void test_data_is_written_in_order_and_the_tail_is_held(void)
{
    const uint32_t at = window();
    /* The longest stream of whole pages the window holds. */
    const uint32_t whole = TFW_FWU_TAIL_MAX / PAGE * PAGE;

    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    /* Whole blocks go to the service as they arrive; the rest waits. */
    send(0u, FRAME);
    assert_staged(FRAME / ALIGN * ALIGN);
    send(FRAME, 2u * FRAME);
    assert_staged(2u * FRAME / ALIGN * ALIGN);
    send(2u * FRAME, stream_len);
    assert_staged(at);
    TEST_ASSERT_GREATER_THAN_UINT32(at, IMAGE_LEN);
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_FINISH));
    assert_status(TFW_STAGE_RECEIVING, stream_len);

    /* A stream no longer than the window is held whole. */
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(whole));
    send(0u, whole);
    assert_staged(0u);
    /* One a page longer has its blocks before the window written. */
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(whole + PAGE));
    send(0u, whole + PAGE);
    assert_staged((whole + PAGE - TFW_FWU_TAIL_MAX) / ALIGN * ALIGN);
}

static void test_data_out_of_order_is_refused(void)
{
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BUSY, data(0u, 0u, FRAME));

    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    send(0u, FRAME);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_RANGE, data(0u, 0u, FRAME));
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_RANGE, data(FRAME + 1u, FRAME + 1u, FRAME));
    assert_status(TFW_STAGE_RECEIVING, FRAME);

    /* Past the length BEGIN gave; the session goes on after each refusal. */
    send(FRAME, stream_len - 1u);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_RANGE, data(stream_len - 1u, 0u, 2u));
    send(stream_len - 1u, stream_len);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
    assert_staged(IMAGE_LEN);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BUSY, data(stream_len, 0u, 1u));
}

static void test_data_that_fails_is_not_counted(void)
{
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    psa_fwu_fake_fail(PSA_FWU_FAKE_WRITE, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, data(0u, 0u, FRAME));
    assert_status(TFW_STAGE_FAILED, 0u);
}

static void test_end_writes_the_image_part_of_the_tail_and_finishes(void)
{
    unsigned before;

    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BUSY, end());

    upload();
    before = psa_fwu_fake_calls(PSA_FWU_FAKE_WRITE);
    TEST_ASSERT_GREATER_THAN_UINT32(PSA_FWU_MAX_WRITE_SIZE, IMAGE_LEN - window());
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
    TEST_ASSERT_EQUAL_UINT(before + 2u, psa_fwu_fake_calls(PSA_FWU_FAKE_WRITE));
    assert_staged(IMAGE_LEN);
    TEST_ASSERT_EQUAL_UINT8(PSA_FWU_CANDIDATE, psa_fwu_fake_state());
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));
    assert_status(TFW_STAGE_COMPLETE, stream_len);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BUSY, end());

    /* An image held whole. */
    fresh();
    compose(700u, 700u);
    upload();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
    assert_staged(700u);

    /* A length that ends where the window starts is held against the image's
     * own; one that ends before it is out of range, its envelope with the
     * service already. */
    fresh();
    compose(IMAGE_LEN, window());
    assert_end_refuses(TFW_ERR_CRYPTO);
    compose(IMAGE_LEN, window() - 1u);
    assert_end_refuses(TFW_ERR_RANGE);

    /* The same for one up to the trailer, and one that runs into it. */
    compose(IMAGE_LEN, stream_len - TFW_BOOT_TRAILER_LEN);
    assert_end_refuses(TFW_ERR_CRYPTO);
    compose(IMAGE_LEN, stream_len - TFW_BOOT_TRAILER_LEN + 1u);
    assert_end_refuses(TFW_ERR_RANGE);

    /* A stream that does not end in a trailer, and one not all here. */
    stream[stream_len - TFW_BOOT_TRAILER_LEN] ^= 1u;
    upload();
    assert_failed(TFW_ERR_UNSUPPORTED, end());
    fresh();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    send(0u, stream_len - 1u);
    assert_failed(TFW_ERR_FRAMING, end());
}

static void test_end_accepts_a_trailer_that_describes_the_image(void)
{
    /* At the floor, the header in more than one frame. */
    floor_version = VERSION;
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, data(0u, 0u, 9u));
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, data(9u, 9u, 9u));
    send(18u, stream_len);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
    assert_staged(IMAGE_LEN);
    TEST_ASSERT_EQUAL_UINT8(PSA_FWU_CANDIDATE, psa_fwu_fake_state());

    /* A second session's hash and header are its own. */
    compose(IMAGE_LEN - 1u, IMAGE_LEN - 1u);
    upload();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
    assert_staged(IMAGE_LEN - 1u);
}

static void test_end_refuses_another_boards_trailer(void)
{
    trailer.board_id = (uint8_t)(TFW_BOARD_ID + 1u);
    seal();
    assert_end_refuses(TFW_ERR_UNSUPPORTED);
}

static void test_end_refuses_a_version_below_the_floor(void)
{
    floor_version = VERSION + 1u;
    assert_end_refuses(TFW_ERR_PROTECTED_REGION);
    /* A floor that cannot be read is not a floor of 0. */
    floor_st = TFW_ERR_INTERNAL;
    assert_end_refuses(TFW_ERR_INTERNAL);
}

static void test_end_refuses_a_measurement_that_is_not_the_images(void)
{
    trailer.measurement[TFW_BOOT_MEASURE_LEN - 1u] ^= 1u;
    seal();
    assert_end_refuses(TFW_ERR_CRYPTO);
    /* An image changed in what DATA wrote, and in what END writes. */
    stream[TFW_MCUBOOT_HDR_LEN] ^= 1u;
    assert_end_refuses(TFW_ERR_CRYPTO);
    stream[IMAGE_LEN - 1u] ^= 1u;
    assert_end_refuses(TFW_ERR_CRYPTO);
}

static void test_end_refuses_a_length_that_is_not_the_images(void)
{
    /* Each measured as it says, so the length alone is wrong. */
    compose(IMAGE_LEN, IMAGE_LEN - 1u);
    assert_end_refuses(TFW_ERR_CRYPTO);
    compose(IMAGE_LEN, IMAGE_LEN + 1u);
    assert_end_refuses(TFW_ERR_CRYPTO);
    /* An image MCUboot would not read, measured as it is. */
    stream[TFW_MCUBOOT_HDR_MAGIC] ^= 1u;
    tfw_sha256(stream, IMAGE_LEN, trailer.measurement);
    seal();
    assert_end_refuses(TFW_ERR_CRYPTO);
}

static void test_end_refuses_a_version_that_is_not_mcuboots_counter(void)
{
    trailer.image_version = VERSION + 1u;
    seal();
    assert_end_refuses(TFW_ERR_PROTECTED_REGION);
    trailer.image_version = VERSION - 1u;
    seal();
    assert_end_refuses(TFW_ERR_PROTECTED_REGION);
}

static void test_status_reports_state_and_received(void)
{
    unsigned queries;

    assert_status(TFW_STAGE_IDLE, 0u);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    assert_status(TFW_STAGE_RECEIVING, 0u);
    send(0u, 1000u);
    assert_status(TFW_STAGE_RECEIVING, 1000u);
    send(1000u, stream_len);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
    queries = psa_fwu_fake_calls(PSA_FWU_FAKE_QUERY);
    assert_status(TFW_STAGE_COMPLETE, stream_len);
    TEST_ASSERT_EQUAL_UINT(queries, psa_fwu_fake_calls(PSA_FWU_FAKE_QUERY));
    tfw_stage_init();
    assert_status(TFW_STAGE_IDLE, 0u);
}

static void test_a_service_error_fails_the_stage_and_drops_the_candidate(void)
{
    /* BEGIN: each call it makes after its query. */
    psa_fwu_fake_fail(PSA_FWU_FAKE_START, PSA_ERROR_BAD_STATE);
    assert_failed(TFW_ERR_BAD_STATE, begin(stream_len));
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    psa_fwu_fake_fail(PSA_FWU_FAKE_CANCEL, PSA_ERROR_STORAGE_FAILURE);
    assert_failed(TFW_ERR_INTERNAL, begin(stream_len));

    /* A clean that fails is not followed by a start; the retry cleans. */
    fresh();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    psa_fwu_fake_fail(PSA_FWU_FAKE_CLEAN, PSA_ERROR_STORAGE_FAILURE);
    assert_failed(TFW_ERR_INTERNAL, begin(stream_len));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_START));

    /* DATA: the write leaves the component WRITING, or FAILED. */
    fresh();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    psa_fwu_fake_fail(PSA_FWU_FAKE_WRITE, PSA_ERROR_STORAGE_FAILURE);
    assert_failed(TFW_ERR_INTERNAL, data(0u, 0u, FRAME));
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    psa_fwu_fake_fail(PSA_FWU_FAKE_WRITE, PSA_ERROR_INVALID_SIGNATURE);
    assert_failed(TFW_ERR_CRYPTO, data(0u, 0u, FRAME));

    /* END: the first piece, so no second one follows, and the finish. */
    fresh();
    upload();
    psa_fwu_fake_fail(PSA_FWU_FAKE_WRITE, PSA_ERROR_STORAGE_FAILURE);
    assert_failed(TFW_ERR_INTERNAL, end());
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_FINISH));
    upload();
    psa_fwu_fake_fail(PSA_FWU_FAKE_FINISH, PSA_ERROR_INVALID_SIGNATURE);
    assert_failed(TFW_ERR_CRYPTO, end());

    /* The hash, at each of its calls. */
    fresh();
    hash_begin_st = TFW_ERR_INTERNAL;
    assert_failed(TFW_ERR_INTERNAL, begin(stream_len));
    fresh();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    hash_add_st = TFW_ERR_INTERNAL;
    assert_failed(TFW_ERR_INTERNAL, data(0u, 0u, FRAME));
    fresh();
    upload();
    hash_end_st = TFW_ERR_INTERNAL;
    assert_failed(TFW_ERR_INTERNAL, end());
    fresh();

    /* The next session is whole. */
    upload();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
    assert_staged(IMAGE_LEN);
}

static void test_a_refusal_whose_cleanup_fails_reports_the_cleanup(void)
{
    static const struct {
        psa_fwu_fake_call_t call;
        uint8_t             left;
    } step[] = { { PSA_FWU_FAKE_QUERY,  PSA_FWU_WRITING },
                 { PSA_FWU_FAKE_CANCEL, PSA_FWU_WRITING },
                 { PSA_FWU_FAKE_CLEAN,  PSA_FWU_FAILED } };

    for (size_t i = 0u; i < sizeof step / sizeof step[0]; i++) {
        fresh();
        trailer.board_id = (uint8_t)(TFW_BOARD_ID + 1u);
        seal();
        upload();
        /* Not the trailer's TFW_ERR_UNSUPPORTED: the staged bytes are there. */
        psa_fwu_fake_fail(step[i].call, PSA_ERROR_STORAGE_FAILURE);
        TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, end());
        TEST_ASSERT_EQUAL_UINT8(step[i].left, psa_fwu_fake_state());
        assert_status(TFW_STAGE_FAILED, stream_len);

        /* Failed while they are: a BEGIN the service does not answer. */
        psa_fwu_fake_fail(PSA_FWU_FAKE_QUERY, PSA_ERROR_STORAGE_FAILURE);
        TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, begin(stream_len));
        TEST_ASSERT_EQUAL_UINT8(step[i].left, psa_fwu_fake_state());
        assert_status(TFW_STAGE_FAILED, stream_len);
        TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BUSY, data(0u, 0u, 1u));
        TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BUSY, end());
        TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_FINISH));

        /* The BEGIN that drops them starts a whole session. */
        compose(IMAGE_LEN, IMAGE_LEN);
        upload();
        TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
        assert_staged(IMAGE_LEN);
    }
}

static void test_activate_installs_only_after_the_gate(void)
{
    sign_activate(trailer.measurement, VERSION, 0u);

    /* Not before OTA_END, whatever is authorized. */
    upload();
    send_auth();
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, activate(0u));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));

    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
    send_auth();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, activate(0u));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));
    TEST_ASSERT_EQUAL_UINT8(PSA_FWU_STAGED, psa_fwu_fake_state());
    assert_staged(IMAGE_LEN);

    /* A retry whose reply was lost, then a new attempt and a new session. */
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, activate(0u));
    send_auth();
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, activate(0u));
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, activate(0u));
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, tfw_stage_authorize(auth, 0u));
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, tfw_stage_activate());
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, begin(stream_len));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));
    TEST_ASSERT_EQUAL_UINT8(PSA_FWU_STAGED, psa_fwu_fake_state());
}

static void test_activate_without_authorization_is_refused(void)
{
    stage();
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_AUTH_REQUIRED, activate(0u));
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, tfw_stage_activate());
    assert_still_staged();

    /* One that another command followed. */
    sign_activate(trailer.measurement, VERSION, 0u);
    send_auth();
    last = TFW_CMD_OTA_STATUS;
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_AUTH_REQUIRED, activate(0u));
    assert_still_staged();

    /* The image is still there for its own. */
    send_auth();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, activate(0u));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));
}

static void test_activate_refuses_an_authorization_for_another_image_or_mode(void)
{
    uint8_t other[TFW_BOOT_MEASURE_LEN];

    memcpy(other, trailer.measurement, sizeof other);
    other[0] ^= 0x01u;
    stage();
    for (unsigned i = 0u; i < 4u; i++) {
        switch (i) {
        case 0u: sign_activate(other, VERSION, 0u);                    break;
        case 1u: sign_activate(trailer.measurement, VERSION + 1u, 0u); break;
        case 2u: sign_activate(trailer.measurement, VERSION, 1u);      break;
        default: /* another key's */
            priv[0] ^= 0x01u;
            sign_activate(trailer.measurement, VERSION, 0u);
            priv[0] ^= 0x01u;
            break;
        }
        send_auth();
        TEST_ASSERT_EQUAL_HEX8(TFW_ERR_CRYPTO, activate(0u));
        assert_still_staged();
        /* It is used up. */
        TEST_ASSERT_EQUAL_HEX8(TFW_ERR_AUTH_REQUIRED, activate(0u));
    }

    /* Its own mode does not help the one for mode 1, which has no reset yet. */
    sign_activate(trailer.measurement, VERSION, 1u);
    send_auth();
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_UNSUPPORTED, activate(1u));
    send_auth();
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_RANGE, activate(2u));
    assert_still_staged();

    /* A refused authorization takes back one that was accepted. */
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, tfw_stage_authorize(auth, 1u));
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_CRYPTO, tfw_stage_authorize(auth, 0u));
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, tfw_stage_activate());
    assert_still_staged();

    /* So does a new upload, of the same image even. */
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, tfw_stage_authorize(auth, 1u));
    stage();
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, tfw_stage_activate());
    assert_still_staged();
}

static void test_activate_refuses_a_bad_trailer_signature_and_installs_nothing(void)
{
    /* OTA_END does not read the signature: only the gate does. */
    stream[stream_len - TFW_BOOT_TRAILER_LEN + TFW_BOOT_TR_SIGNATURE] ^= 0x01u;
    assert_activate_refuses(TFW_ERR_CRYPTO);
}

static void test_activate_refuses_a_bad_manifest_and_installs_nothing(void)
{
    uint8_t  other[TFW_SUIT_ID_LEN];
    uint32_t room;

    /* The manifest's last byte, after its signature. */
    stream[IMAGE_LEN + 1u + tfw_boot_rd_u16(&stream[IMAGE_LEN])] ^= 0x01u;
    assert_activate_refuses(TFW_ERR_CRYPTO);

    /* A signed one for another board. */
    memcpy(other, CLASS, sizeof other);
    other[0] ^= 0x01u;
    (void)put_envelope(IMAGE_LEN, other);
    assert_activate_refuses(TFW_ERR_UNSUPPORTED);

    /* None: erased padding, a length of 0, one past the largest envelope, and
     * one that runs into the trailer. */
    tfw_boot_wr_u16(&stream[IMAGE_LEN], 0xFFFFu);
    assert_activate_refuses(TFW_ERR_RANGE);
    tfw_boot_wr_u16(&stream[IMAGE_LEN], 0u);
    assert_activate_refuses(TFW_ERR_RANGE);
    tfw_boot_wr_u16(&stream[IMAGE_LEN], TFW_SUIT_ENVELOPE_MAX + 1u);
    assert_activate_refuses(TFW_ERR_RANGE);
    room = stream_len - TFW_BOOT_TRAILER_LEN - IMAGE_LEN - 2u;
    TEST_ASSERT_LESS_THAN_UINT32(TFW_SUIT_ENVELOPE_MAX, room);
    tfw_boot_wr_u16(&stream[IMAGE_LEN], (uint16_t)(room + 1u));
    assert_activate_refuses(TFW_ERR_RANGE);
}

static void test_activate_refuses_an_image_with_no_room_for_a_manifest(void)
{
    /* The image and the trailer fill the stream, but for one byte. */
    const uint32_t len = 20u * PAGE - TFW_BOOT_TRAILER_LEN - 1u;

    compose(len, len);
    stream_len = 20u * PAGE;
    seal();
    assert_activate_refuses(TFW_ERR_RANGE);
}

static void test_activate_holds_the_image_to_the_floor(void)
{
    sign_activate(trailer.measurement, VERSION, 0u);

    /* Raised since OTA_END. */
    stage();
    floor_version = VERSION + 1u;
    send_auth();
    assert_failed(TFW_ERR_PROTECTED_REGION, activate(0u));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));

    /* One that cannot be read is not 0. */
    fresh();
    stage();
    floor_st = TFW_ERR_BUSY;
    send_auth();
    assert_failed(TFW_ERR_BUSY, activate(0u));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));
}

static void test_activate_reports_an_install_the_service_refused(void)
{
    stage();
    sign_activate(trailer.measurement, VERSION, 0u);
    send_auth();
    psa_fwu_fake_fail(PSA_FWU_FAKE_INSTALL, PSA_ERROR_INVALID_SIGNATURE);
    assert_failed(TFW_ERR_CRYPTO, activate(0u));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));
    /* It is no pending install: no retry is answered for it. */
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_AUTH_REQUIRED, activate(0u));
}

static void test_a_reset_before_activate_drops_the_candidate(void)
{
    stage();
    sign_activate(trailer.measurement, VERSION, 0u);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, tfw_stage_authorize(auth, 0u));

    tfw_stage_init();
    TEST_ASSERT_EQUAL_UINT8(PSA_FWU_READY, psa_fwu_fake_state());
    assert_status(TFW_STAGE_IDLE, 0u);
    assert_staged(0u);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, tfw_stage_activate());
    send_auth();
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, activate(0u));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));

    /* The same image is uploaded and authorized again. */
    stage();
    send_auth();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, activate(0u));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));

    /* After the reset that installs it, no retry is answered. */
    tfw_stage_init();
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_AUTH_REQUIRED, activate(0u));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_begin_starts_the_component);
    RUN_TEST(test_begin_refuses_a_length_out_of_range);
    RUN_TEST(test_begin_refuses_a_partial_page);
    RUN_TEST(test_begin_drops_a_left_over_candidate);
    RUN_TEST(test_init_reports_a_left_over_it_cannot_drop);
    RUN_TEST(test_begin_budget_per_boot);
    RUN_TEST(test_begin_with_a_failed_query_keeps_the_upload);
    RUN_TEST(test_data_is_written_in_order_and_the_tail_is_held);
    RUN_TEST(test_data_out_of_order_is_refused);
    RUN_TEST(test_data_that_fails_is_not_counted);
    RUN_TEST(test_end_writes_the_image_part_of_the_tail_and_finishes);
    RUN_TEST(test_end_accepts_a_trailer_that_describes_the_image);
    RUN_TEST(test_end_refuses_another_boards_trailer);
    RUN_TEST(test_end_refuses_a_version_below_the_floor);
    RUN_TEST(test_end_refuses_a_measurement_that_is_not_the_images);
    RUN_TEST(test_end_refuses_a_length_that_is_not_the_images);
    RUN_TEST(test_end_refuses_a_version_that_is_not_mcuboots_counter);
    RUN_TEST(test_status_reports_state_and_received);
    RUN_TEST(test_a_service_error_fails_the_stage_and_drops_the_candidate);
    RUN_TEST(test_a_refusal_whose_cleanup_fails_reports_the_cleanup);
    RUN_TEST(test_activate_installs_only_after_the_gate);
    RUN_TEST(test_activate_without_authorization_is_refused);
    RUN_TEST(test_activate_refuses_an_authorization_for_another_image_or_mode);
    RUN_TEST(test_activate_refuses_a_bad_trailer_signature_and_installs_nothing);
    RUN_TEST(test_activate_refuses_a_bad_manifest_and_installs_nothing);
    RUN_TEST(test_activate_refuses_an_image_with_no_room_for_a_manifest);
    RUN_TEST(test_activate_holds_the_image_to_the_floor);
    RUN_TEST(test_activate_reports_an_install_the_service_refused);
    RUN_TEST(test_a_reset_before_activate_drops_the_candidate);
    return UNITY_END();
}
