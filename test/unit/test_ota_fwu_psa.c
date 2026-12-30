/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The stager over the PSA Firmware Update API (src/tz/ota_fwu_psa.c, #1692)
 * against the fake service (test/mock/psa_fwu_fake.c), which holds the
 * specification's state machine and the bytes written, and the fake storage
 * (test/mock/psa_its_fake.c), which holds the update record over a reset.
 *
 * The oracle is the command mapping of the row: BEGIN empties the component
 * and starts it, DATA writes what lies before the tail window and nothing of
 * the window, END holds the trailer against the image, the board and the floor,
 * and writes the image's rest and nothing of the envelope, the padding or the
 * trailer, ACTIVATE installs only what an authorization, the trailer's
 * signature and the manifest all name, and a session that fails leaves the
 * component READY. After a reset INFO tells what became of the install, and
 * CONFIRM ends a trial, over an authorization for the image that runs. The
 * stream is composed here as the row lays it out, its trailer by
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
#include "ota_trial.h"
#include "psa_fwu_fake.h"
#include "psa_its_fake.h"
#include "sha256.h"
#include "suit.h"
#include "uECC.h"
#include "emit.h"
#include "update_request.h"
#include "../../src/tz/mcuboot_image.h"
#include "../../src/tz/ota_fwu_psa.h"
#include "../../src/tz/ota_fwu_record.h"

#define PAGE         256u
/* An image whose length is off the write alignment, and whose rest at OTA_END
 * is larger than one psa_fwu_write. */
#define IMAGE_LEN    5003u
#define ALIGN        (1u << PSA_FWU_LOG2_WRITE_ALIGN)
/* A frame's bytes, off the write alignment too. */
#define FRAME        59u
/* The image's version, and so its security counter; and that of the image that
 * runs when a test starts. */
#define VERSION      7u
#define RUNNING      5u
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
 * project's own SHA-256. Each call fails while its status is set. */
static tfw_sha256_t hash;
static tfw_status_t hash_begin_st;
static tfw_status_t hash_add_st;
static tfw_status_t hash_end_st;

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
/* The version compose() gives the image, in all its places. */
static uint32_t           version;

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

/* The version in the image's header: number as major, minor and revision. */
static void put_header_version(uint32_t number, uint32_t build)
{
    uint8_t *p = &stream[TFW_MCUBOOT_HDR_VERSION];

    p[0] = (uint8_t)(number >> 24);
    p[1] = (uint8_t)(number >> 16);
    tfw_boot_wr_u16(&p[2], (uint16_t)number);
    tfw_boot_wr_u32(&stream[TFW_MCUBOOT_HDR_BUILD], build);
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
    put_header_version(version, 0u);
    put_tlv(prot_at, TFW_MCUBOOT_TLV_PROT_MAGIC, PROT_LEN);
    put_tlv(prot_at + TFW_MCUBOOT_TLV_LEN, TFW_MCUBOOT_TLV_SEC_CNT, 4u);
    tfw_boot_wr_u32(&stream[prot_at + 2u * TFW_MCUBOOT_TLV_LEN], version);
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
    mn = tfw_suit_emit_manifest(man, sizeof man, digest, image_len, version, VENDOR, class_id);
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
    trailer.image_version = version;
    trailer.image_len     = trailer_image_len;
    trailer.board_id      = (uint8_t)TFW_BOARD_ID;
    tfw_sha256(stream, (uint16_t)trailer_image_len, trailer.measurement);
    seal();
}

/* OTA_INFO's, the longest. */
#define INFO_LEN 44u
static uint8_t      reply[INFO_LEN];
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

/* A new boot of the image RUNNING, with an empty component and no record, and
 * the whole stream of an image. */
static void fresh(void)
{
    psa_fwu_fake_reset();
    psa_fwu_fake_set_version(RUNNING);
    psa_its_fake_reset();
    hash_begin_st = TFW_OK;
    hash_add_st   = TFW_OK;
    hash_end_st   = TFW_OK;
    version       = VERSION;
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
static void sign_activate(const uint8_t measurement[TFW_BOOT_MEASURE_LEN], uint32_t v,
                          uint8_t mode)
{
    uint8_t tbs[TFW_BOOT_COSE_ACTIVATE_MAX];

    sign(tbs, tfw_boot_cose_activate(tbs, measurement, v, mode), auth);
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

/* The stream of an image of version v. */
static void compose_version(uint32_t v)
{
    version = v;
    compose(IMAGE_LEN, IMAGE_LEN);
}

/* An image of version v staged, and its install answered with want. */
static void install(uint32_t v, tfw_status_t want)
{
    compose_version(v);
    stage();
    sign_activate(trailer.measurement, v, 0u);
    send_auth();
    TEST_ASSERT_EQUAL_HEX8(want, activate(0u));
}

/* A reset, at which MCUboot starts a staged image or refuses it. */
static void reset(uint8_t starts)
{
    psa_fwu_fake_reboot(starts);
    (void)tfw_ota_auth_take();
    tfw_ota_auth_settle();
    last    = 0u;
    last_ok = 0u;
    tfw_stage_init();
}

/* An image of version VERSION on its trial, over the image RUNNING. */
static void start_trial(void)
{
    install(VERSION, TFW_OK);
    reset(1u);
    TEST_ASSERT_EQUAL_UINT8(PSA_FWU_TRIAL, psa_fwu_fake_state());
}

static void sign_confirm(const uint8_t measurement[TFW_BOOT_MEASURE_LEN], uint32_t v)
{
    uint8_t tbs[TFW_BOOT_COSE_CONFIRM_MAX];

    sign(tbs, tfw_boot_cose_confirm(tbs, measurement, v), auth);
}

static tfw_status_t confirm(void)
{
    tfw_status_t st = run(tfw_otactl_cmd_confirm, NULL, 0u);

    last    = TFW_CMD_OTA_CONFIRM;
    last_ok = st == TFW_OK;
    return st;
}

/* The authorized confirm of the image the stream holds. */
static tfw_status_t confirm_running(void)
{
    sign_confirm(trailer.measurement, version);
    send_auth();
    return confirm();
}

static tfw_status_t info(uint8_t slot)
{
    return run(tfw_otactl_cmd_info, &slot, 1u);
}

/* OTA_INFO's whole reply; no measurement is 32 zero bytes. */
static void assert_info(uint8_t slot, uint8_t flags, uint32_t floor, uint8_t state, uint32_t v,
                        const uint8_t *measurement)
{
    uint8_t want[INFO_LEN];

    memset(want, 0, sizeof want);
    want[0] = 2u;
    want[2] = flags;
    put_u32(&want[3], floor);
    want[7] = state;
    put_u32(&want[8], v);
    if (measurement != NULL) {
        memcpy(&want[12], measurement, TFW_BOOT_MEASURE_LEN);
    }
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, info(slot));
    TEST_ASSERT_EQUAL_UINT8(sizeof want, tfw_writer_len(&reply_w));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, reply, sizeof want);
}

static void assert_floor(uint32_t want)
{
    uint32_t floor = ~want;

    TEST_ASSERT_EQUAL_HEX8(TFW_OK, tfw_fwu_floor(&floor));
    TEST_ASSERT_EQUAL_HEX32(want, floor);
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
    /* It was not asked, so the failure is still set. */
    psa_fwu_fake_fail(PSA_FWU_FAKE_QUERY, PSA_SUCCESS);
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
    psa_fwu_fake_set_version(VERSION);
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
    psa_fwu_fake_set_version(VERSION + 1u);
    assert_end_refuses(TFW_ERR_PROTECTED_REGION);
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

    /* There is no mode 2, whatever is authorized. */
    sign_activate(trailer.measurement, VERSION, 1u);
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
    psa_fwu_fake_set_version(VERSION + 1u);
    send_auth();
    assert_failed(TFW_ERR_PROTECTED_REGION, activate(0u));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));

    /* One that cannot be read is not 0. */
    fresh();
    stage();
    send_auth();
    psa_fwu_fake_fail(PSA_FWU_FAKE_QUERY, PSA_ERROR_STORAGE_FAILURE);
    assert_failed(TFW_ERR_INTERNAL, activate(0u));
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

    reset(1u);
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
    reset(1u);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_AUTH_REQUIRED, activate(0u));
}

