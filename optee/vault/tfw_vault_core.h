/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The vault's access rules, free of the GP API (#1389; owner decision, ruling
 * 1876, item 491): who may open a session, which items a client sees, how a
 * handle is drawn, and what the maintenance identity may do. The vault TA
 * wraps these calls (TEE_Malloc, TEE_GenerateRandom, the session's
 * gpd.client.identity); the host tests drive them directly. Every answer is a
 * TFW_VAULT_TA_* status from tfw_vault_ta.h.
 */
#ifndef TFW_VAULT_CORE_H
#define TFW_VAULT_CORE_H

#include <stddef.h>
#include <stdint.h>

#include "tfw_vault_ta.h"

/* A client identity as OP-TEE reports it: the login method and its UUID. */
typedef struct {
    uint32_t login;
    uint8_t uuid[16];
} tfw_vault_id_t;

/* Fills out with len random bytes; answers 0 on success. */
typedef int (*tfw_vault_rng_fn)(void *ctx, uint8_t *out, size_t len);

/*
 * The most handles one TA instance draws, live and retired together. A wiped
 * item's handle stays on the retired list until fini, so it is never drawn
 * again; STORE answers OUT_OF_MEMORY once this many handles are drawn, which
 * keeps the retired records at or under the cap whatever is wiped later. A
 * record costs one handle-only item, 56 bytes on a 64-bit build plus the
 * allocator's header: 256 records take about 14 KiB of the 64 KiB default
 * TFW_VAULT_DATA_SIZE heap.
 */
#ifndef TFW_VAULT_RETIRED_MAX
#define TFW_VAULT_RETIRED_MAX 256u
#endif

typedef struct tfw_vault_item tfw_vault_item_t;

typedef struct {
    tfw_vault_item_t *items;
    /* Handles of wiped items: no bytes, refused by every draw until fini. */
    tfw_vault_item_t *retired;
    /* Handles drawn since init, live and retired: never above TFW_VAULT_RETIRED_MAX. */
    uint32_t drawn;
    tfw_vault_id_t maint;
    tfw_vault_rng_fn rng;
    void *rng_ctx;
    void *(*alloc)(size_t n);
    void (*release)(void *p);
} tfw_vault_t;

/* maint is the one maintenance identity, fixed at the TA's build. */
void tfw_vault_init(tfw_vault_t *v, const tfw_vault_id_t *maint, tfw_vault_rng_fn rng,
                    void *rng_ctx, void *(*alloc)(size_t n), void (*release)(void *p));
/* Wipes and frees every item. */
void tfw_vault_fini(tfw_vault_t *v);

/* 1 when login is one a session may open with. */
int tfw_vault_login_ok(uint32_t login);
/* SUCCESS, or ACCESS_DENIED for a login not accepted. */
uint32_t tfw_vault_open(const tfw_vault_t *v, const tfw_vault_id_t *client);

/* handle receives TFW_VAULT_TA_HANDLE_SIZE bytes. */
uint32_t tfw_vault_store(tfw_vault_t *v, const tfw_vault_id_t *client, const uint8_t *bytes,
                         size_t len, uint8_t *handle, size_t handle_len);
/* *out_len: the buffer's size in, the item's length out. */
uint32_t tfw_vault_fetch(const tfw_vault_t *v, const tfw_vault_id_t *client, const uint8_t *handle,
                         size_t handle_len, uint8_t *out, size_t *out_len);
uint32_t tfw_vault_wipe(tfw_vault_t *v, const tfw_vault_id_t *client, const uint8_t *handle,
                        size_t handle_len);
/* *out_len: the buffer's size in, HANDLE_SIZE times the caller's item count out. */
uint32_t tfw_vault_list(const tfw_vault_t *v, const tfw_vault_id_t *client, uint8_t *out,
                        size_t *out_len);

/* The maintenance set: ACCESS_DENIED to any identity but the maintenance one. */
uint32_t tfw_vault_maint_stats(const tfw_vault_t *v, const tfw_vault_id_t *client,
                               uint32_t *items, uint32_t *bytes);
uint32_t tfw_vault_maint_wipe_all(tfw_vault_t *v, const tfw_vault_id_t *client, uint32_t *wiped);

#endif /* TFW_VAULT_CORE_H */
