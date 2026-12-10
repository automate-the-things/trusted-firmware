/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The vault trusted application's interface (#1389) on the host: every
 * literal of optee/ta/include/tfw_vault_ta.h against the hand-written vectors
 * of optee/testdata/vault_vectors.h and the GP headers' own names, so a
 * renumbered id, a changed layout or a moved status fails here before a client
 * (go-enclave #549) sees it. Then the access rules (owner decision, ruling
 * 1876, item 491) on optee/vault/tfw_vault_core.c, which the TA wraps: public
 * login refused, another client's items invisible, handles random, the
 * maintenance set only for the maintenance identity. Then the TA,
 * optee/vault/tfw_vault_ta.c, through the TEE Client API and the host's TEE of
 * test/mock/gp_bridge.c: logins, paramTypes, ids, the round trip, other
 * clients, the maintenance set, and the wipe at the instance's end.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <tee_internal_api.h>
#include <tee_client_api.h>

#include "unity.h"
#include "tfw_ta.h"
#include "tfw_vault_ta.h"
#include "tfw_vault_core.h"
#include "gp_bridge.h"
#include "check.h"
#include "tee_crypto_mock.h"
#include "tee_session_mock.h"
/* By its path: the firmware's own testdata/ is on the -I list. */
#include "../../optee/testdata/vault_vectors.h"

void setUp(void) {}
void tearDown(void) {}

static void test_the_uuid_is_the_vector_in_rfc9562_order(void)
{
    static const TEEC_UUID u = TFW_VAULT_TA_UUID;
    TEST_ASSERT_EQUAL_HEX32(0x5d6a0cd6u, u.timeLow);
    TEST_ASSERT_EQUAL_HEX16(0x896fu, u.timeMid);
    TEST_ASSERT_EQUAL_HEX16(0x4bf2u, u.timeHiAndVersion);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(TFW_VAULT_TA_VEC_UUID + 8, u.clockSeqAndNode, 8);
    TEST_ASSERT_EQUAL_HEX8(0x5d, TFW_VAULT_TA_VEC_UUID[0]);
    TEST_ASSERT_EQUAL_HEX8(0xd6, TFW_VAULT_TA_VEC_UUID[3]);
    TEST_ASSERT_EQUAL_HEX8(0x89, TFW_VAULT_TA_VEC_UUID[4]);
    TEST_ASSERT_EQUAL_HEX8(0x6f, TFW_VAULT_TA_VEC_UUID[5]);
    TEST_ASSERT_EQUAL_HEX8(0x4b, TFW_VAULT_TA_VEC_UUID[6]);
    TEST_ASSERT_EQUAL_HEX8(0xf2, TFW_VAULT_TA_VEC_UUID[7]);
    TEST_ASSERT_EQUAL_HEX8(0x40, TFW_VAULT_TA_VEC_UUID[6] & 0xF0); /* version 4 */
    TEST_ASSERT_EQUAL_HEX8(0x80, TFW_VAULT_TA_VEC_UUID[8] & 0xC0); /* RFC 9562 variant */
}

static void test_the_uuid_is_not_the_first_tas(void)
{
    static const TEEC_UUID vault = TFW_VAULT_TA_UUID;
    static const TEEC_UUID first = TFW_TA_UUID;
    TEST_ASSERT_FALSE(vault.timeLow == first.timeLow && vault.timeMid == first.timeMid &&
                      vault.timeHiAndVersion == first.timeHiAndVersion &&
                      memcmp(vault.clockSeqAndNode, first.clockSeqAndNode, 8) == 0);
}

static void test_the_logins_are_the_vectors_and_the_gp_values(void)
{
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_LOGIN_GROUP, TFW_VAULT_TA_LOGIN_GROUP);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_LOGIN_APPLICATION, TFW_VAULT_TA_LOGIN_APPLICATION);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_LOGIN_USER_APPLICATION,
                            TFW_VAULT_TA_LOGIN_USER_APPLICATION);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_LOGIN_GROUP_APPLICATION,
                            TFW_VAULT_TA_LOGIN_GROUP_APPLICATION);
    TEST_ASSERT_EQUAL_HEX32(TEEC_LOGIN_GROUP, TFW_VAULT_TA_LOGIN_GROUP);
    TEST_ASSERT_EQUAL_HEX32(TEEC_LOGIN_APPLICATION, TFW_VAULT_TA_LOGIN_APPLICATION);
    TEST_ASSERT_EQUAL_HEX32(TEEC_LOGIN_USER_APPLICATION, TFW_VAULT_TA_LOGIN_USER_APPLICATION);
    TEST_ASSERT_EQUAL_HEX32(TEEC_LOGIN_GROUP_APPLICATION, TFW_VAULT_TA_LOGIN_GROUP_APPLICATION);
    TEST_ASSERT_EQUAL_HEX32(TEE_LOGIN_GROUP, TFW_VAULT_TA_LOGIN_GROUP);
    TEST_ASSERT_EQUAL_HEX32(TEE_LOGIN_APPLICATION, TFW_VAULT_TA_LOGIN_APPLICATION);
}

static void test_the_command_ids_are_the_vectors(void)
{
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_CMD_GET_INFO, TFW_VAULT_TA_CMD_GET_INFO);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_CMD_STORE, TFW_VAULT_TA_CMD_STORE);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_CMD_FETCH, TFW_VAULT_TA_CMD_FETCH);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_CMD_WIPE, TFW_VAULT_TA_CMD_WIPE);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_CMD_LIST, TFW_VAULT_TA_CMD_LIST);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_CMD_MAINT_STATS, TFW_VAULT_TA_CMD_MAINT_STATS);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_CMD_MAINT_WIPE_ALL, TFW_VAULT_TA_CMD_MAINT_WIPE_ALL);
}

static void test_the_param_types_are_the_vectors_and_the_gp_layouts(void)
{
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_PT_GET_INFO, TFW_VAULT_TA_PT_GET_INFO);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_PT_STORE, TFW_VAULT_TA_PT_STORE);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_PT_FETCH, TFW_VAULT_TA_PT_FETCH);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_PT_WIPE, TFW_VAULT_TA_PT_WIPE);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_PT_LIST, TFW_VAULT_TA_PT_LIST);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_PT_MAINT_STATS, TFW_VAULT_TA_PT_MAINT_STATS);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_PT_MAINT_WIPE_ALL, TFW_VAULT_TA_PT_MAINT_WIPE_ALL);
    TEST_ASSERT_EQUAL_HEX32(TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_OUTPUT, TEE_PARAM_TYPE_NONE,
                                            TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE),
                            TFW_VAULT_TA_PT_GET_INFO);
    TEST_ASSERT_EQUAL_HEX32(TEE_PARAM_TYPES(TEE_PARAM_TYPE_MEMREF_INPUT, TEE_PARAM_TYPE_MEMREF_OUTPUT,
                                            TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE),
                            TFW_VAULT_TA_PT_STORE);
    TEST_ASSERT_EQUAL_HEX32(TEE_PARAM_TYPES(TEE_PARAM_TYPE_MEMREF_INPUT, TEE_PARAM_TYPE_MEMREF_OUTPUT,
                                            TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE),
                            TFW_VAULT_TA_PT_FETCH);
    TEST_ASSERT_EQUAL_HEX32(TEE_PARAM_TYPES(TEE_PARAM_TYPE_MEMREF_INPUT, TEE_PARAM_TYPE_NONE,
                                            TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE),
                            TFW_VAULT_TA_PT_WIPE);
    TEST_ASSERT_EQUAL_HEX32(TEE_PARAM_TYPES(TEE_PARAM_TYPE_MEMREF_OUTPUT, TEE_PARAM_TYPE_NONE,
                                            TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE),
                            TFW_VAULT_TA_PT_LIST);
    TEST_ASSERT_EQUAL_HEX32(TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_OUTPUT, TEE_PARAM_TYPE_NONE,
                                            TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE),
                            TFW_VAULT_TA_PT_MAINT_STATS);
    TEST_ASSERT_EQUAL_HEX32(TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_OUTPUT, TEE_PARAM_TYPE_NONE,
                                            TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE),
                            TFW_VAULT_TA_PT_MAINT_WIPE_ALL);
}

