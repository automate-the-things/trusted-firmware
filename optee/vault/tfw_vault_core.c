/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The vault's access rules (tfw_vault_core.h). Items sit in one list; each
 * carries its owner's identity and a random handle, and every lookup matches
 * both, so another client's handle is indistinguishable from one never drawn.
 */
#include "tfw_vault_core.h"

#include <string.h>

/* A drawn handle that is all zero or already live is drawn again, this often. */
#define TFW_VAULT_DRAWS 4

struct tfw_vault_item {
    tfw_vault_item_t *next;
    tfw_vault_id_t owner;
    uint8_t handle[TFW_VAULT_TA_HANDLE_SIZE];
    size_t len;
    uint8_t bytes[];
};

static void wipe_bytes(void *p, size_t n)
{
    volatile uint8_t *b = (volatile uint8_t *)p;
    while (n-- > 0) {
        *b++ = 0;
    }
}

/* Compares every byte whatever the first difference, so timing says nothing. */
static int same_bytes(const uint8_t *a, const uint8_t *b, size_t n)
{
    uint8_t d = 0;
    for (size_t i = 0; i < n; i++) {
        d |= (uint8_t)(a[i] ^ b[i]);
    }
    return d == 0;
}

static int same_id(const tfw_vault_id_t *a, const tfw_vault_id_t *b)
{
    return a->login == b->login && same_bytes(a->uuid, b->uuid, sizeof(a->uuid));
}

/* The whole record, owner, handle, length and bytes, is zero when freed. */
static void drop(const tfw_vault_t *v, tfw_vault_item_t *it)
{
    wipe_bytes(it, sizeof(*it) + it->len);
    v->release(it);
}

static int is_own(const tfw_vault_item_t *it, const tfw_vault_id_t *client, const uint8_t *handle)
{
    return same_id(&it->owner, client) &&
           same_bytes(it->handle, handle, TFW_VAULT_TA_HANDLE_SIZE);
}

/* The caller's item with this handle, or NULL. */
static const tfw_vault_item_t *find_own(const tfw_vault_t *v, const tfw_vault_id_t *client,
                                        const uint8_t *handle)
{
    for (const tfw_vault_item_t *it = v->items; it != NULL; it = it->next) {
        if (is_own(it, client, handle)) {
            return it;
        }
    }
    return NULL;
}

static int handle_in(const tfw_vault_item_t *list, const uint8_t *handle)
{
    for (const tfw_vault_item_t *it = list; it != NULL; it = it->next) {
        if (same_bytes(it->handle, handle, TFW_VAULT_TA_HANDLE_SIZE)) {
            return 1;
        }
    }
    return 0;
}

/* A handle is taken while its item lives and, once wiped, for the instance's life. */
static int handle_taken(const tfw_vault_t *v, const uint8_t *handle)
{
    return handle_in(v->items, handle) || handle_in(v->retired, handle);
}

/*
 * Wipe a live item (already unlinked) and keep its handle on the retired list.
 * Never fails: when no small record can be had, the zeroed item itself is kept.
 */
static void retire(tfw_vault_t *v, tfw_vault_item_t *it)
{
    tfw_vault_item_t *r = v->alloc(sizeof(*r));
    if (r == NULL) {
        wipe_bytes(it->bytes, it->len);
        wipe_bytes(&it->owner, sizeof(it->owner));
        it->len = 0;
        r = it;
    } else {
        memset(r, 0, sizeof(*r));
        memcpy(r->handle, it->handle, TFW_VAULT_TA_HANDLE_SIZE);
        drop(v, it);
    }
    r->next = v->retired;
    v->retired = r;
}

static void drop_all(const tfw_vault_t *v, tfw_vault_item_t **list)
{
    while (*list != NULL) {
        tfw_vault_item_t *it = *list;
        *list = it->next;
        drop(v, it);
    }
}

static int handle_zero(const uint8_t *handle)
{
    static const uint8_t zero[TFW_VAULT_TA_HANDLE_SIZE];
    return same_bytes(handle, zero, sizeof(zero));
}