static void test_the_floor_is_the_running_images_number(void)
{
    /* Every byte of it, with no record. */
    psa_fwu_fake_set_version(0x12345678ul);
    assert_floor(0x12345678ul);
    assert_info(0u, 0u, 0x12345678ul, TFW_BOOT_STATE_GOOD, 0x12345678ul, NULL);

    /* What the record says of another image does not count. */
    fresh();
    start_trial();
    psa_fwu_fake_set_version(VERSION + 2u);
    psa_fwu_fake_set_state(PSA_FWU_READY);
    tfw_stage_init();
    assert_floor(VERSION + 2u);
    assert_info(0u, 0u, VERSION + 2u, TFW_BOOT_STATE_GOOD, VERSION + 2u, NULL);
}

static void test_the_floor_in_a_trial_is_the_earlier_images(void)
{
    start_trial();
    assert_floor(RUNNING);
    assert_info(0u, 0x04u, RUNNING, TFW_BOOT_STATE_TRIAL, VERSION, trailer.measurement);
    /* An install that waits for its reset raises none either. */
    fresh();
    install(VERSION, TFW_OK);
    assert_floor(RUNNING);
}

static void test_the_floor_moves_at_confirm(void)
{
    start_trial();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, confirm_running());
    assert_floor(VERSION);
    assert_info(0u, 0u, VERSION, TFW_BOOT_STATE_GOOD, VERSION, trailer.measurement);
    reset(1u);
    assert_floor(VERSION);

    /* The image before it no longer goes in. */
    compose_version(RUNNING);
    upload();
    assert_failed(TFW_ERR_PROTECTED_REGION, end());
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));
}