static void test_the_version_bounds_and_handle_are_the_vectors(void)
{
    TEST_ASSERT_EQUAL_UINT32(TFW_VAULT_TA_VEC_INFO_VERSION, TFW_VAULT_TA_INTERFACE_VERSION);
    TEST_ASSERT_EQUAL_UINT32(TFW_VAULT_TA_VEC_INFO_FLAGS, TFW_VAULT_TA_INFO_FLAGS);
    TEST_ASSERT_EQUAL_UINT32(TFW_VAULT_TA_VEC_ITEM_MIN, TFW_VAULT_TA_ITEM_MIN);
    TEST_ASSERT_EQUAL_UINT32(TFW_VAULT_TA_VEC_ITEM_MAX, TFW_VAULT_TA_ITEM_MAX);
    TEST_ASSERT_EQUAL_UINT32(TFW_VAULT_TA_VEC_HANDLE_SIZE, TFW_VAULT_TA_HANDLE_SIZE);
}

static void test_the_status_codes_are_the_vectors_and_the_gp_values(void)
{
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_SUCCESS, TFW_VAULT_TA_SUCCESS);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_GENERIC, TFW_VAULT_TA_GENERIC);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_ACCESS_DENIED, TFW_VAULT_TA_ACCESS_DENIED);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_BAD_PARAMETERS, TFW_VAULT_TA_BAD_PARAMETERS);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_ITEM_NOT_FOUND, TFW_VAULT_TA_ITEM_NOT_FOUND);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_NOT_SUPPORTED, TFW_VAULT_TA_NOT_SUPPORTED);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_OUT_OF_MEMORY, TFW_VAULT_TA_OUT_OF_MEMORY);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_SHORT_BUFFER, TFW_VAULT_TA_SHORT_BUFFER);
    TEST_ASSERT_EQUAL_HEX32(TEE_SUCCESS, TFW_VAULT_TA_SUCCESS);
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_GENERIC, TFW_VAULT_TA_GENERIC);
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_ACCESS_DENIED, TFW_VAULT_TA_ACCESS_DENIED);
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_BAD_PARAMETERS, TFW_VAULT_TA_BAD_PARAMETERS);
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_ITEM_NOT_FOUND, TFW_VAULT_TA_ITEM_NOT_FOUND);
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_NOT_SUPPORTED, TFW_VAULT_TA_NOT_SUPPORTED);
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_OUT_OF_MEMORY, TFW_VAULT_TA_OUT_OF_MEMORY);
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_SHORT_BUFFER, TFW_VAULT_TA_SHORT_BUFFER);
}

/* The access rules (owner decision, ruling 1876, item 491), on the core. */

#define HS TFW_VAULT_TA_HANDLE_SIZE

/* A counter fed through a mixing step, so handles are distinct but repeatable. */
static uint32_t rng_state;
static int rng_fail;
static int rng_mix(void *ctx, uint8_t *out, size_t len)
{
    (void)ctx;
    if (rng_fail) {
        return -1;
    }
    for (size_t i = 0; i < len; i++) {
        rng_state = rng_state * 1103515245u + 12345u;
        out[i] = (uint8_t)(rng_state >> 16);
    }
    return 0;
}

/* Answers the same bytes every time: every draw after the first collides. */
static int rng_stuck(void *ctx, uint8_t *out, size_t len)
{
    (void)ctx;
    memset(out, 0xA5, len);
    return 0;
}

static int alloc_fail;
/* Blocks the core holds: alloc_t adds one, release_t takes one away. */
static long alloc_live;
static void *alloc_t(size_t n)
{
    void *p = alloc_fail ? NULL : malloc(n);
    if (p != NULL) {
        alloc_live++;
    }
    return p;
}

static void release_t(void *p)
{
    if (p != NULL) {
        alloc_live--;
    }
    free(p);
}

static const tfw_vault_id_t client_a = {TEE_LOGIN_APPLICATION, {0xA1, 0x01}};
static const tfw_vault_id_t client_b = {TEE_LOGIN_APPLICATION, {0xB2, 0x02}};
static const tfw_vault_id_t client_a_group = {TEE_LOGIN_GROUP, {0xA1, 0x01}};
static const tfw_vault_id_t maint = {TEE_LOGIN_GROUP_APPLICATION, {0x3C, 0x03}};

static tfw_vault_t vault;

static void vault_up(tfw_vault_rng_fn rng)
{
    rng_state = 1;
    rng_fail = 0;
    alloc_fail = 0;
    alloc_live = 0;
    tfw_vault_init(&vault, &maint, rng, NULL, alloc_t, release_t);
}

static void store_ok(const tfw_vault_id_t *who, const char *s, uint8_t *h)
{
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS,
                            tfw_vault_store(&vault, who, (const uint8_t *)s, strlen(s), h, HS));
}

static void test_public_and_user_logins_are_refused(void)
{
    vault_up(rng_mix);
    static const uint32_t refused[] = {TEE_LOGIN_PUBLIC, TEE_LOGIN_USER, 3u, 7u,
                                       TEE_LOGIN_TRUSTED_APP, 0x80000000u};
    static const uint32_t accepted[] = {TEE_LOGIN_GROUP, TEE_LOGIN_APPLICATION,
                                        TEE_LOGIN_USER_APPLICATION, TEE_LOGIN_GROUP_APPLICATION};
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        tfw_vault_id_t id = client_a;
        id.login = refused[i];
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ACCESS_DENIED, tfw_vault_open(&vault, &id));
        uint8_t h[HS];
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ACCESS_DENIED,
                                tfw_vault_store(&vault, &id, (const uint8_t *)"x", 1, h, HS));
    }
    for (size_t i = 0; i < sizeof(accepted) / sizeof(accepted[0]); i++) {
        tfw_vault_id_t id = client_a;
        id.login = accepted[i];
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_open(&vault, &id));
    }
    uint32_t n = 1;
    uint32_t b = 1;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_maint_stats(&vault, &maint, &n, &b));
    TEST_ASSERT_EQUAL_UINT32(0, n);
    tfw_vault_fini(&vault);
}

static void test_a_client_fetches_and_wipes_its_own_item(void)
{
    vault_up(rng_mix);
    uint8_t h[HS];
    store_ok(&client_a, "secret-a", h);
    uint8_t out[32];
    size_t len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS,
                            tfw_vault_fetch(&vault, &client_a, h, HS, out, &len));
    TEST_ASSERT_EQUAL_size_t(8, len);
    TEST_ASSERT_EQUAL_MEMORY("secret-a", out, 8);
    len = 3;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SHORT_BUFFER,
                            tfw_vault_fetch(&vault, &client_a, h, HS, out, &len));
    TEST_ASSERT_EQUAL_size_t(8, len);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_wipe(&vault, &client_a, h, HS));
    len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND,
                            tfw_vault_fetch(&vault, &client_a, h, HS, out, &len));
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND, tfw_vault_wipe(&vault, &client_a, h, HS));
    tfw_vault_fini(&vault);
}

static void test_another_clients_handle_answers_not_found(void)
{
    vault_up(rng_mix);
    uint8_t h[HS];
    store_ok(&client_a, "secret-a", h);
    uint8_t out[32];
    const tfw_vault_id_t *others[] = {&client_b, &client_a_group, &maint};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        size_t len = sizeof(out);
        memset(out, 0, sizeof(out));
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND,
                                tfw_vault_fetch(&vault, others[i], h, HS, out, &len));
        TEST_ASSERT_EQUAL_size_t(sizeof(out), len);
        TEST_ASSERT_EACH_EQUAL_HEX8(0, out, sizeof(out));
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND,
                                tfw_vault_wipe(&vault, others[i], h, HS));
    }
    /* Still there for its owner. */
    size_t len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS,
                            tfw_vault_fetch(&vault, &client_a, h, HS, out, &len));
    tfw_vault_fini(&vault);
}

