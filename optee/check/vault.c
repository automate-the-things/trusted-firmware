/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * tfw-ta-check's vault cases (#1389, docs/plans/1389.md item 4): a session to
 * the vault TA through the GlobalPlatform TEE Client API, opened with
 * TEEC_LOGIN_GROUP as this process's effective group (the Linux TEE driver
 * refuses the application logins, and the TA refuses public and user), and
 * each command judged on the literals of optee/testdata/vault_vectors.h.
 *
 * TFW_VAULT_DATA_SIZE and TFW_VAULT_MAINT_LOGIN are the values the TA was built
 * with (mk/optee.mk hands both makes the same ones). The check prints them, and
 * vault-store-over fills the TA's heap with items of ITEM_MAX bytes, so the
 * count that fits shows whether the heap the dev kit gave the TA is that size.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <tee_client_api.h>
#include <unistd.h>

#include "check.h"
#include "tfw_vault_ta.h"
/* By its path, as check.c takes vectors.h. */
#include "../testdata/vault_vectors.h"

_Static_assert(TEEC_LOGIN_GROUP == TFW_VAULT_TA_VEC_LOGIN_GROUP, "login GROUP");
_Static_assert(TEEC_PARAM_TYPES(TEEC_MEMREF_TEMP_INPUT, TEEC_MEMREF_TEMP_OUTPUT, TEEC_NONE,
                                TEEC_NONE) == TFW_VAULT_TA_VEC_PT_STORE,
               "paramTypes STORE");
_Static_assert(TEEC_PARAM_TYPES(TEEC_MEMREF_TEMP_INPUT, TEEC_NONE, TEEC_NONE, TEEC_NONE) ==
                   TFW_VAULT_TA_VEC_PT_WIPE,
               "paramTypes WIPE");
_Static_assert(TEEC_PARAM_TYPES(TEEC_VALUE_OUTPUT, TEEC_NONE, TEEC_NONE, TEEC_NONE) ==
                   TFW_VAULT_TA_VEC_PT_GET_INFO,
               "paramTypes GET_INFO");
_Static_assert(TFW_VAULT_DATA_SIZE >= TFW_VAULT_TA_VEC_ITEM_MAX, "a heap below one item");

#define TFW_VAULT_CHECK_H TFW_VAULT_TA_VEC_HANDLE_SIZE
/* The store-fetch item, and the one fetch-short reads into a byte too few. */
#define TFW_VAULT_CHECK_ITEM 32u
/* The store, wipe, store rounds of vault-handle-fresh. */
#define TFW_VAULT_CHECK_ROUNDS 8u
/* More ITEM_MAX items than the heap can hold, so the fill must end in OUT_OF_MEMORY. */
#define TFW_VAULT_CHECK_FILL (TFW_VAULT_DATA_SIZE / TFW_VAULT_TA_VEC_ITEM_MAX + 1u)

static uint8_t tfw_vault_check_big[TFW_VAULT_TA_VEC_ITEM_MAX];
static uint8_t tfw_vault_check_fill[TFW_VAULT_CHECK_FILL][TFW_VAULT_CHECK_H];
static uint8_t tfw_vault_check_fresh[TFW_VAULT_CHECK_ROUNDS][TFW_VAULT_CHECK_H];

/* The item bytes: i * 13 + seed, so two items of one length differ. */
static void tfw_vault_check_fill_bytes(uint8_t *p, size_t len, uint8_t seed)
{
    size_t i;
    for (i = 0; i < len; i++)
        p[i] = (uint8_t)(i * 13u + seed);
}

static int tfw_vault_check_store(TEEC_Session *s, const void *in, size_t len,
                                 uint8_t handle[TFW_VAULT_CHECK_H], uint32_t want)
{
    TEEC_Operation op;
    tfw_check_op(&op, TFW_VAULT_TA_VEC_PT_STORE);
    op.params[0].tmpref.buffer = (void *)(uintptr_t)in;
    op.params[0].tmpref.size = len;
    op.params[1].tmpref.buffer = handle;
    op.params[1].tmpref.size = TFW_VAULT_CHECK_H;
    return tfw_check_invoke(s, TFW_VAULT_TA_VEC_CMD_STORE, &op, want) &&
           (want != TFW_VAULT_TA_VEC_SUCCESS || op.params[1].tmpref.size == TFW_VAULT_CHECK_H);
}

