/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE partition's non-secure client (#608 slice 5) end to end on host:
 * the fake psa_call below hands each call to the partition
 * (tfw_dice_partition_serve, through the PSA service fake), which runs the
 * DICE core over the soft provider. One binary runs client, partition, core
 * and provider.
 *
 * The three wire commands' replies have the layouts src/caps/attest.c,
 * alias.c and csr.c give them ([page][164][<=48 bytes], [page][total:2][<=60
 * bytes], 64 bytes of r||s) and carry the bytes the core answers for the same
 * input; a refusal of the core reaches the wire unchanged, a PSA framework
 * error is TFW_ERR_CRYPTO, and a page with nothing behind it is refused
 * without a call.
 */
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "unity.h"
#include "tfw/crypto.h"
#include "tfw/hal.h"
#include "tfw/protocol.h"
#include "tfw/reader.h"
#include "tfw/writer.h"
#include "sha256.h"
#include "psa/client.h"
#include "psa/service.h"
#include "psa_manifest/sid.h"
#include "tfw/dice_psa.h"
#include "../../src/core/app_runner.h"
#include "../../src/core/handoff.h"
#include "../../src/core/platform_id.h"
#include "../../src/tz/dice_core.h"
#include "../../src/tz/dice_crypto.h"
#include "../../src/tz/dice_client_psa.h"
#include "../../src/tz/tfm/dice_partition.h"

static uint8_t UDS[32];
static uint8_t CDI[32];
static uint8_t UEID[TFW_ATTEST_ID_LEN];
static uint8_t FW_HASH[32];
static uint8_t NONCE[32];

#define BOOT   0x01020304u
#define UPTIME 0x0A0B0C0Du

/* ---- the partition's own counter, clock and init status --------------------- */

uint32_t tfw_dice_partition_boot(void) { return BOOT; }
uint32_t tfw_dice_partition_uptime_ms(void) { return UPTIME; }
static tfw_status_t s_init_status;
tfw_status_t tfw_dice_partition_init_status(void) { return s_init_status; }

/* ---- alias.c's, attest.c's and csr.c's environment: not reached ------------- */

tfw_status_t tfw_crypto_pubkey(uint8_t out[64])
{
    (void)out;
    return TFW_ERR_UNSUPPORTED;
}
tfw_status_t tfw_crypto_sign(const uint8_t digest[32], uint8_t sig[64], uint8_t *alg)
{
    (void)digest;
    (void)sig;
    (void)alg;
    return TFW_ERR_UNSUPPORTED;
}
tfw_status_t tfw_crypto_sha256(const uint8_t *data, uint16_t len, uint8_t out[TFW_SHA256_LEN])
{
    tfw_sha256(data, len, out);
    return TFW_OK;
}
tfw_status_t tfw_crypto_counter(uint8_t idx, uint32_t *out)
{
    (void)idx;
    *out = 0u;
    return TFW_OK;
}
tfw_ms_t tfw_hal_millis(void) { return 0u; }
tfw_crypto_tier_t tfw_crypto_tier(void) { return TFW_CRYPTO_SOFTWARE; }
const uint8_t *tfw_platform_id_serial(void) { return UEID; }
const uint8_t *tfw_boot_handoff_measurement(void) { return FW_HASH; }
const uint8_t *tfw_boot_handoff_fw_hash(void) { return FW_HASH; }
tfw_status_t tfw_app_runner_evidence(uint8_t out[TFW_APP_EVIDENCE_LEN])
{
    (void)out;
    return TFW_ERR_UNSUPPORTED;
}

/* ---- the fake psa_call: the partition, in the same binary -------------------- */

static unsigned     s_calls;
static psa_handle_t s_handle;
static psa_status_t s_force;  /* PSA_SUCCESS: hand over; else answer this */
static uint8_t      s_short0; /* nonzero: out[0] comes back one byte short */