static void test_list_answers_only_the_callers_handles(void)
{
    vault_up(rng_mix);
    uint8_t a1[HS], a2[HS], b1[HS];
    store_ok(&client_a, "a1", a1);
    store_ok(&client_b, "b1", b1);
    store_ok(&client_a, "a2", a2);
    uint8_t out[4 * HS];
    size_t len = HS;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SHORT_BUFFER, tfw_vault_list(&vault, &client_a, out, &len));
    TEST_ASSERT_EQUAL_size_t(2 * HS, len);
    len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_list(&vault, &client_a, out, &len));
    TEST_ASSERT_EQUAL_size_t(2 * HS, len);
    int saw_a1 = memcmp(out, a1, HS) == 0 || memcmp(out + HS, a1, HS) == 0;
    int saw_a2 = memcmp(out, a2, HS) == 0 || memcmp(out + HS, a2, HS) == 0;
    TEST_ASSERT_TRUE(saw_a1 && saw_a2);
    TEST_ASSERT_TRUE(memcmp(out, b1, HS) != 0 && memcmp(out + HS, b1, HS) != 0);
    len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_list(&vault, &client_b, out, &len));
    TEST_ASSERT_EQUAL_size_t(HS, len);
    TEST_ASSERT_EQUAL_MEMORY(b1, out, HS);
    len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_list(&vault, &maint, out, &len));
    TEST_ASSERT_EQUAL_size_t(0, len);
    tfw_vault_fini(&vault);
}

static void test_handles_are_random_not_sequential(void)
{
    vault_up(rng_mix);
    uint8_t h[8][HS];
    for (size_t i = 0; i < 8; i++) {
        store_ok(&client_a, "x", h[i]);
    }
    for (size_t i = 0; i < 8; i++) {
        uint8_t zero[HS] = {0};
        TEST_ASSERT_TRUE(memcmp(h[i], zero, HS) != 0);
        for (size_t j = i + 1; j < 8; j++) {
            TEST_ASSERT_TRUE(memcmp(h[i], h[j], HS) != 0);
        }
        if (i > 0) {
            /* Not the previous handle plus one, read either way round. */
            uint32_t lo_prev = (uint32_t)h[i - 1][0] | ((uint32_t)h[i - 1][1] << 8) |
                               ((uint32_t)h[i - 1][2] << 16) | ((uint32_t)h[i - 1][3] << 24);
            uint32_t lo = (uint32_t)h[i][0] | ((uint32_t)h[i][1] << 8) |
                          ((uint32_t)h[i][2] << 16) | ((uint32_t)h[i][3] << 24);
            TEST_ASSERT_TRUE(lo != lo_prev + 1u);
            TEST_ASSERT_TRUE(memcmp(h[i] + 4, h[i - 1] + 4, HS - 4) != 0);
        }
    }
    tfw_vault_fini(&vault);
}

static void test_a_stuck_random_source_still_draws_unique_handles(void)
{
    vault_up(rng_stuck);
    uint8_t h1[HS], h2[HS];
    store_ok(&client_a, "one", h1);
    store_ok(&client_b, "two", h2);
    TEST_ASSERT_FALSE(memcmp(h1, h2, HS) == 0);
    uint32_t n = 0;
    uint32_t b = 0;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_maint_stats(&vault, &maint, &n, &b));
    TEST_ASSERT_EQUAL_UINT32(2, n);
    tfw_vault_fini(&vault);
}

/* The first two draws give the same handle, every later draw another one. */
static int rng_draws;

static int rng_replay(void *ctx, uint8_t *out, size_t len)
{
    (void)ctx;
    memset(out, rng_draws < 2 ? 0xA5 : 0x5A, len);
    rng_draws++;
    return 0;
}

static void test_a_wiped_handle_is_drawn_again_not_reissued(void)
{
    rng_draws = 0;
    vault_up(rng_replay);
    uint8_t h1[HS], h2[HS];
    store_ok(&client_a, "one", h1);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_wipe(&vault, &client_a, h1, HS));
    store_ok(&client_a, "two", h2);
    TEST_ASSERT_FALSE(memcmp(h1, h2, HS) == 0);
    uint8_t out[16];
    size_t len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND,
                            tfw_vault_fetch(&vault, &client_a, h1, HS, out, &len));
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND, tfw_vault_wipe(&vault, &client_a, h1, HS));
    len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_list(&vault, &client_a, out, &len));
    TEST_ASSERT_EQUAL_size_t(HS, len);
    TEST_ASSERT_EQUAL_MEMORY(h2, out, HS);
    uint32_t n = 0;
    uint32_t b = 0;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_maint_stats(&vault, &maint, &n, &b));
    TEST_ASSERT_EQUAL_UINT32(1, n);
    TEST_ASSERT_EQUAL_UINT32(3, b);
    tfw_vault_fini(&vault);
}

/* (c) After MAINT_WIPE_ALL, later STOREs never return an earlier handle. */
static void test_a_handle_wiped_by_wipe_all_is_never_reissued(void)
{
    vault_up(rng_stuck);
    uint8_t before[3][HS], after[3][HS];
    for (size_t i = 0; i < 3; i++) {
        store_ok(&client_a, "one", before[i]);
    }
    uint32_t wiped = 0;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_maint_wipe_all(&vault, &maint, &wiped));
    TEST_ASSERT_EQUAL_UINT32(3, wiped);
    TEST_ASSERT_EQUAL_INT32(0, alloc_live);
    for (size_t i = 0; i < 3; i++) {
        store_ok(i == 0 ? &client_b : &client_a, "two", after[i]);
        for (size_t j = 0; j < 3; j++) {
            TEST_ASSERT_FALSE(memcmp(after[i], before[j], HS) == 0);
        }
    }
    uint8_t out[16];
    size_t len = sizeof(out);
    for (size_t j = 0; j < 3; j++) {
        len = sizeof(out);
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND,
                                tfw_vault_fetch(&vault, &client_a, before[j], HS, out, &len));
    }
    tfw_vault_fini(&vault);
}

/* (b) A wiped handle stays not found, to FETCH, WIPE and LIST, after later STOREs. */
static void test_a_wiped_handle_stays_not_found_after_later_stores(void)
{
    vault_up(rng_stuck);
    uint8_t h1[HS], h[HS];
    store_ok(&client_a, "one", h1);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_wipe(&vault, &client_a, h1, HS));
    for (size_t i = 0; i < 100; i++) {
        store_ok(&client_a, "two", h);
        TEST_ASSERT_FALSE(memcmp(h, h1, HS) == 0);
        uint8_t out[16];
        size_t len = sizeof(out);
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND,
                                tfw_vault_fetch(&vault, &client_a, h1, HS, out, &len));
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND,
                                tfw_vault_wipe(&vault, &client_a, h1, HS));
    }
    static uint8_t listed[100][HS];
    size_t len = sizeof(listed);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS,
                            tfw_vault_list(&vault, &client_a, &listed[0][0], &len));
    TEST_ASSERT_EQUAL_size_t(sizeof(listed), len);
    for (size_t i = 0; i < 100; i++) {
        TEST_ASSERT_FALSE(memcmp(listed[i], h1, HS) == 0);
    }
    tfw_vault_fini(&vault);
}

/*
 * Store and wipe up to TFW_VAULT_RETIRED_MAX handles, one wipe without
 * memory (its zeroed item counts too) and the last item left live: every
 * handle differs, the next STORE answers OUT_OF_MEMORY, wiping the live item
 * still works and leaves the records at the cap, and fini frees every block.
 */
#define PAIRS 1000u

/* (a) A thousand STORE and WIPE pairs all succeed and no handle repeats. */
static void test_a_thousand_store_wipe_pairs_never_repeat_a_handle(void)
{
    static uint8_t seen[PAIRS][HS];
    vault_up(rng_mix);
    for (size_t i = 0; i < PAIRS; i++) {
        store_ok(i % 2 == 0 ? &client_a : &client_b, "k", seen[i]);
        TEST_ASSERT_EQUAL_HEX32(
            TFW_VAULT_TA_SUCCESS,
            tfw_vault_wipe(&vault, i % 2 == 0 ? &client_a : &client_b, seen[i], HS));
    }
    for (size_t i = 0; i < PAIRS; i++) {
        for (size_t j = 0; j < i; j++) {
            TEST_ASSERT_NOT_EQUAL(0, memcmp(seen[i], seen[j], HS));
        }
    }
    tfw_vault_fini(&vault);
}