static uint32_t draw_handle(const tfw_vault_t *v, uint8_t *handle)
{
    for (int i = 0; i < TFW_VAULT_DRAWS; i++) {
        if (v->rng(v->rng_ctx, handle, TFW_VAULT_TA_HANDLE_SIZE) != 0) {
            return TFW_VAULT_TA_GENERIC;
        }
        if (!handle_zero(handle) && !handle_taken(v, handle)) {
            return TFW_VAULT_TA_SUCCESS;
        }
    }
    return TFW_VAULT_TA_GENERIC;
}

void tfw_vault_init(tfw_vault_t *v, const tfw_vault_id_t *maint, tfw_vault_rng_fn rng,
                    void *rng_ctx, void *(*alloc)(size_t n), void (*release)(void *p))
{
    v->items = NULL;
    v->retired = NULL;
    v->drawn = 0;
    v->maint = *maint;
    v->rng = rng;
    v->rng_ctx = rng_ctx;
    v->alloc = alloc;
    v->release = release;
}

void tfw_vault_fini(tfw_vault_t *v)
{
    drop_all(v, &v->items);
    drop_all(v, &v->retired);
}

int tfw_vault_login_ok(uint32_t login)
{
    return login == TFW_VAULT_TA_LOGIN_GROUP || login == TFW_VAULT_TA_LOGIN_APPLICATION ||
           login == TFW_VAULT_TA_LOGIN_USER_APPLICATION ||
           login == TFW_VAULT_TA_LOGIN_GROUP_APPLICATION;
}

uint32_t tfw_vault_open(const tfw_vault_t *v, const tfw_vault_id_t *client)
{
    (void)v;
    return tfw_vault_login_ok(client->login) ? TFW_VAULT_TA_SUCCESS : TFW_VAULT_TA_ACCESS_DENIED;
}

uint32_t tfw_vault_store(tfw_vault_t *v, const tfw_vault_id_t *client, const uint8_t *bytes,
                         size_t len, uint8_t *handle, size_t handle_len)
{
    if (!tfw_vault_login_ok(client->login)) {
        return TFW_VAULT_TA_ACCESS_DENIED;
    }
    if (bytes == NULL || handle == NULL || handle_len != TFW_VAULT_TA_HANDLE_SIZE ||
        len < TFW_VAULT_TA_ITEM_MIN || len > TFW_VAULT_TA_ITEM_MAX) {
        return TFW_VAULT_TA_BAD_PARAMETERS;
    }
    if (v->drawn >= TFW_VAULT_RETIRED_MAX) {
        return TFW_VAULT_TA_OUT_OF_MEMORY;
    }
    tfw_vault_item_t *it = v->alloc(sizeof(*it) + len);
    if (it == NULL) {
        return TFW_VAULT_TA_OUT_OF_MEMORY;
    }
    it->len = len;
    it->owner = *client;
    uint32_t r = draw_handle(v, it->handle);
    if (r != TFW_VAULT_TA_SUCCESS) {
        it->len = 0;
        drop(v, it);
        return r;
    }
    memcpy(it->bytes, bytes, len);
    it->next = v->items;
    v->items = it;
    v->drawn++;
    memcpy(handle, it->handle, TFW_VAULT_TA_HANDLE_SIZE);
    return TFW_VAULT_TA_SUCCESS;
}

uint32_t tfw_vault_fetch(const tfw_vault_t *v, const tfw_vault_id_t *client, const uint8_t *handle,
                         size_t handle_len, uint8_t *out, size_t *out_len)
{
    if (!tfw_vault_login_ok(client->login)) {
        return TFW_VAULT_TA_ACCESS_DENIED;
    }
    if (handle == NULL || handle_len != TFW_VAULT_TA_HANDLE_SIZE || out_len == NULL) {
        return TFW_VAULT_TA_BAD_PARAMETERS;
    }
    const tfw_vault_item_t *it = find_own(v, client, handle);
    if (it == NULL) {
        return TFW_VAULT_TA_ITEM_NOT_FOUND;
    }
    if (*out_len < it->len) {
        *out_len = it->len;
        return TFW_VAULT_TA_SHORT_BUFFER;
    }
    if (out == NULL) {
        return TFW_VAULT_TA_BAD_PARAMETERS;
    }
    memcpy(out, it->bytes, it->len);
    *out_len = it->len;
    return TFW_VAULT_TA_SUCCESS;
}

