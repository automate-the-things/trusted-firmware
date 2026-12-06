/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The vault trusted application's interface (#1389) on the host: every
 * literal of optee/ta/include/tfw_vault_ta.h against the hand-written vectors
 * of optee/testdata/vault_vectors.h and the GP headers' own names, so a
 * renumbered id, a changed layout or a moved status fails here before a client
 * (go-enclave #549) sees it. The TA body is a later slice.
 */

#include <stdint.h>
#include <string.h>
#include <tee_internal_api.h>
#include <tee_client_api.h>

#include "unity.h"
#include "tfw_ta.h"
#include "tfw_vault_ta.h"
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

static void test_the_command_ids_are_the_vectors(void)
{
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_CMD_GET_INFO, TFW_VAULT_TA_CMD_GET_INFO);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_CMD_STORE, TFW_VAULT_TA_CMD_STORE);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_CMD_FETCH, TFW_VAULT_TA_CMD_FETCH);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_CMD_WIPE, TFW_VAULT_TA_CMD_WIPE);
}

static void test_the_param_types_are_the_vectors_and_the_gp_layouts(void)
{
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_PT_GET_INFO, TFW_VAULT_TA_PT_GET_INFO);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_PT_STORE, TFW_VAULT_TA_PT_STORE);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_PT_FETCH, TFW_VAULT_TA_PT_FETCH);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_PT_WIPE, TFW_VAULT_TA_PT_WIPE);
    TEST_ASSERT_EQUAL_HEX32(TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_OUTPUT, TEE_PARAM_TYPE_NONE,
                                            TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE),
                            TFW_VAULT_TA_PT_GET_INFO);
    TEST_ASSERT_EQUAL_HEX32(TEE_PARAM_TYPES(TEE_PARAM_TYPE_MEMREF_INPUT, TEE_PARAM_TYPE_VALUE_OUTPUT,
                                            TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE),
                            TFW_VAULT_TA_PT_STORE);
    TEST_ASSERT_EQUAL_HEX32(TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_INPUT, TEE_PARAM_TYPE_MEMREF_OUTPUT,
                                            TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE),
                            TFW_VAULT_TA_PT_FETCH);
    TEST_ASSERT_EQUAL_HEX32(TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_INPUT, TEE_PARAM_TYPE_NONE,
                                            TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE),
                            TFW_VAULT_TA_PT_WIPE);
}

static void test_the_version_bounds_and_handle_are_the_vectors(void)
{
    TEST_ASSERT_EQUAL_UINT32(TFW_VAULT_TA_VEC_INFO_VERSION, TFW_VAULT_TA_INTERFACE_VERSION);
    TEST_ASSERT_EQUAL_UINT32(TFW_VAULT_TA_VEC_INFO_FLAGS, TFW_VAULT_TA_INFO_FLAGS);
    TEST_ASSERT_EQUAL_UINT32(TFW_VAULT_TA_VEC_ITEM_MIN, TFW_VAULT_TA_ITEM_MIN);
    TEST_ASSERT_EQUAL_UINT32(TFW_VAULT_TA_VEC_ITEM_MAX, TFW_VAULT_TA_ITEM_MAX);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_HANDLE_NONE, TFW_VAULT_TA_HANDLE_NONE);
}

static void test_the_status_codes_are_the_vectors_and_the_gp_values(void)
{
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_SUCCESS, TFW_VAULT_TA_SUCCESS);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_BAD_PARAMETERS, TFW_VAULT_TA_BAD_PARAMETERS);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_ITEM_NOT_FOUND, TFW_VAULT_TA_ITEM_NOT_FOUND);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_NOT_SUPPORTED, TFW_VAULT_TA_NOT_SUPPORTED);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_OUT_OF_MEMORY, TFW_VAULT_TA_OUT_OF_MEMORY);
    TEST_ASSERT_EQUAL_HEX32(TFW_VAULT_TA_VEC_SHORT_BUFFER, TFW_VAULT_TA_SHORT_BUFFER);
    TEST_ASSERT_EQUAL_HEX32(TEE_SUCCESS, TFW_VAULT_TA_SUCCESS);
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_BAD_PARAMETERS, TFW_VAULT_TA_BAD_PARAMETERS);
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_ITEM_NOT_FOUND, TFW_VAULT_TA_ITEM_NOT_FOUND);
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_NOT_SUPPORTED, TFW_VAULT_TA_NOT_SUPPORTED);
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_OUT_OF_MEMORY, TFW_VAULT_TA_OUT_OF_MEMORY);
    TEST_ASSERT_EQUAL_HEX32(TEE_ERROR_SHORT_BUFFER, TFW_VAULT_TA_SHORT_BUFFER);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_uuid_is_the_vector_in_rfc9562_order);
    RUN_TEST(test_the_uuid_is_not_the_first_tas);
    RUN_TEST(test_the_command_ids_are_the_vectors);
    RUN_TEST(test_the_param_types_are_the_vectors_and_the_gp_layouts);
    RUN_TEST(test_the_version_bounds_and_handle_are_the_vectors);
    RUN_TEST(test_the_status_codes_are_the_vectors_and_the_gp_values);
    return UNITY_END();
}