/* (d) STORE and WIPE pairs do not grow the memory held: a wipe frees the item. */
static void test_store_wipe_pairs_do_not_grow_memory(void)
{
    vault_up(rng_stuck);
    uint8_t keep[HS], h[HS];
    store_ok(&client_a, "kept", keep);
    TEST_ASSERT_EQUAL_INT32(1, alloc_live);
    for (size_t i = 0; i < PAIRS; i++) {
        store_ok(&client_b, "k", h);
        TEST_ASSERT_EQUAL_INT32(2, alloc_live);
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_wipe(&vault, &client_b, h, HS));
        TEST_ASSERT_EQUAL_INT32(1, alloc_live);
    }
    tfw_vault_fini(&vault);
    TEST_ASSERT_EQUAL_INT32(0, alloc_live);
}

/* The serial never wraps: at its last value STORE is refused and keeps nothing. */
static void test_store_is_refused_when_the_serial_would_wrap(void)
{
    vault_up(rng_mix);
    vault.serial = UINT64_MAX;
    uint8_t h[HS];
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_GENERIC,
                            tfw_vault_store(&vault, &client_a, (const uint8_t *)"k", 1, h, HS));
    TEST_ASSERT_EQUAL_INT32(0, alloc_live);
    TEST_ASSERT_TRUE(vault.serial == UINT64_MAX);
    tfw_vault_fini(&vault);
}

static void test_store_refuses_bad_parameters_and_keeps_nothing(void)
{
    vault_up(rng_mix);
    uint8_t h[HS];
    static uint8_t big[TFW_VAULT_TA_ITEM_MAX + 1];
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_BAD_PARAMETERS,
                            tfw_vault_store(&vault, &client_a, big, 0, h, HS));
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_BAD_PARAMETERS,
                            tfw_vault_store(&vault, &client_a, big, sizeof(big), h, HS));
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS,
                            tfw_vault_store(&vault, &client_a, big, sizeof(big) - 1, h, HS));
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_BAD_PARAMETERS,
                            tfw_vault_store(&vault, &client_a, big, 1, h, HS - 1));
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_BAD_PARAMETERS, tfw_vault_wipe(&vault, &client_a, h, 8));
    alloc_fail = 1;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_OUT_OF_MEMORY,
                            tfw_vault_store(&vault, &client_a, big, 1, h, HS));
    alloc_fail = 0;
    rng_fail = 1;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_GENERIC,
                            tfw_vault_store(&vault, &client_a, big, 1, h, HS));
    uint32_t n = 0;
    uint32_t b = 0;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_maint_stats(&vault, &maint, &n, &b));
    TEST_ASSERT_EQUAL_UINT32(1, n);
    TEST_ASSERT_EQUAL_UINT32(TFW_VAULT_TA_ITEM_MAX, b);
    tfw_vault_fini(&vault);
}

static void test_maintenance_is_refused_to_ordinary_sessions(void)
{
    vault_up(rng_mix);
    uint8_t h[HS];
    store_ok(&client_a, "secret-a", h);
    const tfw_vault_id_t *ordinary[] = {&client_a, &client_b, &client_a_group};
    tfw_vault_id_t maint_public = maint;
    maint_public.login = TEE_LOGIN_PUBLIC;
    tfw_vault_id_t maint_other_login = maint;
    maint_other_login.login = TEE_LOGIN_APPLICATION;
    for (size_t i = 0; i < 5; i++) {
        const tfw_vault_id_t *who = i < 3 ? ordinary[i] : (i == 3 ? &maint_public : &maint_other_login);
        uint32_t n = 7;
        uint32_t b = 7;
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ACCESS_DENIED, tfw_vault_maint_stats(&vault, who, &n, &b));
        TEST_ASSERT_EQUAL_UINT32(7, n);
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ACCESS_DENIED, tfw_vault_maint_wipe_all(&vault, who, &n));
    }
    uint8_t out[16];
    size_t len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS,
                            tfw_vault_fetch(&vault, &client_a, h, HS, out, &len));
    tfw_vault_fini(&vault);
}

static void test_maintenance_identity_counts_and_wipes_all(void)
{
    vault_up(rng_mix);
    uint8_t a[HS], b1[HS];
    store_ok(&client_a, "aaaa", a);
    store_ok(&client_b, "bbbbbb", b1);
    uint32_t n = 0;
    uint32_t bytes = 0;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_maint_stats(&vault, &maint, &n, &bytes));
    TEST_ASSERT_EQUAL_UINT32(2, n);
    TEST_ASSERT_EQUAL_UINT32(10, bytes);
    uint32_t wiped = 0;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_maint_wipe_all(&vault, &maint, &wiped));
    TEST_ASSERT_EQUAL_UINT32(2, wiped);
    uint8_t out[16];
    size_t len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND,
                            tfw_vault_fetch(&vault, &client_a, a, HS, out, &len));
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_maint_stats(&vault, &maint, &n, &bytes));
    TEST_ASSERT_EQUAL_UINT32(0, n);
    TEST_ASSERT_EQUAL_UINT32(0, bytes);
    tfw_vault_fini(&vault);
}

/*
 * The TA (optee/vault/tfw_vault_ta.c) through the TEE Client API and
 * test/mock/gp_bridge.c: one instance kept alive across sessions, each
 * session with its own login and client UUID. The maintenance identity is the
 * build's: TFW_VAULT_MAINT_LOGIN and TFW_VAULT_MAINT_UUID, from mk/host.mk.
 */
static const TEEC_UUID vault_uuid = TFW_VAULT_TA_UUID;
static const uint8_t maint_uuid[16] = { TFW_VAULT_MAINT_UUID };
static TEEC_Context ta_ctx;

static void ta_up(void)
{
    tfw_gp_mock_reset();
    tfw_tee_session_mock_reset();
    tfw_tee_crypto_mock_reset();
    tfw_gp_mock.uuid = &vault_uuid;
    tfw_gp_mock.single_instance = 1;
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, TEEC_InitializeContext(NULL, &ta_ctx));
}

static void ta_down(void)
{
    tfw_gp_instance_end();
    TEEC_FinalizeContext(&ta_ctx);
    TEST_ASSERT_EQUAL_INT(0, tfw_tee_mock_live);
}

/* A session opened with this login and client UUID. */
static TEEC_Result ta_open_as(TEEC_Session *s, uint32_t login, const uint8_t uuid[16],
                              TEEC_Operation *op)
{
    uint32_t origin = 0;
    memcpy(tfw_gp_mock.client, uuid, 16);
    return TEEC_OpenSession(&ta_ctx, s, &vault_uuid, login, NULL, op, &origin);
}

/* An application-login session of client `who`: its UUID is 16 bytes of `who`. */
static void ta_open(TEEC_Session *s, uint8_t who)
{
    uint8_t uuid[16];
    memset(uuid, who, sizeof(uuid));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS,
                            ta_open_as(s, TEEC_LOGIN_APPLICATION, uuid, NULL));
}

static TEEC_Result ta_invoke(TEEC_Session *s, uint32_t cmd, TEEC_Operation *op)
{
    uint32_t origin = 0;
    TEEC_Result rc = TEEC_InvokeCommand(s, cmd, op, &origin);
    TEST_ASSERT_EQUAL_HEX32(TEEC_ORIGIN_TRUSTED_APP, origin);
    return rc;
}

static void ta_mem(TEEC_Operation *op, unsigned i, const void *buf, size_t len)
{
    op->params[i].tmpref.buffer = (void *)(uintptr_t)buf;
    op->params[i].tmpref.size = len;
}

static TEEC_Result ta_store(TEEC_Session *s, const void *bytes, size_t len, uint8_t handle[HS])
{
    TEEC_Operation op;
    memset(&op, 0, sizeof(op));
    op.paramTypes = TFW_VAULT_TA_PT_STORE;
    ta_mem(&op, 0, bytes, len);
    ta_mem(&op, 1, handle, HS);
    return ta_invoke(s, TFW_VAULT_TA_CMD_STORE, &op);
}