psa_status_t psa_call(psa_handle_t handle, int32_t type,
                      const psa_invec *in_vec, size_t in_len,
                      psa_outvec *out_vec, size_t out_len)
{
    psa_fake_msg_t m;
    psa_status_t   st = 0x7777;
    size_t         i;

    s_calls++;
    s_handle = handle;
    if (s_force != PSA_SUCCESS) {
        return s_force;
    }
    TEST_ASSERT_TRUE(in_len <= PSA_MAX_IOVEC && out_len <= PSA_MAX_IOVEC);
    memset(&m, 0, sizeof m);
    m.type = type;
    for (i = 0u; i < in_len; i++) {
        m.in[i]      = in_vec[i].base;
        m.in_size[i] = in_vec[i].len;
    }
    for (i = 0u; i < out_len; i++) {
        TEST_ASSERT_TRUE(out_vec[i].len <= PSA_FAKE_OUT_MAX);
        m.out_size[i] = out_vec[i].len;
    }
    psa_fake_post(&m);
    tfw_dice_partition_serve(1u);
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_replies(&st));
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_violations());
    for (i = 0u; i < out_len; i++) {
        size_t         n;
        const uint8_t *b = psa_fake_written((uint32_t)i, &n);

        if (i == 0u && s_short0 && n > 0u) {
            n--;
        }
        if (n > 0u) {
            memcpy(out_vec[i].base, b, n);
        }
        out_vec[i].len = n;  /* PSA: the bytes the service wrote */
    }
    return st;
}

/* ---- helpers ---------------------------------------------------------------- */

static void init_core(void)
{
    tfw_dice_inputs_t in = { UDS, CDI, UEID, FW_HASH, TFW_CRYPTO_SOFTWARE, 0u, NULL };

    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_init(&tfw_dice_crypto_soft, &in));
    s_init_status = TFW_OK;
}

typedef tfw_status_t (*cmd_t)(tfw_reader_t *r, tfw_writer_t *w);

/* Runs one wire command; *n the reply's length. */
static tfw_status_t run(cmd_t cmd, const uint8_t *req, uint8_t len,
                        uint8_t out[TFW_MAX_PAYLOAD], uint8_t *n)
{
    tfw_reader_t r;
    tfw_writer_t w;
    tfw_status_t st;

    memset(out, 0xEE, TFW_MAX_PAYLOAD);
    tfw_reader_init(&r, req, len);
    tfw_writer_init(&w, out, TFW_MAX_PAYLOAD);
    st = cmd(&r, &w);
    *n = w.pos;
    return st;
}

void setUp(void)
{
    size_t i;

    for (i = 0u; i < 32u; i++) {
        UDS[i]     = (uint8_t)i;
        CDI[i]     = (uint8_t)(0x40u + i);
        FW_HASH[i] = (uint8_t)(0x80u + i);
        NONCE[i]   = (uint8_t)(0xA0u + i);
    }
    for (i = 0u; i < TFW_ATTEST_ID_LEN; i++) {
        UEID[i] = (uint8_t)(0x10u + i);
    }
    psa_fake_service_reset();
    tfw_dice_core_clear();
    tfw_dice_client_reset();
    s_init_status = TFW_ERR_NOT_PROVISIONED;
    s_calls       = 0u;
    s_handle      = 0;
    s_force       = PSA_SUCCESS;
    s_short0      = 0u;
}

void tearDown(void) {}

/* ---- the tier ---------------------------------------------------------------- */

void test_the_backend_reports_the_trustzone_tier(void)
{
    TEST_ASSERT_EQUAL_INT(4, TFW_CRYPTO_TRUSTZONE);
    TEST_ASSERT_EQUAL_INT(5, TFW_CRYPTO_SOC_ENCLAVE);
    TEST_ASSERT_EQUAL_INT(TFW_CRYPTO_TRUSTZONE, tfw_dice_client_tier());
}

void test_the_mock_sid_is_the_headers(void)
{
    TEST_ASSERT_EQUAL_HEX32(TFW_DICE_PSA_SID, TFW_DICE_SERVICE_SID);
    TEST_ASSERT_EQUAL_UINT32(TFW_DICE_PSA_VERSION, TFW_DICE_SERVICE_VERSION);
}

/* ---- ATTEST ------------------------------------------------------------------ */

