/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The vault trusted application (#1389; optee/ta/include/tfw_vault_ta.h): the
 * GP entry points over the access rules of optee/vault/tfw_vault_core.c
 * (owner decision, ruling 1876, item 491). One instance for every session
 * (user_ta_header_defines.h), so its item list outlives a session and ends
 * with the instance, wiped.
 *
 * Each command checks paramTypes before it touches a parameter, reads the
 * caller's identity (gpd.client.identity) on every call, never once per
 * session, and reads a shared input once: a handle is copied into the TA
 * before any lookup, the bytes of a store once into the item. Items live in
 * TEE_Malloc'd heap only; the TA makes no storage, key, crypto or attestation
 * call.
 *
 * The maintenance identity is fixed at the build: TFW_VAULT_MAINT_LOGIN (a
 * login value) and TFW_VAULT_MAINT_UUID (16 bytes, an initialiser list) come
 * from the command line (optee/vault/Makefile). The Makefile's default login 0
 * is TEEC_LOGIN_PUBLIC, which no session can hold, so a build that names no
 * maintenance identity has none.
 */
#include <string.h>
#include <tee_internal_api.h>

#include "tfw_vault_core.h"
#include "tfw_vault_ta.h"

static tfw_vault_t tfw_vault;

static int tfw_vault_rng(void *ctx, uint8_t *out, size_t len)
{
    (void)ctx;
    TEE_GenerateRandom(out, len);
    return 0;
}

static void *tfw_vault_alloc(size_t n)
{
    return TEE_Malloc(n, TEE_MALLOC_FILL_ZERO);
}

/* The UUID's 16 bytes in RFC 9562 order: timeLow first, big-endian. */
static void tfw_vault_uuid_bytes(const TEE_UUID *u, uint8_t out[16])
{
    out[0] = (uint8_t)(u->timeLow >> 24);
    out[1] = (uint8_t)(u->timeLow >> 16);
    out[2] = (uint8_t)(u->timeLow >> 8);
    out[3] = (uint8_t)u->timeLow;
    out[4] = (uint8_t)(u->timeMid >> 8);
    out[5] = (uint8_t)u->timeMid;
    out[6] = (uint8_t)(u->timeHiAndVersion >> 8);
    out[7] = (uint8_t)u->timeHiAndVersion;
    memcpy(out + 8, u->clockSeqAndNode, 8);
}

/* The client of the session making this call, as OP-TEE reports it. */
static TEE_Result tfw_vault_caller(tfw_vault_id_t *id)
{
    TEE_Identity ident;
    TEE_Result rc = TEE_GetPropertyAsIdentity(TEE_PROPSET_CURRENT_CLIENT, "gpd.client.identity",
                                              &ident);
    if (rc != TEE_SUCCESS) {
        return rc;
    }
    id->login = ident.login;
    tfw_vault_uuid_bytes(&ident.uuid, id->uuid);
    return TEE_SUCCESS;
}

/* A handle parameter, copied into the TA once; any other size is refused. */
static TEE_Result tfw_vault_handle_in(const TEE_Param *p, uint8_t handle[TFW_VAULT_TA_HANDLE_SIZE])
{
    if (p->memref.buffer == NULL || p->memref.size != TFW_VAULT_TA_HANDLE_SIZE) {
        return TEE_ERROR_BAD_PARAMETERS;
    }
    memcpy(handle, p->memref.buffer, TFW_VAULT_TA_HANDLE_SIZE);
    return TEE_SUCCESS;
}

static TEE_Result tfw_vault_cmd_get_info(uint32_t paramTypes, TEE_Param params[4])
{
    if (paramTypes != TFW_VAULT_TA_PT_GET_INFO) {
        return TEE_ERROR_BAD_PARAMETERS;
    }
    params[0].value.a = TFW_VAULT_TA_INTERFACE_VERSION;
    params[0].value.b = TFW_VAULT_TA_INFO_FLAGS;
    return TEE_SUCCESS;
}

static TEE_Result tfw_vault_cmd_store(uint32_t paramTypes, TEE_Param params[4])
{
    tfw_vault_id_t caller;
    if (paramTypes != TFW_VAULT_TA_PT_STORE) {
        return TEE_ERROR_BAD_PARAMETERS;
    }
    TEE_Result rc = tfw_vault_caller(&caller);
    if (rc != TEE_SUCCESS) {
        return rc;
    }
    if (params[1].memref.buffer == NULL || params[1].memref.size != TFW_VAULT_TA_HANDLE_SIZE) {
        return TEE_ERROR_BAD_PARAMETERS;
    }
    /* The size is read once; the core copies the bytes once, after its checks. */
    size_t len = params[0].memref.size;
    return tfw_vault_store(&tfw_vault, &caller, params[0].memref.buffer, len,
                           params[1].memref.buffer, TFW_VAULT_TA_HANDLE_SIZE);
}

static TEE_Result tfw_vault_cmd_fetch(uint32_t paramTypes, TEE_Param params[4])
{
    tfw_vault_id_t caller;
    uint8_t handle[TFW_VAULT_TA_HANDLE_SIZE];
    if (paramTypes != TFW_VAULT_TA_PT_FETCH) {
        return TEE_ERROR_BAD_PARAMETERS;
    }
    TEE_Result rc = tfw_vault_caller(&caller);
    if (rc == TEE_SUCCESS) {
        rc = tfw_vault_handle_in(&params[0], handle);
    }
    if (rc != TEE_SUCCESS) {
        return rc;
    }
    size_t len = params[1].memref.size;
    rc = tfw_vault_fetch(&tfw_vault, &caller, handle, sizeof(handle), params[1].memref.buffer,
                         &len);
    if (rc == TEE_SUCCESS || rc == TEE_ERROR_SHORT_BUFFER) {
        params[1].memref.size = len;
    }
    return rc;
}

static TEE_Result tfw_vault_cmd_wipe(uint32_t paramTypes, TEE_Param params[4])
{
    tfw_vault_id_t caller;
    uint8_t handle[TFW_VAULT_TA_HANDLE_SIZE];
    if (paramTypes != TFW_VAULT_TA_PT_WIPE) {
        return TEE_ERROR_BAD_PARAMETERS;
    }
    TEE_Result rc = tfw_vault_caller(&caller);
    if (rc == TEE_SUCCESS) {
        rc = tfw_vault_handle_in(&params[0], handle);
    }
    if (rc != TEE_SUCCESS) {
        return rc;
    }
    return tfw_vault_wipe(&tfw_vault, &caller, handle, sizeof(handle));
}

static TEE_Result tfw_vault_cmd_list(uint32_t paramTypes, TEE_Param params[4])
{
    tfw_vault_id_t caller;
    if (paramTypes != TFW_VAULT_TA_PT_LIST) {
        return TEE_ERROR_BAD_PARAMETERS;
    }
    TEE_Result rc = tfw_vault_caller(&caller);
    if (rc != TEE_SUCCESS) {
        return rc;
    }
    size_t len = params[0].memref.size;
    rc = tfw_vault_list(&tfw_vault, &caller, params[0].memref.buffer, &len);
    if (rc == TEE_SUCCESS || rc == TEE_ERROR_SHORT_BUFFER) {
        params[0].memref.size = len;
    }
    return rc;
}

static TEE_Result tfw_vault_cmd_maint_stats(uint32_t paramTypes, TEE_Param params[4])
{
    tfw_vault_id_t caller;
    uint32_t items = 0;
    uint32_t bytes = 0;
    if (paramTypes != TFW_VAULT_TA_PT_MAINT_STATS) {
        return TEE_ERROR_BAD_PARAMETERS;
    }
    TEE_Result rc = tfw_vault_caller(&caller);
    if (rc == TEE_SUCCESS) {
        rc = tfw_vault_maint_stats(&tfw_vault, &caller, &items, &bytes);
    }
    if (rc == TEE_SUCCESS) {
        params[0].value.a = items;
        params[0].value.b = bytes;
    }
    return rc;
}

static TEE_Result tfw_vault_cmd_maint_wipe_all(uint32_t paramTypes, TEE_Param params[4])
{
    tfw_vault_id_t caller;
    uint32_t wiped = 0;
    if (paramTypes != TFW_VAULT_TA_PT_MAINT_WIPE_ALL) {
        return TEE_ERROR_BAD_PARAMETERS;
    }
    TEE_Result rc = tfw_vault_caller(&caller);
    if (rc == TEE_SUCCESS) {
        rc = tfw_vault_maint_wipe_all(&tfw_vault, &caller, &wiped);
    }
    if (rc == TEE_SUCCESS) {
        params[0].value.a = wiped;
        params[0].value.b = 0;
    }
    return rc;
}

TEE_Result TA_CreateEntryPoint(void)
{
    static const tfw_vault_id_t maint = {
        TFW_VAULT_MAINT_LOGIN,
        { TFW_VAULT_MAINT_UUID },
    };
    tfw_vault_init(&tfw_vault, &maint, tfw_vault_rng, NULL, tfw_vault_alloc, TEE_Free);
    return TEE_SUCCESS;
}

/* The end of the instance: every item is zeroed and freed. */
void TA_DestroyEntryPoint(void)
{
    tfw_vault_fini(&tfw_vault);
}

TEE_Result TA_OpenSessionEntryPoint(uint32_t paramTypes, TEE_Param params[4],
                                    void **sessionContext)
{
    tfw_vault_id_t caller;
    (void)params;
    *sessionContext = NULL;
    if (paramTypes != TEE_PARAM_TYPES(TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE,
                                      TEE_PARAM_TYPE_NONE, TEE_PARAM_TYPE_NONE)) {
        return TEE_ERROR_BAD_PARAMETERS;
    }
    TEE_Result rc = tfw_vault_caller(&caller);
    if (rc != TEE_SUCCESS) {
        return rc;
    }
    return tfw_vault_open(&tfw_vault, &caller);
}

void TA_CloseSessionEntryPoint(void *sessionContext)
{
    (void)sessionContext;
}

TEE_Result TA_InvokeCommandEntryPoint(void *sessionContext, uint32_t commandID,
                                      uint32_t paramTypes, TEE_Param params[4])
{
    (void)sessionContext;
    switch (commandID) {
    case TFW_VAULT_TA_CMD_GET_INFO:
        return tfw_vault_cmd_get_info(paramTypes, params);
    case TFW_VAULT_TA_CMD_STORE:
        return tfw_vault_cmd_store(paramTypes, params);
    case TFW_VAULT_TA_CMD_FETCH:
        return tfw_vault_cmd_fetch(paramTypes, params);
    case TFW_VAULT_TA_CMD_WIPE:
        return tfw_vault_cmd_wipe(paramTypes, params);
    case TFW_VAULT_TA_CMD_LIST:
        return tfw_vault_cmd_list(paramTypes, params);
    case TFW_VAULT_TA_CMD_MAINT_STATS:
        return tfw_vault_cmd_maint_stats(paramTypes, params);
    case TFW_VAULT_TA_CMD_MAINT_WIPE_ALL:
        return tfw_vault_cmd_maint_wipe_all(paramTypes, params);
    default:
        return TEE_ERROR_NOT_SUPPORTED;
    }
}