static TEEC_Result ta_fetch(TEEC_Session *s, const uint8_t handle[HS], void *out, size_t *len)
{
    TEEC_Operation op;
    memset(&op, 0, sizeof(op));
    op.paramTypes = TFW_VAULT_TA_PT_FETCH;
    ta_mem(&op, 0, handle, HS);
    ta_mem(&op, 1, out, *len);
    TEEC_Result rc = ta_invoke(s, TFW_VAULT_TA_CMD_FETCH, &op);
    *len = op.params[1].tmpref.size;
    return rc;
}

static TEEC_Result ta_wipe(TEEC_Session *s, const uint8_t handle[HS])
{
    TEEC_Operation op;
    memset(&op, 0, sizeof(op));
    op.paramTypes = TFW_VAULT_TA_PT_WIPE;
    ta_mem(&op, 0, handle, HS);
    return ta_invoke(s, TFW_VAULT_TA_CMD_WIPE, &op);
}

static TEEC_Result ta_list(TEEC_Session *s, void *out, size_t *len)
{
    TEEC_Operation op;
    memset(&op, 0, sizeof(op));
    op.paramTypes = TFW_VAULT_TA_PT_LIST;
    ta_mem(&op, 0, out, *len);
    TEEC_Result rc = ta_invoke(s, TFW_VAULT_TA_CMD_LIST, &op);
    *len = op.params[0].tmpref.size;
    return rc;
}

/* GET_INFO and the maintenance commands: one VALUE_OUTPUT. */
static TEEC_Result ta_value(TEEC_Session *s, uint32_t cmd, uint32_t *a, uint32_t *b)
{
    TEEC_Operation op;
    memset(&op, 0, sizeof(op));
    op.paramTypes = TEEC_PARAM_TYPES(TEEC_VALUE_OUTPUT, TEEC_NONE, TEEC_NONE, TEEC_NONE);
    op.params[0].value.a = 0xA5A5A5A5u;
    op.params[0].value.b = 0xA5A5A5A5u;
    TEEC_Result rc = ta_invoke(s, cmd, &op);
    *a = op.params[0].value.a;
    *b = op.params[0].value.b;
    return rc;
}

static void test_a_public_login_is_refused_at_open(void)
{
    static const uint32_t refused[] = { TEEC_LOGIN_PUBLIC, TEEC_LOGIN_USER, 0x00000003u,
                                        TEE_LOGIN_TRUSTED_APP };
    static const uint32_t allowed[] = { TEEC_LOGIN_GROUP, TEEC_LOGIN_APPLICATION,
                                        TEEC_LOGIN_USER_APPLICATION,
                                        TEEC_LOGIN_GROUP_APPLICATION };
    uint8_t uuid[16];
    memset(uuid, 0x11, sizeof(uuid));
    ta_up();
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        TEEC_Session s;
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ACCESS_DENIED, ta_open_as(&s, refused[i], uuid, NULL));
    }
    TEST_ASSERT_EQUAL_INT(0, tfw_gp_mock.sessions);
    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); i++) {
        TEEC_Session s;
        TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_open_as(&s, allowed[i], uuid, NULL));
        TEEC_CloseSession(&s);
    }
    ta_down();
}

static void test_an_open_with_a_parameter_is_refused(void)
{
    TEEC_Operation op;
    TEEC_Session s;
    uint8_t uuid[16];
    memset(uuid, 0x11, sizeof(uuid));
    memset(&op, 0, sizeof(op));
    op.paramTypes = TEEC_PARAM_TYPES(TEEC_VALUE_INPUT, TEEC_NONE, TEEC_NONE, TEEC_NONE);
    ta_up();
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_BAD_PARAMETERS,
                            ta_open_as(&s, TEEC_LOGIN_APPLICATION, uuid, &op));
    ta_down();
}

static void test_an_open_whose_identity_read_fails_is_refused(void)
{
    TEEC_Session s;
    uint8_t uuid[16];
    memset(uuid, 0x11, sizeof(uuid));
    ta_up();
    tfw_tee_session_mock.client_result = TEE_ERROR_GENERIC;
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_GENERIC, ta_open_as(&s, TEEC_LOGIN_APPLICATION, uuid, NULL));
    ta_down();
}

static void test_get_info_answers_the_version(void)
{
    TEEC_Session s;
    uint32_t a = 0, b = 0;
    ta_up();
    ta_open(&s, 0x11);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_value(&s, TFW_VAULT_TA_CMD_GET_INFO, &a, &b));
    TEST_ASSERT_EQUAL_UINT32(TFW_VAULT_TA_INTERFACE_VERSION, a);
    TEST_ASSERT_EQUAL_UINT32(TFW_VAULT_TA_INFO_FLAGS, b);
    TEEC_CloseSession(&s);
    ta_down();
}

static void test_store_fetch_wipe_round_trip_through_the_entry_points(void)
{
    static const uint8_t secret[] = "the bytes the client keeps";
    TEEC_Session s;
    uint8_t h[HS];
    uint8_t out[64];
    size_t len = sizeof(out);
    ta_up();
    ta_open(&s, 0x11);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&s, secret, sizeof(secret), h));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_fetch(&s, h, out, &len));
    TEST_ASSERT_EQUAL_size_t(sizeof(secret), len);
    TEST_ASSERT_EQUAL_MEMORY(secret, out, sizeof(secret));
    len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_list(&s, out, &len));
    TEST_ASSERT_EQUAL_size_t(HS, len);
    TEST_ASSERT_EQUAL_MEMORY(h, out, HS);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_wipe(&s, h));
    len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND, ta_fetch(&s, h, out, &len));
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND, ta_wipe(&s, h));
    len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_list(&s, out, &len));
    TEST_ASSERT_EQUAL_size_t(0, len);
    TEST_ASSERT_EQUAL_UINT(1, tfw_tee_mock_frees);
    TEST_ASSERT_EQUAL_UINT(0, tfw_tee_mock_frees_dirty);
    TEEC_CloseSession(&s);
    ta_down();
}

static void test_a_fetch_or_list_into_a_short_buffer_answers_the_size_needed(void)
{
    TEEC_Session s;
    uint8_t h[HS];
    uint8_t out[8];
    size_t len = 3;
    ta_up();
    ta_open(&s, 0x11);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&s, "abcdef", 6, h));
    memset(out, 0xEE, sizeof(out));
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SHORT_BUFFER, ta_fetch(&s, h, out, &len));
    TEST_ASSERT_EQUAL_size_t(6, len);
    TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, out, sizeof(out));
    len = 4;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SHORT_BUFFER, ta_list(&s, out, &len));
    TEST_ASSERT_EQUAL_size_t(HS, len);
    TEEC_CloseSession(&s);
    ta_down();
}

static void test_a_store_copies_the_shared_input_once(void)
{
    TEEC_Session s;
    uint8_t in[5] = { 1, 2, 3, 4, 5 };
    uint8_t h[HS];
    uint8_t out[5];
    size_t len = sizeof(out);
    ta_up();
    ta_open(&s, 0x11);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&s, in, sizeof(in), h));
    memset(in, 0, sizeof(in));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_fetch(&s, h, out, &len));
    static const uint8_t want[5] = { 1, 2, 3, 4, 5 };
    TEST_ASSERT_EQUAL_MEMORY(want, out, sizeof(want));
    TEEC_CloseSession(&s);
    ta_down();
}

static void test_items_follow_the_published_lifecycle_across_sessions(void)
{
    TEEC_Session s1, s2;
    uint8_t h[HS];
    uint8_t out[8];
    size_t len = sizeof(out);
    ta_up();
    ta_open(&s1, 0x11);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&s1, "keep", 4, h));
    TEEC_CloseSession(&s1);
    TEST_ASSERT_EQUAL_INT(1, tfw_gp_mock.instances);
    ta_open(&s2, 0x11);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_fetch(&s2, h, out, &len));
    TEST_ASSERT_EQUAL_MEMORY("keep", out, 4);
    TEEC_CloseSession(&s2);
    ta_down();
}