static void test_a_floor_that_cannot_be_read_is_an_error(void)
{
    uint32_t floor;

    /* The running image's number. */
    psa_fwu_fake_fail(PSA_FWU_FAKE_QUERY, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, tfw_fwu_floor(&floor));
    psa_fwu_fake_fail(PSA_FWU_FAKE_QUERY, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, info(0u));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_writer_len(&reply_w));
    upload();
    psa_fwu_fake_fail(PSA_FWU_FAKE_QUERY, PSA_ERROR_STORAGE_FAILURE);
    assert_failed(TFW_ERR_INTERNAL, end());
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_FINISH));

    /* The record, at the start and at each command that needs it. */
    fresh();
    start_trial();
    psa_its_fake_fail(PSA_ITS_FAKE_GET, PSA_ERROR_STORAGE_FAILURE);
    tfw_stage_init();
    psa_its_fake_fail(PSA_ITS_FAKE_GET, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, tfw_fwu_floor(&floor));
    psa_its_fake_fail(PSA_ITS_FAKE_GET, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, info(0u));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_writer_len(&reply_w));
    psa_its_fake_fail(PSA_ITS_FAKE_GET, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, confirm_running());
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_ACCEPT));
    psa_its_fake_fail(PSA_ITS_FAKE_GET, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_ota_trial_on());
    /* It is read when it can be. */
    assert_floor(RUNNING);
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_ota_trial_on());

    fresh();
    psa_its_fake_fail(PSA_ITS_FAKE_GET, PSA_ERROR_STORAGE_FAILURE);
    tfw_stage_init();
    upload();
    psa_its_fake_fail(PSA_ITS_FAKE_GET, PSA_ERROR_STORAGE_FAILURE);
    assert_failed(TFW_ERR_INTERNAL, end());
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_FINISH));
}