void test_attest_pages_are_the_cores_evidence(void)
{
    uint8_t  want[TFW_ATTEST_LEN];
    uint8_t  out[TFW_MAX_PAYLOAD];
    uint8_t  n;
    uint8_t  page;
    uint16_t off = 0u;

    init_core();
    TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_attest_cmd, NONCE,
                                  TFW_ATTEST_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL_UINT(1u, s_calls);
    TEST_ASSERT_EQUAL_INT((psa_handle_t)TFW_DICE_SERVICE_HANDLE, s_handle);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_attest(NONCE, BOOT, UPTIME, want));
    for (page = 0u; off < TFW_ATTEST_LEN; page++) {
        uint8_t len = (uint8_t)(TFW_ATTEST_LEN - off);

        if (len > TFW_ATTEST_PAGE) {
            len = TFW_ATTEST_PAGE;
        }
        if (page > 0u) {
            TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_attest_cmd, &page, 1u, out, &n));
        }
        TEST_ASSERT_EQUAL_UINT8(2u + len, n);
        TEST_ASSERT_EQUAL_UINT8(page, out[0]);
        TEST_ASSERT_EQUAL_UINT8(TFW_ATTEST_LEN, out[1]);
        TEST_ASSERT_EQUAL_MEMORY(&want[off], &out[2], len);
        off = (uint16_t)(off + len);
    }
    /* Pages are served from the client's copy: one call for the nonce. */
    TEST_ASSERT_EQUAL_UINT(1u, s_calls);
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, run(tfw_dice_client_attest_cmd, &page, 1u, out, &n));
    TEST_ASSERT_EQUAL_UINT8(0u, n);
}

void test_attest_page_before_evidence_and_wrong_length_are_refused(void)
{
    uint8_t out[TFW_MAX_PAYLOAD];
    uint8_t n;
    uint8_t page = 0u;

    init_core();
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, run(tfw_dice_client_attest_cmd, &page, 1u, out, &n));
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, run(tfw_dice_client_attest_cmd, NONCE, 15u, out, &n));
    TEST_ASSERT_EQUAL_UINT8(0u, n);
    TEST_ASSERT_EQUAL_UINT(0u, s_calls);
}

/* ---- ATTEST_CERT ------------------------------------------------------------- */

void test_alias_cert_pages_are_the_cores_certificate(void)
{
    uint8_t  want[TFW_DICE_PSA_PAGE_MAX * 4u];
    uint8_t  cert[sizeof want];
    uint8_t  out[TFW_MAX_PAYLOAD];
    uint8_t  n;
    uint8_t  page;
    uint8_t  got;
    uint16_t total = 0u;
    uint16_t have  = 0u;
    uint16_t wire_total;

    init_core();
    /* The whole certificate from the core, a page at a time. */
    do {
        TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_alias_cert(NONCE, have, &want[have],
                                                           (uint8_t)TFW_DICE_PSA_PAGE_MAX,
                                                           &total, &got));
        have = (uint16_t)(have + got);
    } while (have < total && got > 0u);
    TEST_ASSERT_TRUE(total > TFW_ALIAS_PAGE);

    have = 0u;
    for (page = 0u; have < total; page++) {
        if (page == 0u) {
            TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_cert_cmd, NONCE,
                                          TFW_ALIAS_NONCE_LEN, out, &n));
        } else {
            TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_cert_cmd, &page, 1u, out, &n));
        }
        TEST_ASSERT_TRUE(n >= 3u && n - 3u <= TFW_ALIAS_PAGE);
        TEST_ASSERT_EQUAL_UINT8(page, out[0]);
        {
            tfw_reader_t r;

            tfw_reader_init(&r, &out[1], 2u);
            wire_total = tfw_read_u16(&r);
        }
        TEST_ASSERT_EQUAL_UINT16(total, wire_total);
        memcpy(&cert[have], &out[3], (size_t)(n - 3u));
        have = (uint16_t)(have + (uint16_t)(n - 3u));
    }
    TEST_ASSERT_EQUAL_UINT16(total, have);
    TEST_ASSERT_EQUAL_MEMORY(want, cert, total);
}

void test_alias_cert_past_the_end_is_the_cores_refusal(void)
{
    uint8_t      out[TFW_MAX_PAYLOAD];
    uint8_t      page_buf[TFW_ALIAS_PAGE];
    uint8_t      n;
    uint8_t      page = 255u;
    uint8_t      got;
    uint16_t     total;
    tfw_status_t want;

    init_core();
    TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_cert_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
    want = tfw_dice_core_alias_cert(NONCE, (uint16_t)(255u * TFW_ALIAS_PAGE), page_buf,
                                    (uint8_t)TFW_ALIAS_PAGE, &total, &got);
    TEST_ASSERT_NOT_EQUAL(TFW_OK, want);
    TEST_ASSERT_EQUAL(want, run(tfw_dice_client_cert_cmd, &page, 1u, out, &n));
    TEST_ASSERT_EQUAL_UINT8(0u, n);
}