static void test_another_client_cannot_fetch_wipe_or_list_the_item(void)
{
    TEEC_Session mine, other, group;
    uint8_t h[HS];
    uint8_t out[32];
    size_t len = sizeof(out);
    uint8_t uuid[16];
    ta_up();
    ta_open(&mine, 0x11);
    ta_open(&other, 0x22);
    memset(uuid, 0x11, sizeof(uuid));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_open_as(&group, TEEC_LOGIN_GROUP, uuid, NULL));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&mine, "mine", 4, h));
    TEEC_Session *strangers[] = { &other, &group };
    for (size_t i = 0; i < 2; i++) {
        len = sizeof(out);
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND, ta_fetch(strangers[i], h, out, &len));
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND, ta_wipe(strangers[i], h));
        len = sizeof(out);
        TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_list(strangers[i], out, &len));
        TEST_ASSERT_EQUAL_size_t(0, len);
    }
    len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_fetch(&mine, h, out, &len));
    TEST_ASSERT_EQUAL_MEMORY("mine", out, 4);
    TEEC_CloseSession(&group);
    TEEC_CloseSession(&other);
    TEEC_CloseSession(&mine);
    ta_down();
}

static void test_maintenance_commands_are_refused_to_a_client(void)
{
    TEEC_Session s, wrong_login;
    uint8_t h[HS];
    uint32_t a = 0, b = 0;
    ta_up();
    ta_open(&s, 0x11);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ACCESS_DENIED,
                            ta_value(&s, TFW_VAULT_TA_CMD_MAINT_STATS, &a, &b));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&s, "kept", 4, h));
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ACCESS_DENIED,
                            ta_value(&s, TFW_VAULT_TA_CMD_MAINT_WIPE_ALL, &a, &b));
    /* The maintenance UUID under another login is not the maintenance identity. */
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS,
                            ta_open_as(&wrong_login, TEEC_LOGIN_GROUP, maint_uuid, NULL));
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ACCESS_DENIED,
                            ta_value(&wrong_login, TFW_VAULT_TA_CMD_MAINT_WIPE_ALL, &a, &b));
    uint8_t out[4];
    size_t len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_fetch(&s, h, out, &len));
    TEEC_CloseSession(&wrong_login);
    TEEC_CloseSession(&s);
    ta_down();
}

static void test_the_maintenance_identity_counts_and_wipes_all(void)
{
    TEEC_Session a1, b1, m;
    uint8_t h[HS];
    uint32_t a = 0, b = 0;
    ta_up();
    ta_open(&a1, 0x11);
    ta_open(&b1, 0x22);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&a1, "aaa", 3, h));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&b1, "bbbbb", 5, h));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS,
                            ta_open_as(&m, TFW_VAULT_MAINT_LOGIN, maint_uuid, NULL));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_value(&m, TFW_VAULT_TA_CMD_MAINT_STATS, &a, &b));
    TEST_ASSERT_EQUAL_UINT32(2, a);
    TEST_ASSERT_EQUAL_UINT32(8, b);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_value(&m, TFW_VAULT_TA_CMD_MAINT_WIPE_ALL, &a, &b));
    TEST_ASSERT_EQUAL_UINT32(2, a);
    TEST_ASSERT_EQUAL_UINT32(0, b);
    TEST_ASSERT_EQUAL_UINT(2, tfw_tee_mock_frees);
    TEST_ASSERT_EQUAL_UINT(0, tfw_tee_mock_frees_dirty);
    uint8_t out[8];
    size_t len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_ITEM_NOT_FOUND, ta_fetch(&b1, h, out, &len));
    TEEC_CloseSession(&m);
    TEEC_CloseSession(&b1);
    TEEC_CloseSession(&a1);
    ta_down();
}

static void test_each_command_refuses_the_wrong_param_types(void)
{
    static const uint32_t cmds[] = { TFW_VAULT_TA_CMD_GET_INFO, TFW_VAULT_TA_CMD_STORE,
                                     TFW_VAULT_TA_CMD_FETCH, TFW_VAULT_TA_CMD_WIPE,
                                     TFW_VAULT_TA_CMD_LIST, TFW_VAULT_TA_CMD_MAINT_STATS,
                                     TFW_VAULT_TA_CMD_MAINT_WIPE_ALL };
    static const uint32_t wrong[] = {
        TEEC_PARAM_TYPES(TEEC_NONE, TEEC_NONE, TEEC_NONE, TEEC_NONE),
        TEEC_PARAM_TYPES(TEEC_MEMREF_TEMP_INOUT, TEEC_MEMREF_TEMP_OUTPUT, TEEC_VALUE_INPUT,
                         TEEC_NONE),
    };
    TEEC_Session s, m;
    uint8_t buf[HS];
    ta_up();
    ta_open(&s, 0x11);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS,
                            ta_open_as(&m, TFW_VAULT_MAINT_LOGIN, maint_uuid, NULL));
    for (size_t c = 0; c < sizeof(cmds) / sizeof(cmds[0]); c++) {
        for (size_t w = 0; w < sizeof(wrong) / sizeof(wrong[0]); w++) {
            TEEC_Operation op;
            memset(&op, 0, sizeof(op));
            op.paramTypes = wrong[w];
            ta_mem(&op, 0, buf, sizeof(buf));
            ta_mem(&op, 1, buf, sizeof(buf));
            TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_BAD_PARAMETERS,
                                    ta_invoke(cmds[c] >= 0x100u ? &m : &s, cmds[c], &op));
        }
    }
    /* A handle of another size, and a store outside the bounds. */
    uint8_t h[HS];
    uint8_t out[8];
    size_t len = sizeof(out);
    TEEC_Operation op;
    memset(&op, 0, sizeof(op));
    op.paramTypes = TFW_VAULT_TA_PT_WIPE;
    ta_mem(&op, 0, buf, HS - 1);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_BAD_PARAMETERS, ta_invoke(&s, TFW_VAULT_TA_CMD_WIPE, &op));
    ta_mem(&op, 0, NULL, HS);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_BAD_PARAMETERS, ta_invoke(&s, TFW_VAULT_TA_CMD_WIPE, &op));
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_BAD_PARAMETERS, ta_store(&s, "x", 0, h));
    memset(&op, 0, sizeof(op));
    op.paramTypes = TFW_VAULT_TA_PT_STORE;
    ta_mem(&op, 0, "x", 1);
    ta_mem(&op, 1, h, HS + 1);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_BAD_PARAMETERS, ta_invoke(&s, TFW_VAULT_TA_CMD_STORE, &op));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&s, "x", 1, h));
    memset(&op, 0, sizeof(op));
    op.paramTypes = TFW_VAULT_TA_PT_FETCH;
    ta_mem(&op, 0, h, HS);
    ta_mem(&op, 1, NULL, len);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_BAD_PARAMETERS, ta_invoke(&s, TFW_VAULT_TA_CMD_FETCH, &op));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_fetch(&s, h, out, &len));
    TEEC_CloseSession(&m);
    TEEC_CloseSession(&s);
    ta_down();
}

static void test_an_unknown_command_id_is_not_supported(void)
{
    static const uint32_t unknown[] = { 0x00000000u, 0x00000006u, 0x00000100u, 0x00000103u,
                                        0xFFFFFFFFu };
    TEEC_Session s;
    ta_up();
    ta_open(&s, 0x11);
    for (size_t i = 0; i < sizeof(unknown) / sizeof(unknown[0]); i++) {
        TEEC_Operation op;
        memset(&op, 0, sizeof(op));
        TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_NOT_SUPPORTED, ta_invoke(&s, unknown[i], &op));
    }
    TEEC_CloseSession(&s);
    ta_down();
}

static void test_a_failed_identity_read_refuses_every_command(void)
{
    static const uint32_t cmds[] = { TFW_VAULT_TA_CMD_STORE, TFW_VAULT_TA_CMD_FETCH,
                                     TFW_VAULT_TA_CMD_WIPE, TFW_VAULT_TA_CMD_LIST };
    static const uint32_t types[] = { TFW_VAULT_TA_PT_STORE, TFW_VAULT_TA_PT_FETCH,
                                      TFW_VAULT_TA_PT_WIPE, TFW_VAULT_TA_PT_LIST };
    TEEC_Session s;
    uint8_t h[HS];
    uint32_t a = 0, b = 0;
    ta_up();
    ta_open(&s, 0x11);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&s, "kept", 4, h));
    tfw_tee_session_mock.client_result = TEE_ERROR_GENERIC;
    for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) {
        uint8_t buf[HS];
        TEEC_Operation op;
        memcpy(buf, h, HS);
        memset(&op, 0, sizeof(op));
        op.paramTypes = types[i];
        ta_mem(&op, 0, buf, HS);
        ta_mem(&op, 1, buf, HS);
        TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_GENERIC, ta_invoke(&s, cmds[i], &op));
    }
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_GENERIC, ta_value(&s, TFW_VAULT_TA_CMD_MAINT_STATS, &a, &b));
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_GENERIC,
                            ta_value(&s, TFW_VAULT_TA_CMD_MAINT_WIPE_ALL, &a, &b));
    tfw_tee_session_mock.client_result = TEE_SUCCESS;
    uint8_t out[4];
    size_t len = sizeof(out);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_fetch(&s, h, out, &len));
    TEEC_CloseSession(&s);
    ta_down();
}