/* FETCH into out; *len is the buffer's size in and the size the TA answered out. */
static int tfw_vault_check_fetch(TEEC_Session *s, const uint8_t handle[TFW_VAULT_CHECK_H],
                                 void *out, size_t *len, uint32_t want)
{
    TEEC_Operation op;
    int ok;
    tfw_check_op(&op, TFW_VAULT_TA_VEC_PT_FETCH);
    op.params[0].tmpref.buffer = (void *)(uintptr_t)handle;
    op.params[0].tmpref.size = TFW_VAULT_CHECK_H;
    op.params[1].tmpref.buffer = out;
    op.params[1].tmpref.size = *len;
    ok = tfw_check_invoke(s, TFW_VAULT_TA_VEC_CMD_FETCH, &op, want);
    *len = op.params[1].tmpref.size;
    return ok;
}

static int tfw_vault_check_wipe(TEEC_Session *s, const uint8_t handle[TFW_VAULT_CHECK_H],
                                uint32_t want)
{
    TEEC_Operation op;
    tfw_check_op(&op, TFW_VAULT_TA_VEC_PT_WIPE);
    op.params[0].tmpref.buffer = (void *)(uintptr_t)handle;
    op.params[0].tmpref.size = TFW_VAULT_CHECK_H;
    return tfw_check_invoke(s, TFW_VAULT_TA_VEC_CMD_WIPE, &op, want);
}

/* A VALUE_OUTPUT command (GET_INFO, MAINT_*): want, and on success a and b. */
static int tfw_vault_check_value(TEEC_Session *s, uint32_t cmd, uint32_t want, uint32_t *a,
                                 uint32_t *b)
{
    TEEC_Operation op;
    int ok;
    tfw_check_op(&op, TFW_VAULT_TA_VEC_PT_GET_INFO);
    op.params[0].value.a = 0xFFFFFFFFu;
    op.params[0].value.b = 0xFFFFFFFFu;
    ok = tfw_check_invoke(s, cmd, &op, want);
    *a = op.params[0].value.a;
    *b = op.params[0].value.b;
    return ok;
}

/* cmd called with paramTypes it does not take, a buffer in every memref slot. */
static int tfw_vault_check_types(TEEC_Session *s, uint32_t cmd, uint32_t paramTypes, uint32_t want)
{
    static uint8_t buf[TFW_VAULT_CHECK_ITEM];
    TEEC_Operation op;
    size_t i;
    tfw_check_op(&op, paramTypes);
    for (i = 0; i < 4u; i++) {
        op.params[i].tmpref.buffer = buf;
        op.params[i].tmpref.size = sizeof(buf);
    }
    return tfw_check_invoke(s, cmd, &op, want);
}

static int tfw_vault_check_get_info(TEEC_Session *s)
{
    uint32_t a;
    uint32_t b;
    return tfw_vault_check_value(s, TFW_VAULT_TA_VEC_CMD_GET_INFO, TFW_VAULT_TA_VEC_SUCCESS, &a,
                                 &b) &&
           a == TFW_VAULT_TA_VEC_INFO_VERSION && b == TFW_VAULT_TA_VEC_INFO_FLAGS;
}

/* An item stored fetches back byte for byte, at the item's length; then it is wiped. */
static int tfw_vault_check_store_fetch(TEEC_Session *s)
{
    uint8_t in[TFW_VAULT_CHECK_ITEM];
    uint8_t out[TFW_VAULT_CHECK_ITEM + 8u];
    uint8_t h[TFW_VAULT_CHECK_H];
    size_t len = sizeof(out);
    tfw_vault_check_fill_bytes(in, sizeof(in), 1u);
    memset(out, 0, sizeof(out));
    if (!tfw_vault_check_store(s, in, sizeof(in), h, TFW_VAULT_TA_VEC_SUCCESS))
        return 0;
    return tfw_vault_check_fetch(s, h, out, &len, TFW_VAULT_TA_VEC_SUCCESS) &&
           len == sizeof(in) && memcmp(out, in, sizeof(in)) == 0 &&
           tfw_vault_check_wipe(s, h, TFW_VAULT_TA_VEC_SUCCESS);
}

/* WIPE answers success, and the handle no longer fetches. */
static int tfw_vault_check_wipe_case(TEEC_Session *s, uint8_t h[TFW_VAULT_CHECK_H])
{
    uint8_t in[TFW_VAULT_CHECK_ITEM];
    uint8_t out[TFW_VAULT_CHECK_ITEM];
    size_t len = sizeof(out);
    tfw_vault_check_fill_bytes(in, sizeof(in), 2u);
    return tfw_vault_check_store(s, in, sizeof(in), h, TFW_VAULT_TA_VEC_SUCCESS) &&
           tfw_vault_check_wipe(s, h, TFW_VAULT_TA_VEC_SUCCESS) &&
           tfw_vault_check_fetch(s, h, out, &len, TFW_VAULT_TA_VEC_ITEM_NOT_FOUND);
}