void test_alias_cert_page_before_a_nonce_and_wrong_length_are_refused(void)
{
    uint8_t out[TFW_MAX_PAYLOAD];
    uint8_t n;
    uint8_t page = 0u;

    init_core();
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, run(tfw_dice_client_cert_cmd, &page, 1u, out, &n));
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, run(tfw_dice_client_cert_cmd, NONCE, 31u, out, &n));
    TEST_ASSERT_EQUAL_UINT(0u, s_calls);
}

/* ---- ATTEST_CSR -------------------------------------------------------------- */

void test_csr_is_the_cores_signature(void)
{
    uint8_t want[TFW_SIG_LEN];
    uint8_t out[TFW_MAX_PAYLOAD];
    uint8_t n;

    init_core();
    /* As an enrollment does: the certificate for b first, then its request. */
    TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_cert_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_csr_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL_UINT8(TFW_SIG_LEN, n);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_dice_core_csr(NONCE, want));
    TEST_ASSERT_EQUAL_MEMORY(want, out, TFW_SIG_LEN);
}

void test_csr_for_a_b_with_no_certificate_minted_is_refused(void)
{
    uint8_t other[TFW_ALIAS_NONCE_LEN];
    uint8_t out[TFW_MAX_PAYLOAD];
    uint8_t n;
    unsigned calls;

    memcpy(other, NONCE, sizeof other);
    other[0] ^= 0xFFu;
    init_core();
    /* Nothing minted yet: refused without a call into the partition. */
    calls = s_calls;
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, run(tfw_dice_client_csr_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL_UINT8(0u, n);
    TEST_ASSERT_EQUAL(calls, s_calls);
    /* A certificate for another b does not admit this one, as csr.c says. */
    TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_cert_cmd, other, TFW_ALIAS_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, run(tfw_dice_client_csr_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL_UINT8(0u, n);
    TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_csr_cmd, other, TFW_ALIAS_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL_UINT8(TFW_SIG_LEN, n);
}

void test_csr_wrong_length_is_refused(void)
{
    uint8_t out[TFW_MAX_PAYLOAD];
    uint8_t n;

    init_core();
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, run(tfw_dice_client_csr_cmd, NONCE, 1u, out, &n));
    TEST_ASSERT_EQUAL_UINT(0u, s_calls);
}

/* ---- refusals across the boundary --------------------------------------------- */

void test_a_core_refusal_reaches_the_wire_unchanged(void)
{
    uint8_t out[TFW_MAX_PAYLOAD];
    uint8_t n;
    uint8_t page = 0u;

    /* No init: the core answers TFW_ERR_NOT_PROVISIONED to every type. */
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED,
                      run(tfw_dice_client_attest_cmd, NONCE, TFW_ATTEST_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL_UINT8(0u, n);
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, run(tfw_dice_client_attest_cmd, &page, 1u, out, &n));
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED,
                      run(tfw_dice_client_cert_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL_UINT8(0u, n);
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, run(tfw_dice_client_cert_cmd, &page, 1u, out, &n));
    /* ATTEST_CSR never reaches the core: no certificate was minted for b. */
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC,
                      run(tfw_dice_client_csr_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL_UINT8(0u, n);
}

void test_a_core_csr_refusal_reaches_the_wire_unchanged(void)
{
    uint8_t out[TFW_MAX_PAYLOAD];
    uint8_t n;

    /* The certificate minted, then the core gone: its refusal is the wire's. */
    init_core();
    TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_cert_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
    tfw_dice_core_clear();
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED,
                      run(tfw_dice_client_csr_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL_UINT8(0u, n);
}

void test_a_psa_framework_error_is_a_crypto_failure(void)
{
    static const psa_status_t errs[] = {
        PSA_ERROR_PROGRAMMER_ERROR, PSA_ERROR_NOT_SUPPORTED, PSA_ERROR_INVALID_ARGUMENT,
        PSA_ERROR_BUFFER_TOO_SMALL, PSA_ERROR_DOES_NOT_EXIST, 0x100,
    };
    uint8_t out[TFW_MAX_PAYLOAD];
    uint8_t n;
    size_t  i;

    init_core();
    for (i = 0u; i < sizeof errs / sizeof errs[0]; i++) {
        /* A certificate minted first, so ATTEST_CSR reaches psa_call. */
        s_force = PSA_SUCCESS;
        TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_cert_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
        s_force = errs[i];
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO,
                          run(tfw_dice_client_attest_cmd, NONCE, TFW_ATTEST_NONCE_LEN, out, &n));
        TEST_ASSERT_EQUAL_UINT8(0u, n);
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO,
                          run(tfw_dice_client_csr_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
        TEST_ASSERT_EQUAL_UINT8(0u, n);
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO,
                          run(tfw_dice_client_cert_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
        TEST_ASSERT_EQUAL_UINT8(0u, n);
    }
}

void test_a_failed_nonce_forgets_the_last_evidence_and_certificate(void)
{
    uint8_t out[TFW_MAX_PAYLOAD];
    uint8_t n;
    uint8_t page = 0u;

    init_core();
    TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_attest_cmd, NONCE, TFW_ATTEST_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_cert_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
    s_force = PSA_ERROR_PROGRAMMER_ERROR;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, run(tfw_dice_client_attest_cmd, NONCE, TFW_ATTEST_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, run(tfw_dice_client_cert_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
    s_force = PSA_SUCCESS;
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, run(tfw_dice_client_attest_cmd, &page, 1u, out, &n));
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, run(tfw_dice_client_cert_cmd, &page, 1u, out, &n));
}

/* A short alias-cert header is refused before any of it is read. */
void test_alias_cert_short_header_is_refused(void)
{
    uint8_t out[TFW_MAX_PAYLOAD];
    uint8_t n;
    uint8_t page = 0u;

    init_core();
    s_short0 = 1u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, run(tfw_dice_client_cert_cmd, NONCE, TFW_ALIAS_NONCE_LEN, out, &n));
    TEST_ASSERT_EQUAL_UINT8(0u, n);
    TEST_ASSERT_EQUAL_UINT(1u, s_calls);
    s_short0 = 0u;
    /* No certificate is held: a page request is refused without a call. */
    TEST_ASSERT_EQUAL(TFW_ERR_BAD_ARGC, run(tfw_dice_client_cert_cmd, &page, 1u, out, &n));
    TEST_ASSERT_EQUAL_UINT8(0u, n);
    TEST_ASSERT_EQUAL_UINT(1u, s_calls);
}

/* ---- the evidence emitter (slice 6) --------------------------------------------- */

/*
 * `test_dice_client_psa --emit-alias-cert NONCEHEX CERT PUB [SIG [CDI]]` runs
 * the client -> partition -> core -> soft provider path once and writes the
 * alias certificate for the 32-byte nonce (DER) to CERT and the DeviceID public
 * key (X || Y, 64 bytes, fetched through the partition's DEVICEID_PUB) to PUB,
 * for the Go test that hands them to go-xkms's device-attest-01 (xkms/avr).
 * SIG takes ATTEST_CSR's answer for the same nonce (r || s, 64 bytes). The
 * inputs are setUp's, with a RAND-typed UEID (type byte 0x01) as a device would
 * carry; CDI, two hex digits, fills the CDI instead, as another image's boot
 * would, for another alias key.
 */
static uint8_t     s_emit_nonce[TFW_ALIAS_NONCE_LEN];
static const char *s_emit_cert;
static const char *s_emit_pub;
static const char *s_emit_sig;       /* NULL: not asked for */
static unsigned    s_emit_cdi = 0x100u; /* past a byte: setUp's CDI */

static void write_file(const char *path, const uint8_t *b, size_t n)
{
    FILE *f = fopen(path, "wb");

    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_EQUAL_UINT(n, fwrite(b, 1u, n, f));
    TEST_ASSERT_EQUAL_INT(0, fclose(f));
}

static void emit_alias_cert(void)
{
    uint8_t      cert[TFW_DICE_PSA_PAGE_MAX * 4u];
    uint8_t      pub[TFW_DICE_PSA_DEVICEID_PUB_OUT0];
    uint8_t      out[TFW_MAX_PAYLOAD];
    uint8_t      n;
    uint8_t      page;
    uint16_t     have  = 0u;
    uint16_t     total = 0u;
    psa_outvec   o;
    tfw_reader_t r;

    UEID[0] = 0x01u;
    if (s_emit_cdi <= 0xFFu) {
        memset(CDI, (int)s_emit_cdi, sizeof CDI);
    }
    init_core();
    for (page = 0u; page == 0u || have < total; page++) {
        if (page == 0u) {
            TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_cert_cmd, s_emit_nonce,
                                          TFW_ALIAS_NONCE_LEN, out, &n));
        } else {
            TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_cert_cmd, &page, 1u, out, &n));
        }
        TEST_ASSERT_TRUE(n > 3u && n - 3u <= TFW_ALIAS_PAGE);
        tfw_reader_init(&r, &out[1], 2u);
        total = tfw_read_u16(&r);
        TEST_ASSERT_TRUE((size_t)have + (size_t)(n - 3u) <= sizeof cert);
        memcpy(&cert[have], &out[3], (size_t)(n - 3u));
        have = (uint16_t)(have + (uint16_t)(n - 3u));
    }
    TEST_ASSERT_EQUAL_UINT16(total, have);

    o.base = pub;
    o.len  = sizeof pub;
    TEST_ASSERT_EQUAL(PSA_SUCCESS, psa_call((psa_handle_t)TFW_DICE_SERVICE_HANDLE,
                                            TFW_DICE_PSA_DEVICEID_PUB, NULL, 0u, &o, 1u));
    TEST_ASSERT_EQUAL_UINT(sizeof pub, o.len);

    write_file(s_emit_cert, cert, total);
    write_file(s_emit_pub, pub, sizeof pub);
    if (s_emit_sig != NULL) {
        TEST_ASSERT_EQUAL(TFW_OK, run(tfw_dice_client_csr_cmd, s_emit_nonce,
                                      TFW_ALIAS_NONCE_LEN, out, &n));
        TEST_ASSERT_EQUAL_UINT8(TFW_DICE_PSA_CSR_OUT0, n);
        write_file(s_emit_sig, out, n);
    }
}