static void test_destroy_wipes_every_item(void)
{
    TEEC_Session s, t;
    uint8_t h[HS];
    ta_up();
    ta_open(&s, 0x11);
    ta_open(&t, 0x22);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&s, "one", 3, h));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&s, "two!", 4, h));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&t, "three", 5, h));
    TEEC_CloseSession(&t);
    TEEC_CloseSession(&s);
    TEST_ASSERT_EQUAL_INT(3, tfw_tee_mock_live);
    tfw_gp_instance_end();
    TEST_ASSERT_EQUAL_INT(0, tfw_tee_mock_live);
    TEST_ASSERT_EQUAL_UINT(3, tfw_tee_mock_frees);
    TEST_ASSERT_EQUAL_UINT(0, tfw_tee_mock_frees_dirty);
    /* A new instance starts empty. */
    uint8_t out[8];
    size_t len = sizeof(out);
    ta_open(&s, 0x11);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_list(&s, out, &len));
    TEST_ASSERT_EQUAL_size_t(0, len);
    TEEC_CloseSession(&s);
    ta_down();
}

static void test_a_store_whose_handle_draw_fails_keeps_nothing(void)
{
    TEEC_Session s;
    uint8_t h[HS];
    uint8_t out[HS];
    size_t len = sizeof(out);
    ta_up();
    ta_open(&s, 0x11);
    memset(h, 0x5A, sizeof(h));
    tfw_gp_mock.stuck_random = 1;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_GENERIC, ta_store(&s, "lost", 4, h));
    TEST_ASSERT_EACH_EQUAL_HEX8(0x5A, h, sizeof(h));
    tfw_gp_mock.stuck_random = 0;
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_list(&s, out, &len));
    TEST_ASSERT_EQUAL_size_t(0, len);
    TEST_ASSERT_EQUAL_INT(0, tfw_tee_mock_live);
    TEST_ASSERT_EQUAL_UINT(0, tfw_tee_mock_frees_dirty);
    TEEC_CloseSession(&s);
    ta_down();
}

static void test_no_key_operation_is_linked(void)
{
    /*
     * The crypto mock's handles stay at zero across a whole round trip: the
     * wipe frees the item, so no block is left live.
     */
    TEEC_Session s;
    uint8_t h[HS];
    ta_up();
    ta_open(&s, 0x11);
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&s, "abc", 3, h));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_wipe(&s, h));
    TEST_ASSERT_EQUAL_INT(0, tfw_tee_mock_live);
    TEST_ASSERT_EQUAL_UINT(0, tfw_tee_session_mock.opens);
    TEST_ASSERT_EQUAL_UINT(0, tfw_tee_session_mock.app_id_reads);
    TEEC_CloseSession(&s);
    ta_down();
}

/*
 * Slice 4: the guest check's vault cases, optee/check/vault.c, against the TA
 * through the bridge, with TEE_Malloc's budget standing for the build's heap
 * (TFW_VAULT_DATA_SIZE, as mk/host.mk passes it), and against broken answers.
 */
static char vault_text[8192];

static int vault_run(void)
{
    FILE *f = tmpfile();
    size_t n;
    int rc;
    TEST_ASSERT_NOT_NULL(f);
    rc = tfw_vault_check(f);
    rewind(f);
    n = fread(vault_text, 1, sizeof(vault_text) - 1u, f);
    vault_text[n] = '\0';
    fclose(f);
    return rc;
}

static int vault_says(const char *line)
{
    char want[128];
    snprintf(want, sizeof(want), "%s\n", line);
    return strstr(vault_text, want) != NULL;
}

/* The TA, a single instance, the next session's client, and the build's heap. */
static void vault_check_up(size_t heap)
{
    static const uint8_t client[16] = { 0xC4, 0x01 };
    ta_up();
    memcpy(tfw_gp_mock.client, client, sizeof(client));
    tfw_tee_mock_heap = heap;
}

static void vault_check_down(void)
{
    tfw_gp_instance_end();
    TEEC_FinalizeContext(&ta_ctx);
    TEST_ASSERT_EQUAL_INT(0, tfw_tee_mock_live);
    TEST_ASSERT_EQUAL_size_t(0, tfw_tee_mock_heap_used);
    TEST_ASSERT_EQUAL_INT(0, tfw_gp_mock.sessions);
}

static void test_the_vault_check_passes_every_case_against_the_ta(void)
{
    static const char *const lines[] = {
        "tfw-ta-check: ok vault-get-info",      "tfw-ta-check: ok vault-store-fetch",
        "tfw-ta-check: ok vault-wipe",          "tfw-ta-check: ok vault-fetch-wiped",
        "tfw-ta-check: ok vault-handle-fresh",  "tfw-ta-check: ok vault-store-over",
        "tfw-ta-check: ok vault-fetch-short",   "tfw-ta-check: ok vault-bad-types",
        "tfw-ta-check: ok vault-unknown-id",    "tfw-ta-check: ok vault-maint-refused",
        "tfw-ta-check: ok vault-public-refused",
        "tfw-ta-check: vault built with heap 16384 bytes, maintenance login 0x00000006",
        "tfw-ta-check: vault PASS, 11 of 11 passed",
    };
    size_t i;
    vault_check_up(TFW_VAULT_DATA_SIZE);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, vault_run(), vault_text);
    for (i = 0; i < sizeof(lines) / sizeof(lines[0]); i++)
        TEST_ASSERT_TRUE_MESSAGE(vault_says(lines[i]), lines[i]);
    TEST_ASSERT_NULL(strstr(vault_text, "FAIL"));
    vault_check_down();
}

static void test_a_fetch_that_returns_other_bytes_fails_vault_store_fetch(void)
{
    vault_check_up(TFW_VAULT_DATA_SIZE);
    tfw_gp_mock.force = 1;
    tfw_gp_mock.force_cmd = TFW_VAULT_TA_CMD_FETCH;
    tfw_gp_mock.force_rc = TEEC_SUCCESS;
    tfw_gp_mock.force_origin = TEEC_ORIGIN_TRUSTED_APP;
    TEST_ASSERT_NOT_EQUAL(0, vault_run());
    TEST_ASSERT_TRUE(vault_says("tfw-ta-check: FAIL vault-store-fetch"));
    TEST_ASSERT_TRUE(vault_says("tfw-ta-check: ok vault-get-info"));
    tfw_gp_mock.force = 0;
    vault_check_down();
}

static void test_a_wiped_handle_that_still_fetches_fails_vault_wipe(void)
{
    vault_check_up(TFW_VAULT_DATA_SIZE);
    tfw_gp_mock.force = 1;
    tfw_gp_mock.force_cmd = TFW_VAULT_TA_CMD_FETCH;
    tfw_gp_mock.force_rc = TEEC_SUCCESS;
    tfw_gp_mock.force_origin = TEEC_ORIGIN_TRUSTED_APP;
    TEST_ASSERT_NOT_EQUAL(0, vault_run());
    TEST_ASSERT_TRUE(vault_says("tfw-ta-check: FAIL vault-wipe"));
    TEST_ASSERT_TRUE(vault_says("tfw-ta-check: FAIL vault-fetch-wiped"));
    tfw_gp_mock.force = 0;
    vault_check_down();
}