static void test_end_accepts_a_version_equal_to_the_floor(void)
{
    psa_fwu_fake_set_version(VERSION);
    stage();
    assert_status(TFW_STAGE_COMPLETE, stream_len);
    assert_staged(IMAGE_LEN);
}

static void test_end_refuses_a_header_version_that_is_not_the_one_number(void)
{
    static const struct {
        uint32_t number;
        uint32_t build;
    } header[] = { { VERSION + 1u, 0u },
                   { 0x00010000ul + VERSION, 0u },
                   { 0x01000000ul + VERSION, 0u },
                   { VERSION, 1u } };

    for (size_t i = 0u; i < sizeof header / sizeof header[0]; i++) {
        put_header_version(header[i].number, header[i].build);
        tfw_sha256(stream, IMAGE_LEN, trailer.measurement);
        seal();
        assert_end_refuses(TFW_ERR_PROTECTED_REGION);
    }
}

static void test_end_refuses_a_step_past_the_limit(void)
{
    compose_version(RUNNING + TFW_BOOT_FLOOR_MAX_STEP + 1u);
    assert_end_refuses(TFW_ERR_RANGE);
    compose_version(RUNNING + TFW_BOOT_FLOOR_MAX_STEP);
    stage();
}

static void test_end_refuses_a_version_the_counter_cannot_hold(void)
{
    psa_fwu_fake_set_version(TFW_FWU_COUNTER_MAX);
    compose_version(TFW_FWU_COUNTER_MAX + 1u);
    assert_end_refuses(TFW_ERR_RANGE);
    psa_fwu_fake_set_version(TFW_FWU_COUNTER_MAX - 1u);
    compose_version(TFW_FWU_COUNTER_MAX);
    stage();
}

/* The stored record's phase, or 0 with none stored. */
static uint8_t stored_phase(void)
{
    size_t         len;
    const uint8_t *p = psa_its_fake_object(&len);

    return p == NULL ? 0u : p[1];
}

static void test_activate_writes_the_record_before_the_install(void)
{
    size_t         len;
    const uint8_t *p;

    /* The install and the removal of its record both fail, so what was stored
     * when psa_fwu_install was called is still there. */
    compose_version(VERSION);
    stage();
    sign_activate(trailer.measurement, VERSION, 0u);
    send_auth();
    psa_fwu_fake_fail(PSA_FWU_FAKE_INSTALL, PSA_ERROR_INVALID_SIGNATURE);
    psa_its_fake_fail(PSA_ITS_FAKE_REMOVE, PSA_ERROR_STORAGE_FAILURE);
    assert_failed(TFW_ERR_INTERNAL, activate(0u));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));
    p = psa_its_fake_object(&len);
    TEST_ASSERT_NOT_NULL(p);
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_INSTALLED, p[1]);
    TEST_ASSERT_EQUAL_UINT32(VERSION, tfw_boot_rd_u32(&p[2]));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(trailer.measurement, &p[6], TFW_BOOT_MEASURE_LEN);
    TEST_ASSERT_EQUAL_UINT32(RUNNING, tfw_boot_rd_u32(&p[38]));
    TEST_ASSERT_EACH_EQUAL_HEX8(0u, &p[42], TFW_BOOT_MEASURE_LEN);

    /* Nothing of an image the gate refuses. */
    fresh();
    stream[stream_len - TFW_BOOT_TRAILER_LEN + TFW_BOOT_TR_SIGNATURE] ^= 0x01u;
    stage();
    sign_activate(trailer.measurement, VERSION, 0u);
    send_auth();
    assert_failed(TFW_ERR_CRYPTO, activate(0u));
    TEST_ASSERT_EQUAL_UINT(0u, psa_its_fake_calls(PSA_ITS_FAKE_SET));
}

