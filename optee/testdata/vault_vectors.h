/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The vault trusted application's literal vectors (#1389;
 * docs/optee-trustzone/README.md, "The vault trusted application"). Every
 * value is written out by hand from the design and the GlobalPlatform
 * specifications, never computed from optee/ta/include/tfw_vault_ta.h: a
 * vector computed from the code it pins moves whenever the code moves. A
 * failure against this file is an interface break, not a test to update.
 */
#ifndef TFW_VAULT_TA_VECTORS_H
#define TFW_VAULT_TA_VECTORS_H

#include <stdint.h>

/* The UUID 5d6a0cd6-896f-4bf2-853c-320dfd1fd741, in RFC 9562's byte order. */
static const uint8_t TFW_VAULT_TA_VEC_UUID[16] = {
    0x5d, 0x6a, 0x0c, 0xd6, 0x89, 0x6f, 0x4b, 0xf2,
    0x85, 0x3c, 0x32, 0x0d, 0xfd, 0x1f, 0xd7, 0x41,
};

/* The GP login methods accepted (TEE Client API, table 4-9). */
#define TFW_VAULT_TA_VEC_LOGIN_GROUP             0x00000002u
#define TFW_VAULT_TA_VEC_LOGIN_APPLICATION       0x00000004u
#define TFW_VAULT_TA_VEC_LOGIN_USER_APPLICATION  0x00000005u
#define TFW_VAULT_TA_VEC_LOGIN_GROUP_APPLICATION 0x00000006u

/* Command ids. 0x0 is reserved; the maintenance set starts at 0x100. */
#define TFW_VAULT_TA_VEC_CMD_GET_INFO       0x00000001u
#define TFW_VAULT_TA_VEC_CMD_STORE          0x00000002u
#define TFW_VAULT_TA_VEC_CMD_FETCH          0x00000003u
#define TFW_VAULT_TA_VEC_CMD_WIPE           0x00000004u
#define TFW_VAULT_TA_VEC_CMD_LIST           0x00000005u
#define TFW_VAULT_TA_VEC_CMD_MAINT_STATS    0x00000101u
#define TFW_VAULT_TA_VEC_CMD_MAINT_WIPE_ALL 0x00000102u

/* Parameter types, GP TEE_PARAM_TYPES nibbles, parameter 0 lowest. */
#define TFW_VAULT_TA_VEC_PT_GET_INFO       0x00000002u /* VALUE_OUTPUT, NONE, NONE, NONE */
#define TFW_VAULT_TA_VEC_PT_STORE          0x00000065u /* MEMREF_INPUT, MEMREF_OUTPUT, NONE, NONE */
#define TFW_VAULT_TA_VEC_PT_FETCH          0x00000065u /* MEMREF_INPUT, MEMREF_OUTPUT, NONE, NONE */
#define TFW_VAULT_TA_VEC_PT_WIPE           0x00000005u /* MEMREF_INPUT, NONE, NONE, NONE */
#define TFW_VAULT_TA_VEC_PT_LIST           0x00000006u /* MEMREF_OUTPUT, NONE, NONE, NONE */
#define TFW_VAULT_TA_VEC_PT_MAINT_STATS    0x00000002u /* VALUE_OUTPUT, NONE, NONE, NONE */
#define TFW_VAULT_TA_VEC_PT_MAINT_WIPE_ALL 0x00000002u /* VALUE_OUTPUT, NONE, NONE, NONE */

/* GET_INFO's answer. */
#define TFW_VAULT_TA_VEC_INFO_VERSION 1u
#define TFW_VAULT_TA_VEC_INFO_FLAGS   0u

/* STORE's item bounds, in bytes, and a handle's size (128 bits). */
#define TFW_VAULT_TA_VEC_ITEM_MIN    1u
#define TFW_VAULT_TA_VEC_ITEM_MAX    4096u
#define TFW_VAULT_TA_VEC_HANDLE_SIZE 16u

/* GP TEE_Result values (TEE Internal Core API, table 3-7). */
#define TFW_VAULT_TA_VEC_SUCCESS        0x00000000u
#define TFW_VAULT_TA_VEC_GENERIC        0xFFFF0000u
#define TFW_VAULT_TA_VEC_ACCESS_DENIED  0xFFFF0001u
#define TFW_VAULT_TA_VEC_BAD_PARAMETERS 0xFFFF0006u
#define TFW_VAULT_TA_VEC_ITEM_NOT_FOUND 0xFFFF0008u
#define TFW_VAULT_TA_VEC_NOT_SUPPORTED  0xFFFF000Au
#define TFW_VAULT_TA_VEC_OUT_OF_MEMORY  0xFFFF000Cu
#define TFW_VAULT_TA_VEC_SHORT_BUFFER   0xFFFF0010u

#endif /* TFW_VAULT_TA_VECTORS_H */