/* The wiped handle answers ITEM_NOT_FOUND to FETCH and to a second WIPE. */
static int tfw_vault_check_fetch_wiped(TEEC_Session *s, const uint8_t h[TFW_VAULT_CHECK_H])
{
    uint8_t out[TFW_VAULT_CHECK_ITEM];
    size_t len = sizeof(out);
    return tfw_vault_check_fetch(s, h, out, &len, TFW_VAULT_TA_VEC_ITEM_NOT_FOUND) &&
           tfw_vault_check_wipe(s, h, TFW_VAULT_TA_VEC_ITEM_NOT_FOUND);
}

/* Store, wipe and store again: no handle repeats. */
static int tfw_vault_check_handle_fresh(TEEC_Session *s)
{
    uint8_t in[TFW_VAULT_CHECK_ITEM];
    size_t i;
    size_t j;
    tfw_vault_check_fill_bytes(in, sizeof(in), 3u);
    for (i = 0; i < TFW_VAULT_CHECK_ROUNDS; i++) {
        /* Cleared first: a STORE that writes no handle leaves the same bytes in
         * every round, not a handle an earlier run left behind. */
        memset(tfw_vault_check_fresh[i], 0, TFW_VAULT_CHECK_H);
        if (!tfw_vault_check_store(s, in, sizeof(in), tfw_vault_check_fresh[i],
                                   TFW_VAULT_TA_VEC_SUCCESS) ||
            !tfw_vault_check_wipe(s, tfw_vault_check_fresh[i], TFW_VAULT_TA_VEC_SUCCESS))
            return 0;
        for (j = 0; j < i; j++) {
            if (memcmp(tfw_vault_check_fresh[j], tfw_vault_check_fresh[i], TFW_VAULT_CHECK_H) == 0)
                return 0;
        }
    }
    return 1;
}

/*
 * Items of ITEM_MAX bytes until the heap is full: the store that does not fit
 * answers OUT_OF_MEMORY, after at least one and no more than the build's heap
 * can hold. Every item stored is wiped, and then a small store and fetch
 * succeed. *held is the count that fitted.
 */
static int tfw_vault_check_store_over(TEEC_Session *s, uint32_t *held)
{
    uint8_t out[TFW_VAULT_CHECK_ITEM];
    uint8_t h[TFW_VAULT_CHECK_H];
    size_t len = sizeof(out);
    size_t n = 0;
    size_t i;
    int full = 0;
    int ok = 1;
    tfw_vault_check_fill_bytes(tfw_vault_check_big, sizeof(tfw_vault_check_big), 4u);
    while (n < TFW_VAULT_CHECK_FILL && !full) {
        if (tfw_vault_check_store(s, tfw_vault_check_big, sizeof(tfw_vault_check_big),
                                  tfw_vault_check_fill[n], TFW_VAULT_TA_VEC_SUCCESS))
            n++;
        else
            full = 1;
    }
    *held = (uint32_t)n;
    if (full) {
        /* The refused store again, judged on its status this time. */
        ok = tfw_vault_check_store(s, tfw_vault_check_big, sizeof(tfw_vault_check_big), h,
                                   TFW_VAULT_TA_VEC_OUT_OF_MEMORY);
    }
    for (i = 0; i < n; i++)
        ok = tfw_vault_check_wipe(s, tfw_vault_check_fill[i], TFW_VAULT_TA_VEC_SUCCESS) && ok;
    if (!full || !ok || n == 0u || n * TFW_VAULT_TA_VEC_ITEM_MAX > TFW_VAULT_DATA_SIZE)
        return 0;
    return tfw_vault_check_store(s, tfw_vault_check_big, TFW_VAULT_CHECK_ITEM, h,
                                 TFW_VAULT_TA_VEC_SUCCESS) &&
           tfw_vault_check_fetch(s, h, out, &len, TFW_VAULT_TA_VEC_SUCCESS) &&
           len == TFW_VAULT_CHECK_ITEM && memcmp(out, tfw_vault_check_big, len) == 0 &&
           tfw_vault_check_wipe(s, h, TFW_VAULT_TA_VEC_SUCCESS);
}