static void test_a_reused_handle_fails_vault_handle_fresh(void)
{
    /*
     * The TA cannot reuse a handle, so a TA that does is faked: STORE and WIPE
     * answer success without it, and every STORE hands back the same bytes.
     */
    vault_check_up(TFW_VAULT_DATA_SIZE);
    tfw_gp_mock.skip_cmds = (1u << TFW_VAULT_TA_CMD_STORE) | (1u << TFW_VAULT_TA_CMD_WIPE);
    TEST_ASSERT_NOT_EQUAL(0, vault_run());
    TEST_ASSERT_TRUE(vault_says("tfw-ta-check: FAIL vault-handle-fresh"));
    tfw_gp_mock.skip_cmds = 0;
    vault_check_down();
}

/* A stuck random source still gives eight different handles: the serial differs. */
static void test_a_stuck_random_source_still_passes_vault_handle_fresh(void)
{
    vault_check_up(TFW_VAULT_DATA_SIZE);
    tfw_gp_mock.stuck_random = 1;
    vault_run();
    TEST_ASSERT_TRUE(vault_says("tfw-ta-check: ok vault-handle-fresh"));
    tfw_gp_mock.stuck_random = 0;
    vault_check_down();
}

/* A TA whose heap is not the build's: more items fit than the build's heap holds. */
static void test_a_heap_larger_than_the_build_fails_vault_store_over(void)
{
    vault_check_up(4u * TFW_VAULT_DATA_SIZE);
    TEST_ASSERT_NOT_EQUAL(0, vault_run());
    TEST_ASSERT_TRUE(vault_says("tfw-ta-check: FAIL vault-store-over"));
    TEST_ASSERT_TRUE(vault_says("tfw-ta-check: ok vault-fetch-short"));
    vault_check_down();
}

/* An error that is not the TA's own (origin TEE) fails the case that expects it. */
static void test_an_error_from_the_tee_not_the_ta_fails_vault_maint_refused(void)
{
    vault_check_up(TFW_VAULT_DATA_SIZE);
    tfw_gp_mock.force = 1;
    tfw_gp_mock.force_cmd = TFW_VAULT_TA_CMD_MAINT_STATS;
    tfw_gp_mock.force_rc = TFW_VAULT_TA_ACCESS_DENIED;
    tfw_gp_mock.force_origin = TEEC_ORIGIN_TEE;
    TEST_ASSERT_NOT_EQUAL(0, vault_run());
    TEST_ASSERT_TRUE(vault_says("tfw-ta-check: FAIL vault-maint-refused"));
    tfw_gp_mock.force = 0;
    vault_check_down();
}

static void test_no_session_answers_minus_one_and_says_why(void)
{
    vault_check_up(TFW_VAULT_DATA_SIZE);
    tfw_gp_mock.open_result = TEEC_ERROR_ITEM_NOT_FOUND;
    TEST_ASSERT_EQUAL_INT(-1, vault_run());
    TEST_ASSERT_NOT_NULL(strstr(vault_text, "tfw-ta-check: FAIL vault session 0xffff0008"));
    tfw_gp_mock.open_result = TEEC_SUCCESS;
    vault_check_down();
}

/* Out of memory at the TA's entry point: the store keeps nothing, and the next one fits. */
static void test_a_store_that_does_not_fit_the_heap_answers_out_of_memory(void)
{
    static uint8_t big[TFW_VAULT_TA_ITEM_MAX];
    TEEC_Session s;
    uint8_t h[HS];
    uint8_t out[8];
    size_t len = sizeof(out);
    int live;
    ta_up();
    ta_open(&s, 0x11);
    tfw_tee_mock_heap = tfw_tee_mock_heap_used + TFW_VAULT_TA_ITEM_MAX / 2u;
    live = tfw_tee_mock_live;
    memset(h, 0xA5, sizeof(h));
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_OUT_OF_MEMORY, ta_store(&s, big, sizeof(big), h));
    TEST_ASSERT_EQUAL_INT(live, tfw_tee_mock_live);
    TEST_ASSERT_EACH_EQUAL_HEX8(0xA5, h, sizeof(h));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_store(&s, "fits", 4, h));
    TEST_ASSERT_EQUAL_HEX32(TEEC_SUCCESS, ta_fetch(&s, h, out, &len));
    TEST_ASSERT_EQUAL_size_t(4, len);
    TEST_ASSERT_EQUAL_MEMORY("fits", out, 4);
    TEEC_CloseSession(&s);
    ta_down();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_uuid_is_the_vector_in_rfc9562_order);
    RUN_TEST(test_the_uuid_is_not_the_first_tas);
    RUN_TEST(test_the_logins_are_the_vectors_and_the_gp_values);
    RUN_TEST(test_the_command_ids_are_the_vectors);
    RUN_TEST(test_the_param_types_are_the_vectors_and_the_gp_layouts);
    RUN_TEST(test_the_version_bounds_and_handle_are_the_vectors);
    RUN_TEST(test_the_status_codes_are_the_vectors_and_the_gp_values);
    RUN_TEST(test_public_and_user_logins_are_refused);
    RUN_TEST(test_a_client_fetches_and_wipes_its_own_item);
    RUN_TEST(test_another_clients_handle_answers_not_found);
    RUN_TEST(test_list_answers_only_the_callers_handles);
    RUN_TEST(test_handles_are_random_not_sequential);
    RUN_TEST(test_a_stuck_random_source_still_draws_unique_handles);
    RUN_TEST(test_a_wiped_handle_is_drawn_again_not_reissued);
    RUN_TEST(test_a_handle_wiped_by_wipe_all_is_never_reissued);
    RUN_TEST(test_a_wiped_handle_stays_not_found_after_later_stores);
    RUN_TEST(test_a_thousand_store_wipe_pairs_never_repeat_a_handle);
    RUN_TEST(test_store_wipe_pairs_do_not_grow_memory);
    RUN_TEST(test_store_is_refused_when_the_serial_would_wrap);
    RUN_TEST(test_store_refuses_bad_parameters_and_keeps_nothing);
    RUN_TEST(test_maintenance_is_refused_to_ordinary_sessions);
    RUN_TEST(test_maintenance_identity_counts_and_wipes_all);
    RUN_TEST(test_a_public_login_is_refused_at_open);
    RUN_TEST(test_an_open_with_a_parameter_is_refused);
    RUN_TEST(test_an_open_whose_identity_read_fails_is_refused);
    RUN_TEST(test_get_info_answers_the_version);
    RUN_TEST(test_store_fetch_wipe_round_trip_through_the_entry_points);
    RUN_TEST(test_a_fetch_or_list_into_a_short_buffer_answers_the_size_needed);
    RUN_TEST(test_a_store_copies_the_shared_input_once);
    RUN_TEST(test_items_follow_the_published_lifecycle_across_sessions);
    RUN_TEST(test_another_client_cannot_fetch_wipe_or_list_the_item);
    RUN_TEST(test_maintenance_commands_are_refused_to_a_client);
    RUN_TEST(test_the_maintenance_identity_counts_and_wipes_all);
    RUN_TEST(test_each_command_refuses_the_wrong_param_types);
    RUN_TEST(test_an_unknown_command_id_is_not_supported);
    RUN_TEST(test_a_failed_identity_read_refuses_every_command);
    RUN_TEST(test_destroy_wipes_every_item);
    RUN_TEST(test_a_store_whose_handle_draw_fails_keeps_nothing);
    RUN_TEST(test_no_key_operation_is_linked);
    RUN_TEST(test_the_vault_check_passes_every_case_against_the_ta);
    RUN_TEST(test_a_fetch_that_returns_other_bytes_fails_vault_store_fetch);
    RUN_TEST(test_a_wiped_handle_that_still_fetches_fails_vault_wipe);
    RUN_TEST(test_a_reused_handle_fails_vault_handle_fresh);
    RUN_TEST(test_a_stuck_random_source_still_passes_vault_handle_fresh);
    RUN_TEST(test_a_heap_larger_than_the_build_fails_vault_store_over);
    RUN_TEST(test_an_error_from_the_tee_not_the_ta_fails_vault_maint_refused);
    RUN_TEST(test_no_session_answers_minus_one_and_says_why);
    RUN_TEST(test_a_store_that_does_not_fit_the_heap_answers_out_of_memory);
    return UNITY_END();
}