/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The board's HSM image on the register model (#50 slice 9): the real engine
 * (hsm_engine.c, hsm_payload.c, hsm_cmd.c, hsm_loop.c, hsm_record.c,
 * hsm_store_ram.c), the SUIT reader and the soft verifier, linked with the
 * i.MX 95's port (hsm_port.c, hsm_intake.c, ele_mu.c, scmi.c, scmi_mu.c) over
 * test/model/imx95_model.c. The simulator-level proof that takes the bench's
 * place in this row: nothing here touches a board.
 *
 * Two binaries from this file (mk/host.mk):
 *   test_imx95_hsm_image      the board's profile as it is: zero ids, zero
 *                             tenant key.
 *   test_imx95_hsm_image_ids  stand-in ids and the test vectors' tenant key,
 *                             by -D, with TFW_HSM_IMAGE_IDS set. The stand-ins
 *                             are test values; no source names the board's.
 *
 * The A55's messages enter as the dispatcher calls them (hsm_cmd.c), the
 * observed S1 by the notification interrupt and the superloop's pass, and the
 * actions are read from the model's SCMI and ELE frames.
 */
#include <string.h>

#include "unity.h"
#include "imx95_model.h"
#include "tfw/crypto.h"
#include "tfw/protocol.h"
#include "core/crc32.h"
#include "core/hsm.h"
#include "core/hsm_cmd.h"
#include "core/hsm_loop.h"
#include "core/hsm_port.h"
#include "core/hsm_record.h"
#include "core/reader.h"
#include "core/writer.h"
#include "core/suit.h"
#include "hsm_act.h"
#include "hsm_intake.h"
#include "scmi.h"
#include "scmi_mu.h"
#include "emit.h"
#include "sha256.h"
#include "uECC.h"
#include "suit_vectors.h"

/* The engine's clock (hsm_cmd.c and hsm_loop.c read it). */
static uint32_t clock_ms;

uint32_t tfw_hal_millis(void)
{
    return clock_ms;
}

/* The two provider calls the SUIT reader makes. The soft provider's hash is
 * sha256.c's; its own verify is refused in the image (mk/firmware.mk), so a
 * policy envelope's signature is verify_p256.c's, linked here unchanged. The
 * image verify is the boot path's, which no HSM envelope takes. */
tfw_status_t tfw_crypto_sha256(const uint8_t *data, uint16_t len, uint8_t out[TFW_SHA256_LEN])
{
    tfw_sha256(data, len, out);
    return TFW_OK;
}

tfw_status_t tfw_crypto_verify_image(const uint8_t digest[TFW_SHA256_LEN],
                                     const uint8_t sig[TFW_SIG_LEN])
{
    (void)digest;
    (void)sig;
    return TFW_ERR_UNSUPPORTED;
}

/* ------------------------------------------------------------------------ */
/* The System Manager's side of the board's SCMI channel: every message is
 * answered SUCCESS, with the CRC the channel checks (TFW_IMX95_SCMI_CRC), and
 * each one's header and payload kept. */

#define MSGS 8u

static struct tfw_imx95_model *m;
static uint32_t                seen[MSGS][5];   /* header, three payload words, length */
static uint32_t                n_seen;

static void platform(struct tfw_imx95_model *mm)
{
    uint32_t i;

    if (n_seen < MSGS) {
        seen[n_seen][0] = mm->scmi.shm[6];
        for (i = 0u; i < 3u; i++) {
            seen[n_seen][1u + i] = mm->scmi.shm[7u + i];
        }
        seen[n_seen][4] = mm->scmi.shm[5];
    }
    n_seen++;
    mm->scmi.shm[7] = 0u;   /* SUCCESS */
    mm->scmi.shm[5] = 8u;   /* header and status */
    mm->scmi.shm[3] = tfw_crc32(0u, (const uint8_t *)&mm->scmi.shm[6], 8u);
    mm->scmi.shm[1] = TFW_SCMI_SHM_FREE;
}