static void test_activate_installs_nothing_when_the_record_fails(void)
{
    stage();
    sign_activate(trailer.measurement, VERSION, 0u);
    send_auth();
    psa_its_fake_fail(PSA_ITS_FAKE_SET, PSA_ERROR_STORAGE_FAILURE);
    assert_failed(TFW_ERR_INTERNAL, activate(0u));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_NONE, stored_phase());
    assert_info(0u, 0u, RUNNING, TFW_BOOT_STATE_GOOD, RUNNING, NULL);
    /* It is no pending install. */
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_AUTH_REQUIRED, activate(0u));

    /* The report of the update before it stands. */
    fresh();
    start_trial();
    reset(1u);
    stage();
    sign_activate(trailer.measurement, VERSION, 0u);
    send_auth();
    psa_its_fake_fail(PSA_ITS_FAKE_SET, PSA_ERROR_STORAGE_FAILURE);
    assert_failed(TFW_ERR_INTERNAL, activate(0u));
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_FELL_BACK, stored_phase());
    assert_info(0u, 0x01u, RUNNING, TFW_BOOT_STATE_GOOD, RUNNING, NULL);
}

static void test_a_refused_install_puts_the_record_back(void)
{
    uint8_t        before[PSA_ITS_FAKE_MAX];
    uint8_t        measurement[TFW_BOOT_MEASURE_LEN];
    size_t         len;
    size_t         got;
    const uint8_t *p;

    /* None. */
    psa_fwu_fake_fail(PSA_FWU_FAKE_INSTALL, PSA_ERROR_INVALID_SIGNATURE);
    install(VERSION, TFW_ERR_CRYPTO);
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_NONE, stored_phase());

    /* A fallback's, which the host still reads. */
    fresh();
    start_trial();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, confirm_running());
    memcpy(measurement, trailer.measurement, sizeof measurement);
    install(VERSION + 1u, TFW_OK);
    reset(1u);
    reset(1u);
    p = psa_its_fake_object(&len);
    TEST_ASSERT_NOT_NULL(p);
    memcpy(before, p, len);
    psa_fwu_fake_fail(PSA_FWU_FAKE_INSTALL, PSA_ERROR_INVALID_SIGNATURE);
    install(VERSION + 2u, TFW_ERR_CRYPTO);
    p = psa_its_fake_object(&got);
    TEST_ASSERT_NOT_NULL(p);
    TEST_ASSERT_EQUAL_UINT(len, got);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(before, p, len);
    assert_info(0u, 0x01u, VERSION, TFW_BOOT_STATE_GOOD, VERSION, measurement);
}

static void test_activate_takes_mode_1(void)
{
    stage();
    sign_activate(trailer.measurement, VERSION, 1u);
    send_auth();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, activate(1u));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));
    TEST_ASSERT_EQUAL_UINT8(PSA_FWU_STAGED, psa_fwu_fake_state());
    /* The reset after the reply is the client's. */
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_REQUEST_REBOOT));

    /* A retry has the pending mode. */
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, activate(0u));
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, activate(1u));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_INSTALL));
    fresh();
    install(VERSION, TFW_OK);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, activate(1u));
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, activate(0u));
}

static void test_a_trial_state_at_init_is_a_trial(void)
{
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_ota_trial_on());
    install(VERSION, TFW_OK);
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_ota_trial_on());
    reset(1u);
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_ota_trial_on());
    assert_status(TFW_STAGE_IDLE, 0u);
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_TRIAL, stored_phase());
    assert_info(0u, 0x04u, RUNNING, TFW_BOOT_STATE_TRIAL, VERSION, trailer.measurement);
    /* A service that is silent says no trial. */
    psa_fwu_fake_fail(PSA_FWU_FAKE_QUERY, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_ota_trial_on());

    /* The number the image before it had, too. */
    fresh();
    install(RUNNING, TFW_OK);
    reset(1u);
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_ota_trial_on());
    assert_info(0u, 0x04u, RUNNING, TFW_BOOT_STATE_TRIAL, RUNNING, trailer.measurement);
}