/* A buffer one byte short answers SHORT_BUFFER, the size needed, and nothing copied. */
static int tfw_vault_check_fetch_short(TEEC_Session *s)
{
    uint8_t in[TFW_VAULT_CHECK_ITEM];
    uint8_t out[TFW_VAULT_CHECK_ITEM];
    uint8_t h[TFW_VAULT_CHECK_H];
    size_t len = sizeof(out) - 1u;
    size_t i;
    int ok;
    uint8_t d = 0u;
    tfw_vault_check_fill_bytes(in, sizeof(in), 5u);
    memset(out, 0, sizeof(out));
    if (!tfw_vault_check_store(s, in, sizeof(in), h, TFW_VAULT_TA_VEC_SUCCESS))
        return 0;
    ok = tfw_vault_check_fetch(s, h, out, &len, TFW_VAULT_TA_VEC_SHORT_BUFFER) &&
         len == sizeof(in);
    for (i = 0; i < sizeof(out); i++)
        d |= out[i];
    return tfw_vault_check_wipe(s, h, TFW_VAULT_TA_VEC_SUCCESS) && ok && d == 0u;
}

/* Each item command, called with another's paramTypes, answers BAD_PARAMETERS. */
static int tfw_vault_check_bad_types(TEEC_Session *s)
{
    return tfw_vault_check_types(s, TFW_VAULT_TA_VEC_CMD_STORE, TFW_VAULT_TA_VEC_PT_WIPE,
                                 TFW_VAULT_TA_VEC_BAD_PARAMETERS) &&
           tfw_vault_check_types(s, TFW_VAULT_TA_VEC_CMD_FETCH, TFW_VAULT_TA_VEC_PT_LIST,
                                 TFW_VAULT_TA_VEC_BAD_PARAMETERS) &&
           tfw_vault_check_types(s, TFW_VAULT_TA_VEC_CMD_WIPE, TFW_VAULT_TA_VEC_PT_STORE,
                                 TFW_VAULT_TA_VEC_BAD_PARAMETERS) &&
           tfw_vault_check_types(s, TFW_VAULT_TA_VEC_CMD_GET_INFO, TFW_VAULT_TA_VEC_PT_WIPE,
                                 TFW_VAULT_TA_VEC_BAD_PARAMETERS);
}

/* The reserved id, the last id and the first unassigned maintenance id. */
static int tfw_vault_check_unknown(TEEC_Session *s)
{
    static const uint32_t ids[] = { 0x00000000u, 0xFFFFFFFFu, 0x00000103u };
    size_t i;
    for (i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
        if (!tfw_vault_check_types(s, ids[i], TFW_VAULT_TA_VEC_PT_GET_INFO,
                                   TFW_VAULT_TA_VEC_NOT_SUPPORTED))
            return 0;
    }
    return 1;
}

/* This session is no maintenance identity: both MAINT_* answer ACCESS_DENIED. */
static int tfw_vault_check_maint_refused(TEEC_Session *s)
{
    uint32_t a;
    uint32_t b;
    return tfw_vault_check_value(s, TFW_VAULT_TA_VEC_CMD_MAINT_STATS,
                                 TFW_VAULT_TA_VEC_ACCESS_DENIED, &a, &b) &&
           tfw_vault_check_value(s, TFW_VAULT_TA_VEC_CMD_MAINT_WIPE_ALL,
                                 TFW_VAULT_TA_VEC_ACCESS_DENIED, &a, &b);
}

/* A session as this process's effective group, the login the TA binds the items to. */
static TEEC_Result tfw_vault_check_open(TEEC_Context *ctx, TEEC_Session *s, const TEEC_UUID *uuid,
                                        uint32_t *origin)
{
    gid_t gid = getegid();
    TEEC_Operation op;
    tfw_check_op(&op, TEEC_PARAM_TYPES(TEEC_NONE, TEEC_NONE, TEEC_NONE, TEEC_NONE));
    return TEEC_OpenSession(ctx, s, uuid, TEEC_LOGIN_GROUP, &gid, &op, origin);
}

/*
 * An item outlives the last session: stored through *s, which is the only one
 * and which this closes, it fetches back through a new session.
 */
static int tfw_vault_check_kept_alive(TEEC_Context *ctx, const TEEC_UUID *uuid, TEEC_Session *s)
{
    uint8_t in[TFW_VAULT_CHECK_ITEM];
    uint8_t out[TFW_VAULT_CHECK_ITEM + 8u];
    uint8_t h[TFW_VAULT_CHECK_H];
    size_t len = sizeof(out);
    TEEC_Session next;
    uint32_t origin = 0;
    int stored;
    int fetched;
    int wiped;
    tfw_vault_check_fill_bytes(in, sizeof(in), 6u);
    memset(out, 0, sizeof(out));
    stored = tfw_vault_check_store(s, in, sizeof(in), h, TFW_VAULT_TA_VEC_SUCCESS);
    TEEC_CloseSession(s);
    if (!stored || tfw_vault_check_open(ctx, &next, uuid, &origin) != TEEC_SUCCESS)
        return 0;
    fetched = tfw_vault_check_fetch(&next, h, out, &len, TFW_VAULT_TA_VEC_SUCCESS) &&
              len == sizeof(in) && memcmp(out, in, sizeof(in)) == 0;
    /* Wiped whatever the fetch answered: a kept-alive instance would hold it until reboot. */
    wiped = tfw_vault_check_wipe(&next, h, TFW_VAULT_TA_VEC_SUCCESS);
    TEEC_CloseSession(&next);
    return fetched && wiped;
}