static int parse_nonce(const char *hex)
{
    size_t i;

    if (strlen(hex) != 2u * TFW_ALIAS_NONCE_LEN) {
        return -1;
    }
    for (i = 0u; i < TFW_ALIAS_NONCE_LEN; i++) {
        unsigned v;

        if (sscanf(&hex[2u * i], "%2x", &v) != 1) {
            return -1;
        }
        s_emit_nonce[i] = (uint8_t)v;
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        if (argc < 5 || argc > 7 || strcmp(argv[1], "--emit-alias-cert") != 0 ||
            parse_nonce(argv[2]) != 0 || (argc == 7 && sscanf(argv[6], "%2x", &s_emit_cdi) != 1)) {
            fprintf(stderr, "usage: %s --emit-alias-cert NONCEHEX CERT PUB [SIG [CDI]]\n", argv[0]);
            return 2;
        }
        s_emit_cert = argv[3];
        s_emit_pub  = argv[4];
        s_emit_sig  = argc > 5 ? argv[5] : NULL;
        UNITY_BEGIN();
        RUN_TEST(emit_alias_cert);
        return UNITY_END();
    }
    UNITY_BEGIN();
    RUN_TEST(test_the_backend_reports_the_trustzone_tier);
    RUN_TEST(test_the_mock_sid_is_the_headers);
    RUN_TEST(test_attest_pages_are_the_cores_evidence);
    RUN_TEST(test_attest_page_before_evidence_and_wrong_length_are_refused);
    RUN_TEST(test_alias_cert_pages_are_the_cores_certificate);
    RUN_TEST(test_alias_cert_past_the_end_is_the_cores_refusal);
    RUN_TEST(test_alias_cert_page_before_a_nonce_and_wrong_length_are_refused);
    RUN_TEST(test_csr_is_the_cores_signature);
    RUN_TEST(test_csr_wrong_length_is_refused);
    RUN_TEST(test_csr_for_a_b_with_no_certificate_minted_is_refused);
    RUN_TEST(test_a_core_csr_refusal_reaches_the_wire_unchanged);
    RUN_TEST(test_a_core_refusal_reaches_the_wire_unchanged);
    RUN_TEST(test_a_psa_framework_error_is_a_crypto_failure);
    RUN_TEST(test_a_failed_nonce_forgets_the_last_evidence_and_certificate);
    RUN_TEST(test_alias_cert_short_header_is_refused);
    return UNITY_END();
}
