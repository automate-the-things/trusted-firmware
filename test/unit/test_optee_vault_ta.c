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
 * maintenance set only for the maintenance identity. The TA body is a later
 * slice.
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
static void *alloc_t(size_t n)
{
    return alloc_fail ? NULL : malloc(n);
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
    tfw_vault_init(&vault, &maint, rng, NULL, alloc_t, free);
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

static void test_a_handle_that_collides_is_drawn_again_then_refused(void)
{
    vault_up(rng_stuck);
    uint8_t h1[HS], h2[HS];
    store_ok(&client_a, "one", h1);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_GENERIC,
                            tfw_vault_store(&vault, &client_b, (const uint8_t *)"two", 3, h2, HS));
    uint32_t n = 0;
    uint32_t b = 0;
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_SUCCESS, tfw_vault_maint_stats(&vault, &maint, &n, &b));
    TEST_ASSERT_EQUAL_UINT32(1, n);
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
    RUN_TEST(test_a_handle_that_collides_is_drawn_again_then_refused);
    RUN_TEST(test_store_refuses_bad_parameters_and_keeps_nothing);
    RUN_TEST(test_maintenance_is_refused_to_ordinary_sessions);
    RUN_TEST(test_maintenance_identity_counts_and_wipes_all);
    return UNITY_END();
}