/* A public session is refused by the TA with ACCESS_DENIED, and leaves no session. */
static int tfw_vault_check_public_refused(TEEC_Context *ctx, const TEEC_UUID *uuid)
{
    TEEC_Session s;
    TEEC_Operation op;
    uint32_t origin = 0;
    TEEC_Result rc;
    tfw_check_op(&op, TEEC_PARAM_TYPES(TEEC_NONE, TEEC_NONE, TEEC_NONE, TEEC_NONE));
    rc = TEEC_OpenSession(ctx, &s, uuid, TEEC_LOGIN_PUBLIC, NULL, &op, &origin);
    if (rc == TEEC_SUCCESS) {
        TEEC_CloseSession(&s);
        return 0;
    }
    return tfw_check_answer(rc, origin, TFW_VAULT_TA_VEC_ACCESS_DENIED);
}

int tfw_vault_check(FILE *out)
{
    const TEEC_UUID uuid = TFW_VAULT_TA_UUID;
    struct tfw_check c = { out, 0, 0 };
    uint8_t wiped[TFW_VAULT_CHECK_H];
    TEEC_Context ctx;
    TEEC_Session s;
    uint32_t origin = 0;
    uint32_t held = 0;
    TEEC_Result rc;
    int wipe_ok;

    fprintf(out, "tfw-ta-check: vault built with heap %u bytes, maintenance login 0x%08x\n",
            (unsigned)TFW_VAULT_DATA_SIZE, (unsigned)TFW_VAULT_MAINT_LOGIN);
    rc = TEEC_InitializeContext(NULL, &ctx);
    if (rc != TEEC_SUCCESS) {
        fprintf(out, "tfw-ta-check: FAIL vault context 0x%08x\n", (unsigned)rc);
        return -1;
    }
    rc = tfw_vault_check_open(&ctx, &s, &uuid, &origin);
    if (rc != TEEC_SUCCESS) {
        fprintf(out, "tfw-ta-check: FAIL vault session 0x%08x origin %u\n", (unsigned)rc,
                (unsigned)origin);
        TEEC_FinalizeContext(&ctx);
        return -1;
    }

    tfw_check_verdict(&c, "vault-get-info", tfw_vault_check_get_info(&s));
    tfw_check_verdict(&c, "vault-store-fetch", tfw_vault_check_store_fetch(&s));
    wipe_ok = tfw_vault_check_wipe_case(&s, wiped);
    tfw_check_verdict(&c, "vault-wipe", wipe_ok);
    tfw_check_verdict(&c, "vault-fetch-wiped", wipe_ok && tfw_vault_check_fetch_wiped(&s, wiped));
    tfw_check_verdict(&c, "vault-handle-fresh", tfw_vault_check_handle_fresh(&s));
    tfw_check_verdict(&c, "vault-store-over", tfw_vault_check_store_over(&s, &held));
    fprintf(out, "tfw-ta-check: vault heap held %u items of %u bytes\n", (unsigned)held,
            (unsigned)TFW_VAULT_TA_VEC_ITEM_MAX);
    tfw_check_verdict(&c, "vault-fetch-short", tfw_vault_check_fetch_short(&s));
    tfw_check_verdict(&c, "vault-bad-types", tfw_vault_check_bad_types(&s));
    tfw_check_verdict(&c, "vault-unknown-id", tfw_vault_check_unknown(&s));
    tfw_check_verdict(&c, "vault-maint-refused", tfw_vault_check_maint_refused(&s));
    tfw_check_verdict(&c, "vault-kept-alive", tfw_vault_check_kept_alive(&ctx, &uuid, &s));
    tfw_check_verdict(&c, "vault-public-refused", tfw_vault_check_public_refused(&ctx, &uuid));
    TEEC_FinalizeContext(&ctx);

    fprintf(out, "tfw-ta-check: vault %s, %d of %d passed\n", c.failed ? "FAIL" : "PASS",
            c.passed, c.passed + c.failed);
    return c.failed;
}