/* A trial of the image v that no OTA_ACTIVATE installed. */
static void assert_not_ours(uint32_t v)
{
    psa_fwu_fake_set_version(v);
    psa_fwu_fake_set_state(PSA_FWU_TRIAL);
    tfw_stage_init();
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_ota_trial_on());
    assert_info(0u, 0u, v, TFW_BOOT_STATE_GOOD, v, NULL);
    sign_confirm(trailer.measurement, v);
    send_auth();
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, confirm());
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_ACCEPT));
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_NONE, stored_phase());
}

static void test_a_trial_the_record_does_not_name_is_not_ours(void)
{
    assert_not_ours(VERSION);
    fresh();
    install(VERSION, TFW_OK);
    assert_not_ours(VERSION - 1u);
}

static void test_confirm_accepts_and_cleans(void)
{
    start_trial();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, confirm_running());
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_writer_len(&reply_w));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_ACCEPT));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_CLEAN));
    TEST_ASSERT_EQUAL_UINT8(PSA_FWU_READY, psa_fwu_fake_state());
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_CONFIRMED, stored_phase());
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_ota_trial_on());
    for (unsigned i = 0u; i < 2u; i++) {
        assert_info(0u, 0u, VERSION, TFW_BOOT_STATE_GOOD, VERSION, trailer.measurement);
        reset(1u);
    }

    /* The trial is over once the image is accepted, whatever fails after: the
     * clean, which the next BEGIN makes good, and the record's last phase,
     * which the next start does. */
    fresh();
    start_trial();
    psa_fwu_fake_fail(PSA_FWU_FAKE_CLEAN, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, confirm_running());
    TEST_ASSERT_EQUAL_UINT8(PSA_FWU_UPDATED, psa_fwu_fake_state());
    assert_info(0u, 0u, VERSION, TFW_BOOT_STATE_GOOD, VERSION, trailer.measurement);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));

    /* The accept fails: the trial goes on, and a second confirm ends it. The
     * write of the last phase fails there. */
    fresh();
    start_trial();
    psa_fwu_fake_fail(PSA_FWU_FAKE_ACCEPT, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, confirm_running());
    assert_info(0u, 0x04u, RUNNING, TFW_BOOT_STATE_TRIAL, VERSION, trailer.measurement);
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_CONFIRMING, stored_phase());
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, confirm_running());
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_CONFIRMED, stored_phase());

    /* A reset right after the accept, before that phase is written. */
    fresh();
    start_trial();
    psa_fwu_fake_fail(PSA_FWU_FAKE_ACCEPT, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, confirm_running());
    TEST_ASSERT_EQUAL_INT(PSA_SUCCESS, psa_fwu_accept());
    /* The service says that no trial is on, whatever the record says. */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_ota_trial_on());
    assert_floor(VERSION);
    reset(1u);
    assert_info(0u, 0u, VERSION, TFW_BOOT_STATE_GOOD, VERSION, trailer.measurement);

    /* No accept without the record of it. */
    fresh();
    start_trial();
    psa_its_fake_fail(PSA_ITS_FAKE_SET, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, confirm_running());
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_ACCEPT));
    assert_info(0u, 0x04u, RUNNING, TFW_BOOT_STATE_TRIAL, VERSION, trailer.measurement);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, confirm_running());
}