uint32_t tfw_vault_wipe(tfw_vault_t *v, const tfw_vault_id_t *client, const uint8_t *handle,
                        size_t handle_len)
{
    if (!tfw_vault_login_ok(client->login)) {
        return TFW_VAULT_TA_ACCESS_DENIED;
    }
    if (handle == NULL || handle_len != TFW_VAULT_TA_HANDLE_SIZE) {
        return TFW_VAULT_TA_BAD_PARAMETERS;
    }
    for (tfw_vault_item_t **link = &v->items; *link != NULL; link = &(*link)->next) {
        tfw_vault_item_t *it = *link;
        if (is_own(it, client, handle)) {
            *link = it->next;
            retire(v, it);
            return TFW_VAULT_TA_SUCCESS;
        }
    }
    return TFW_VAULT_TA_ITEM_NOT_FOUND;
}

uint32_t tfw_vault_list(const tfw_vault_t *v, const tfw_vault_id_t *client, uint8_t *out,
                        size_t *out_len)
{
    if (!tfw_vault_login_ok(client->login)) {
        return TFW_VAULT_TA_ACCESS_DENIED;
    }
    if (out_len == NULL) {
        return TFW_VAULT_TA_BAD_PARAMETERS;
    }
    size_t need = 0;
    for (const tfw_vault_item_t *it = v->items; it != NULL; it = it->next) {
        if (same_id(&it->owner, client)) {
            need += TFW_VAULT_TA_HANDLE_SIZE;
        }
    }
    if (*out_len < need) {
        *out_len = need;
        return TFW_VAULT_TA_SHORT_BUFFER;
    }
    if (out == NULL && need > 0) {
        return TFW_VAULT_TA_BAD_PARAMETERS;
    }
    size_t at = 0;
    for (const tfw_vault_item_t *it = v->items; it != NULL; it = it->next) {
        if (same_id(&it->owner, client)) {
            memcpy(out + at, it->handle, TFW_VAULT_TA_HANDLE_SIZE);
            at += TFW_VAULT_TA_HANDLE_SIZE;
        }
    }
    *out_len = need;
    return TFW_VAULT_TA_SUCCESS;
}

uint32_t tfw_vault_maint_stats(const tfw_vault_t *v, const tfw_vault_id_t *client,
                               uint32_t *items, uint32_t *bytes)
{
    if (!tfw_vault_login_ok(client->login) || !same_id(client, &v->maint)) {
        return TFW_VAULT_TA_ACCESS_DENIED;
    }
    if (items == NULL || bytes == NULL) {
        return TFW_VAULT_TA_BAD_PARAMETERS;
    }
    uint32_t n = 0;
    uint32_t b = 0;
    for (const tfw_vault_item_t *it = v->items; it != NULL; it = it->next) {
        n++;
        b += (uint32_t)it->len;
    }
    *items = n;
    *bytes = b;
    return TFW_VAULT_TA_SUCCESS;
}

uint32_t tfw_vault_maint_wipe_all(tfw_vault_t *v, const tfw_vault_id_t *client, uint32_t *wiped)
{
    if (!tfw_vault_login_ok(client->login) || !same_id(client, &v->maint)) {
        return TFW_VAULT_TA_ACCESS_DENIED;
    }
    if (wiped == NULL) {
        return TFW_VAULT_TA_BAD_PARAMETERS;
    }
    uint32_t n = 0;
    while (v->items != NULL) {
        tfw_vault_item_t *it = v->items;
        v->items = it->next;
        retire(v, it);
        n++;
    }
    *wiped = n;
    return TFW_VAULT_TA_SUCCESS;
}