/* The enclave answers nothing: no frame should reach it. */
static void enclave(struct tfw_imx95_model *mm)
{
    mm->ele.req_len = 0u;
}

/* ------------------------------------------------------------------------ */
/* The channel's commands, as the dispatcher calls them. */

typedef tfw_status_t (*handler_t)(tfw_reader_t *r, tfw_writer_t *w);

static uint8_t out[TFW_MAX_PAYLOAD];
static uint8_t out_n;

static tfw_status_t call(handler_t fn, const uint8_t *p, uint8_t n)
{
    tfw_reader_t r;
    tfw_writer_t w;
    tfw_status_t st;

    tfw_reader_init(&r, p, n);
    tfw_writer_init(&w, out, sizeof out);
    st    = fn(&r, &w);
    out_n = tfw_writer_len(&w);
    return st;
}

static tfw_status_t call1(handler_t fn, uint8_t arg)
{
    return call(fn, &arg, 1u);
}

/* The whole envelope in full chunks; the status of the last. */
static tfw_status_t load(const uint8_t *e, uint16_t len)
{
    const uint8_t step = TFW_MAX_PAYLOAD - TFW_HSM_LOAD_HDR;
    uint8_t       p[TFW_MAX_PAYLOAD];
    tfw_status_t  st = TFW_OK;

    for (uint16_t off = 0u; off < len && st == TFW_OK; off = (uint16_t)(off + step)) {
        uint8_t n = (uint8_t)((len - off < step) ? (len - off) : step);

        p[0] = (uint8_t)len;
        p[1] = (uint8_t)(len >> 8);
        p[2] = (uint8_t)off;
        p[3] = (uint8_t)(off >> 8);
        memcpy(&p[TFW_HSM_LOAD_HDR], &e[off], n);
        st = call(tfw_hsm_cmd_load, p, (uint8_t)(TFW_HSM_LOAD_HDR + n));
    }
    return st;
}

/* The engine's state, read by a heartbeat: [flags][selected][refused:4 LE]. */
static void state_is(uint8_t flags, uint32_t refused)
{
    const uint8_t want[TFW_HSM_STATE_LEN] = {
        flags, 0u, (uint8_t)refused, (uint8_t)(refused >> 8),
        (uint8_t)(refused >> 16), (uint8_t)(refused >> 24),
    };

    TEST_ASSERT_EQUAL(TFW_OK, call(tfw_hsm_cmd_heartbeat, NULL, 0u));
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_STATE_LEN, out_n);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, out, sizeof want);
}

/* ------------------------------------------------------------------------ */
/* The board's policy set, signed at run time for this board's class with the
 * test vectors' private scalar (0x40 + i, whose public half is
 * SUIT_TENANT_PUB). One policy:
 *   S1 -> [A1], wipe: an observed S1 with a corroborating V wipes (R3);
 *   S4 -> [A6]:       a reported S4 runs the record and never a wipe.
 * Heartbeat 1000 ms, corroboration window 500 ms. */
static const uint8_t SET[] = {
    0xA5u, 0x01u, 0x01u, 0x02u, 0x81u,
    0x82u,
    0x83u, 0x01u, 0x81u, 0x01u, 0xF5u,
    0x83u, 0x04u, 0x81u, 0x06u, 0xF4u,
    0x03u, 0xA0u, 0x04u, 0x19u, 0x03u, 0xE8u, 0x05u, 0x19u, 0x01u, 0xF4u,
};
#define HEARTBEAT_MS 1000u
#define WINDOW_MS    500u

static uint8_t  set_env[TFW_SUIT_INTEGRATED_MAX];
static uint16_t set_len;
static uint32_t rng;

static int ecdsa_rng(uint8_t *d, unsigned n)
{
    for (unsigned i = 0u; i < n; i++) {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        d[i] = (uint8_t)rng;
    }
    return 1;
}