static void test_confirm_needs_authorization_and_a_trial(void)
{
    uint8_t other[TFW_BOOT_MEASURE_LEN];

    /* No trial: before an install, and before its reset. */
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, confirm_running());
    install(VERSION, TFW_OK);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, confirm_running());
    reset(1u);

    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_AUTH_REQUIRED, confirm());
    memcpy(other, trailer.measurement, sizeof other);
    other[TFW_BOOT_MEASURE_LEN - 1u] ^= 0x01u;
    for (unsigned i = 0u; i < 4u; i++) {
        switch (i) {
        case 0u: sign_confirm(other, VERSION);                         break;
        case 1u: sign_confirm(trailer.measurement, RUNNING);           break;
        case 2u: sign_activate(trailer.measurement, VERSION, 0u);      break;
        default: /* another key's */
            priv[0] ^= 0x01u;
            sign_confirm(trailer.measurement, VERSION);
            priv[0] ^= 0x01u;
            break;
        }
        send_auth();
        TEST_ASSERT_EQUAL_HEX8(TFW_ERR_CRYPTO, confirm());
        /* It is used up. */
        TEST_ASSERT_EQUAL_HEX8(TFW_ERR_AUTH_REQUIRED, confirm());
    }
    TEST_ASSERT_EQUAL_UINT(0u, psa_fwu_fake_calls(PSA_FWU_FAKE_ACCEPT));
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_TRIAL, stored_phase());
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_ota_trial_on());

    /* And none after it is over. */
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, confirm_running());
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, confirm_running());
}

static void test_a_reverted_trial_reports_fell_back(void)
{
    uint8_t measurement[TFW_BOOT_MEASURE_LEN];

    start_trial();
    reset(1u);
    assert_info(0u, 0x01u, RUNNING, TFW_BOOT_STATE_GOOD, RUNNING, NULL);
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_ota_trial_on());

    /* Back to an image an OTA_ACTIVATE installed, whose measurement is known. */
    fresh();
    start_trial();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, confirm_running());
    memcpy(measurement, trailer.measurement, sizeof measurement);
    install(VERSION + 1u, TFW_OK);
    assert_info(0u, 0u, VERSION, TFW_BOOT_STATE_GOOD, VERSION, measurement);
    reset(1u);
    assert_info(0u, 0x04u, VERSION, TFW_BOOT_STATE_TRIAL, VERSION + 1u, trailer.measurement);
    reset(1u);
    assert_info(0u, 0x01u, VERSION, TFW_BOOT_STATE_GOOD, VERSION, measurement);
}

static void test_a_refused_image_reports_refused(void)
{
    install(VERSION, TFW_OK);
    reset(0u);
    assert_info(0u, 0x03u, RUNNING, TFW_BOOT_STATE_GOOD, RUNNING, NULL);
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_ota_trial_on());
}

static void test_the_report_stays_until_the_next_activate(void)
{
    for (uint8_t starts = 0u; starts <= 1u; starts++) {
        const uint8_t flags = starts != 0u ? 0x01u : 0x03u;

        fresh();
        install(VERSION, TFW_OK);
        reset(starts);
        reset(starts);
        for (unsigned i = 0u; i < 3u; i++) {
            assert_info(0u, flags, RUNNING, TFW_BOOT_STATE_GOOD, RUNNING, NULL);
            reset(1u);
        }
        /* Over an upload too, one that END refuses and one it takes. */
        compose_version(RUNNING - 1u);
        upload();
        assert_failed(TFW_ERR_PROTECTED_REGION, end());
        assert_info(0u, flags, RUNNING, TFW_BOOT_STATE_GOOD, RUNNING, NULL);
        compose_version(VERSION);
        stage();
        assert_info(0u, flags, RUNNING, TFW_BOOT_STATE_GOOD, RUNNING, NULL);
        sign_activate(trailer.measurement, VERSION, 0u);
        send_auth();
        TEST_ASSERT_EQUAL_HEX8(TFW_OK, activate(0u));
        assert_info(0u, 0u, RUNNING, TFW_BOOT_STATE_GOOD, RUNNING, NULL);
    }
}

static void test_info_reports_floor_version_measurement_and_flags(void)
{
    TEST_ASSERT_EQUAL_UINT8(2u, tfw_update_slots());
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_RANGE, info(2u));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_writer_len(&reply_w));

    /* The staged image's slot follows OTA_STATUS, and names an image once it is
     * whole. */
    assert_info(0u, 0u, RUNNING, TFW_BOOT_STATE_GOOD, RUNNING, NULL);
    assert_info(1u, 0u, RUNNING, TFW_STAGE_IDLE, 0u, NULL);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
    send(0u, stream_len);
    assert_info(1u, 0u, RUNNING, TFW_STAGE_RECEIVING, 0u, NULL);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, end());
    assert_info(1u, 0u, RUNNING, TFW_STAGE_COMPLETE, VERSION, trailer.measurement);
    assert_info(0u, 0u, RUNNING, TFW_BOOT_STATE_GOOD, RUNNING, NULL);
    sign_activate(trailer.measurement, VERSION, 0u);
    send_auth();
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, activate(0u));
    assert_info(1u, 0u, RUNNING, TFW_STAGE_COMPLETE, VERSION, trailer.measurement);

    /* The flags and the floor are the device's, in either slot's reply. */
    reset(1u);
    assert_info(0u, 0x04u, RUNNING, TFW_BOOT_STATE_TRIAL, VERSION, trailer.measurement);
    assert_info(1u, 0x04u, RUNNING, TFW_STAGE_IDLE, 0u, NULL);

    /* A session that failed. */
    fresh();
    compose_version(RUNNING - 1u);
    upload();
    assert_failed(TFW_ERR_PROTECTED_REGION, end());
    assert_info(1u, 0u, RUNNING, TFW_STAGE_FAILED, 0u, NULL);
}

static void test_begin_is_refused_during_a_trial(void)
{
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_stage_install_pending());
    install(VERSION, TFW_OK);
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_stage_install_pending());
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, begin(stream_len));
    reset(1u);
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_stage_install_pending());
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_BAD_STATE, begin(stream_len));
    TEST_ASSERT_EQUAL_UINT8(PSA_FWU_TRIAL, psa_fwu_fake_state());
    TEST_ASSERT_EQUAL_UINT(1u, psa_fwu_fake_calls(PSA_FWU_FAKE_START));

    TEST_ASSERT_EQUAL_HEX8(TFW_OK, confirm_running());
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, begin(stream_len));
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
    RUN_TEST(test_the_floor_is_the_running_images_number);
    RUN_TEST(test_the_floor_in_a_trial_is_the_earlier_images);
    RUN_TEST(test_the_floor_moves_at_confirm);
    RUN_TEST(test_a_floor_that_cannot_be_read_is_an_error);
    RUN_TEST(test_end_accepts_a_version_equal_to_the_floor);
    RUN_TEST(test_end_refuses_a_header_version_that_is_not_the_one_number);
    RUN_TEST(test_end_refuses_a_step_past_the_limit);
    RUN_TEST(test_end_refuses_a_version_the_counter_cannot_hold);
    RUN_TEST(test_activate_writes_the_record_before_the_install);
    RUN_TEST(test_activate_installs_nothing_when_the_record_fails);
    RUN_TEST(test_a_refused_install_puts_the_record_back);
    RUN_TEST(test_activate_takes_mode_1);
    RUN_TEST(test_a_trial_state_at_init_is_a_trial);
    RUN_TEST(test_a_trial_the_record_does_not_name_is_not_ours);
    RUN_TEST(test_confirm_accepts_and_cleans);
    RUN_TEST(test_confirm_needs_authorization_and_a_trial);
    RUN_TEST(test_a_reverted_trial_reports_fell_back);
    RUN_TEST(test_a_refused_image_reports_refused);
    RUN_TEST(test_the_report_stays_until_the_next_activate);
    RUN_TEST(test_info_reports_floor_version_measurement_and_flags);
    RUN_TEST(test_begin_is_refused_during_a_trial);
    return UNITY_END();
}