static void sign_set(void)
{
    static const uint8_t vendor[TFW_SUIT_ID_LEN] = TFW_SUIT_VENDOR_ID;
    static const uint8_t cls[TFW_SUIT_ID_LEN]    = TFW_SUIT_POLICY_CLASS_ID;
    uint8_t              priv[32];
    uint8_t              man[160];
    uint8_t              dig[32];
    uint8_t              tbs[192];
    uint8_t              hash[32];
    uint8_t              sig[64];
    size_t               mn;
    size_t               tn;
    size_t               n;

    for (uint8_t i = 0u; i < sizeof priv; i++) {
        priv[i] = (uint8_t)(0x40u + i);
    }
    rng = 0x5017C0DEu;
    tfw_sha256(SET, (uint16_t)sizeof SET, dig);
    mn = tfw_suit_emit_manifest_integrated(man, sizeof man, dig, (uint32_t)sizeof SET, 1u, vendor,
                                           cls, "#policy");
    TEST_ASSERT_NOT_EQUAL(0u, mn);
    tn = tfw_suit_emit_tbs(tbs, sizeof tbs, man, mn);
    TEST_ASSERT_NOT_EQUAL(0u, tn);
    tfw_sha256(tbs, (uint16_t)tn, hash);
    uECC_set_rng(ecdsa_rng);
    TEST_ASSERT_EQUAL_INT(1, uECC_sign(priv, hash, sizeof hash, sig, uECC_secp256r1()));
    n = tfw_suit_emit_envelope_integrated(set_env, sizeof set_env, man, mn, sig, "#policy", SET,
                                          sizeof SET);
    TEST_ASSERT_NOT_EQUAL(0u, n);
    set_len = (uint16_t)n;
}

/* ------------------------------------------------------------------------ */

#ifdef TFW_HSM_IMAGE_IDS
#define ELE_MU TFW_IMX95_ELE_MU_BASE
#else
#define ELE_MU 0x60200000u   /* modelled, so a stray access is seen */
#endif

void setUp(void)
{
    tfw_imx95_model_reset();
    m = tfw_imx95_model_get();
    m->scmi.mu_base   = TFW_IMX95_SCMI_MU_BASE;
    m->scmi.shm_base  = TFW_IMX95_SCMI_SHM_BASE;
    m->scmi.shm_words = TFW_IMX95_SCMI_SHM_LEN / 4u;
    m->scmi.shm[1]    = TFW_SCMI_SHM_FREE;
    m->scmi.platform  = platform;
    m->ele.mu_base    = ELE_MU;
    m->ele.par        = 0x00000408u;   /* 8 transmit registers, 4 receive */
    m->ele.enclave    = enclave;
    memset(seen, 0, sizeof seen);
    n_seen   = 0u;
    clock_ms = 0u;
    tfw_hsm_cmd_reset();
    tfw_hsm_loop_reset();
    (void)tfw_hsm_record_erase();
    sign_set();
}

void tearDown(void) {}

/* Nothing reached the System Manager or the enclave, and every register the
 * image touched is one the model knows. */
static void nothing_sent(void)
{
    TEST_ASSERT_EQUAL_UINT32(0u, n_seen);
    TEST_ASSERT_EQUAL_UINT32(0u, m->scmi.rings);
    TEST_ASSERT_EQUAL_UINT32(0u, m->ele.requests);
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);
}

#ifndef TFW_HSM_IMAGE_IDS

/* The board's tenant key is zero until go-trusted-platform names it (plan
 * question 2): the test vectors' set, and this board's own set signed with
 * their key, are each refused and counted, and nothing is sent. */
static void test_the_boards_image_refuses_the_test_vectors_set(void)
{
    TEST_ASSERT_NOT_EQUAL(TFW_OK, load(SUIT_POLICY_ENVELOPE, sizeof SUIT_POLICY_ENVELOPE));
    TEST_ASSERT_NOT_EQUAL(TFW_OK, load(set_env, set_len));
    state_is(0u, 2u);
    nothing_sent();
}

/* With no set held, silence raises no S6 (R5's deadline is the set's), so the
 * image idles; a reported signal is R1's built-in lockdown, latched, and with
 * the board's ids all zero each action is unsupported and nothing is sent. */
static void test_the_boards_image_idles_on_silence_and_a_report_locks_down_sending_nothing(void)
{
    clock_ms = 10u * HEARTBEAT_MS;
    tfw_hsm_loop_poll();
    state_is(0u, 0u);
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_hsm_record_count());

    TEST_ASSERT_EQUAL(TFW_OK, call1(tfw_hsm_cmd_report, TFW_HSM_SIG_IMA_VIOLATION));
    state_is(TFW_HSM_STATE_LOCKED, 0u);
    nothing_sent();
}

#else /* TFW_HSM_IMAGE_IDS */

/* One POWER_STATE_SET, synchronous, switching `domain` off, as message `i`.
 * The token is the channel's running count, so it is masked. */
static void assert_power_off(uint32_t i, uint32_t domain)
{
    TEST_ASSERT_EQUAL_HEX32(0x00004404u, seen[i][0] & ~(TFW_SCMI_TOKEN_MASK << 18));
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, seen[i][1]);   /* synchronous */
    TEST_ASSERT_EQUAL_HEX32(domain, seen[i][2]);
    TEST_ASSERT_EQUAL_HEX32(TFW_SCMI_POWER_OFF, seen[i][3]);
    TEST_ASSERT_EQUAL_HEX32(0x00000010u, seen[i][4]);   /* header + 12 */
}

/* Lockdown's frames, in its order: A1 the PHYs' domain off, A2 and A3 the
 * A55's (question 4: A3 is the A55 off), A6 the record, which sends nothing. */
static void assert_lockdown_frames(void)
{
    TEST_ASSERT_EQUAL_UINT32(3u, n_seen);
    assert_power_off(0u, TFW_IMX95_HSM_PHY_POWER);
    assert_power_off(1u, TFW_IMX95_HSM_A55_POWER);
    assert_power_off(2u, TFW_IMX95_HSM_A55_POWER);
    TEST_ASSERT_EQUAL_UINT32(3u, m->scmi.rings);
    TEST_ASSERT_EQUAL_UINT32(0u, m->ele.requests);
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);
}

static void entry_is(uint8_t i, uint8_t kind, uint8_t what, tfw_status_t result)
{
    tfw_hsm_entry_t e;

    TEST_ASSERT_EQUAL(TFW_OK, tfw_hsm_record_read(i, &e));
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(kind, e.kind, "kind");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(what, e.what, "what");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE((uint8_t)result, e.result, "result");
}

/* R5: the set's heartbeat missed, the M7's own timer raises S6 on the
 * superloop's pass and the image locks down. */
static void test_silence_sends_the_lockdown_frames_in_order(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, load(set_env, set_len));
    clock_ms = HEARTBEAT_MS;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(0u, n_seen);

    clock_ms = HEARTBEAT_MS + 1u;
    tfw_hsm_loop_poll();
    assert_lockdown_frames();
    entry_is(0u, TFW_HSM_REC_SIGNAL, TFW_HSM_SIG_HEARTBEAT_LOSS, TFW_OK);
    entry_is(1u, TFW_HSM_REC_ACTION, TFW_HSM_ACT_PHY_OFF, TFW_OK);
    entry_is(2u, TFW_HSM_REC_ACTION, TFW_HSM_ACT_POWER_OFF, TFW_OK);
    entry_is(3u, TFW_HSM_REC_ACTION, TFW_HSM_ACT_KEYS_LOCK, TFW_OK);
    entry_is(4u, TFW_HSM_REC_ACTION, TFW_HSM_ACT_RECORD, TFW_ERR_UNSUPPORTED);
    state_is(TFW_HSM_STATE_SET | TFW_HSM_STATE_LOCKED, 0u);
}

/* R3: the A55 sends both V and a reported signal, one witness: the reported
 * S4 runs its rule's record action and no key delete reaches the enclave. */
static void test_a_reported_s4_with_a_verdict_sends_no_key_delete(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, load(set_env, set_len));
    TEST_ASSERT_EQUAL(TFW_OK, call1(tfw_hsm_cmd_verdict, TFW_HSM_VERDICT_COMPROMISED));
    TEST_ASSERT_EQUAL(TFW_OK, call1(tfw_hsm_cmd_report, TFW_HSM_SIG_IMA_VIOLATION));
    nothing_sent();
    TEST_ASSERT_EQUAL_UINT8(3u, tfw_hsm_record_count());
    entry_is(0u, TFW_HSM_REC_DECISION, TFW_HSM_VERDICT_COMPROMISED, TFW_OK);
    entry_is(1u, TFW_HSM_REC_SIGNAL, TFW_HSM_SIG_IMA_VIOLATION, TFW_OK);
    entry_is(2u, TFW_HSM_REC_ACTION, TFW_HSM_ACT_RECORD, TFW_ERR_UNSUPPORTED);
    state_is(TFW_HSM_STATE_SET, 0u);
}

/* R3: S1, which the M7 observes itself (the System Manager's notification,
 * taken on the superloop's pass), with V inside W starts the wipe. The board
 * names no key store until go-xkms does (ruling 1873), so A4 is recorded
 * unsupported, no session is opened, and lockdown follows. */
static void test_an_observed_s1_with_a_verdict_records_a4_unsupported_and_locks_down(void)
{
    const uint32_t hdr = TFW_IMX95_HSM_S1_MSG | (TFW_SCMI_TYPE_NOTIFICATION << 8) |
                         ((uint32_t)TFW_IMX95_HSM_S1_PROTO << 10);

    TEST_ASSERT_EQUAL(TFW_OK, load(set_env, set_len));
    clock_ms = 100u;
    TEST_ASSERT_EQUAL(TFW_OK, call1(tfw_hsm_cmd_verdict, TFW_HSM_VERDICT_COMPROMISED));
    clock_ms = 100u + WINDOW_MS;
    tfw_imx95_hsm_notify_isr(hdr);
    tfw_hsm_loop_poll();
    assert_lockdown_frames();
    entry_is(0u, TFW_HSM_REC_DECISION, TFW_HSM_VERDICT_COMPROMISED, TFW_OK);
    entry_is(1u, TFW_HSM_REC_SIGNAL, TFW_HSM_SIG_TAMPER_PIN, TFW_OK);
    entry_is(2u, TFW_HSM_REC_DECISION, TFW_HSM_VERDICT_COMPROMISED, TFW_OK);
    entry_is(3u, TFW_HSM_REC_ACTION, TFW_HSM_ACT_KEYS_WIPE, TFW_ERR_UNSUPPORTED);
    entry_is(4u, TFW_HSM_REC_ACTION, TFW_HSM_ACT_PHY_OFF, TFW_OK);
    state_is(TFW_HSM_STATE_SET | TFW_HSM_STATE_LOCKED, 0u);
}

#endif /* TFW_HSM_IMAGE_IDS */

int main(void)
{
    UNITY_BEGIN();
#ifndef TFW_HSM_IMAGE_IDS
    RUN_TEST(test_the_boards_image_refuses_the_test_vectors_set);
    RUN_TEST(test_the_boards_image_idles_on_silence_and_a_report_locks_down_sending_nothing);
#else
    RUN_TEST(test_silence_sends_the_lockdown_frames_in_order);
    RUN_TEST(test_a_reported_s4_with_a_verdict_sends_no_key_delete);
    RUN_TEST(test_an_observed_s1_with_a_verdict_records_a4_unsupported_and_locks_down);
#endif
    return UNITY_END();
}
