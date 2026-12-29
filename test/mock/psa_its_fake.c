/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Host fake of PSA Internal Trusted Storage (psa/internal_trusted_storage.h):
 * one object. A set replaces it whole or, when it fails, leaves it. A second
 * identifier beside the first answers PSA_ERROR_INVALID_ARGUMENT, so a caller
 * that uses two is seen.
 */
#include <string.h>

#include "psa_its_fake.h"

static uint8_t           object[PSA_ITS_FAKE_MAX];
static size_t            object_len;
static uint8_t           present;
/* 0, which the API reserves, until a call names one. */
static psa_storage_uid_t object_uid;
static unsigned          calls[PSA_ITS_FAKE_CALLS];
static psa_status_t      failure[PSA_ITS_FAKE_CALLS];

void psa_its_fake_reset(void)
{
    present    = 0u;
    object_len = 0u;
    object_uid = 0u;
    memset(calls, 0, sizeof calls);
    memset(failure, 0, sizeof failure);
}

void psa_its_fake_fail(psa_its_fake_call_t call, psa_status_t status)
{
    failure[call] = status;
}

unsigned psa_its_fake_calls(psa_its_fake_call_t call)
{
    return calls[call];
}

const uint8_t *psa_its_fake_object(size_t *len)
{
    *len = object_len;
    return present != 0u ? object : NULL;
}

void psa_its_fake_put(const uint8_t *p, size_t len)
{
    memcpy(object, p, len);
    object_len = len;
    present    = 1u;
}

/* Counts the call and answers the failure set for it, once. */
static psa_status_t enter(psa_its_fake_call_t call, psa_storage_uid_t uid)
{
    psa_status_t st = failure[call];

    calls[call]++;
    failure[call] = PSA_SUCCESS;
    if (st != PSA_SUCCESS) {
        return st;
    }
    if (uid == 0u || (object_uid != 0u && uid != object_uid)) {
        return PSA_ERROR_INVALID_ARGUMENT;
    }
    object_uid = uid;
    return PSA_SUCCESS;
}

psa_status_t psa_its_set(psa_storage_uid_t uid, size_t data_length, const void *p_data,
                         psa_storage_create_flags_t create_flags)
{
    psa_status_t st = enter(PSA_ITS_FAKE_SET, uid);

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (create_flags != PSA_STORAGE_FLAG_NONE || data_length > sizeof object) {
        return PSA_ERROR_NOT_SUPPORTED;
    }
    psa_its_fake_put(p_data, data_length);
    return PSA_SUCCESS;
}

psa_status_t psa_its_get(psa_storage_uid_t uid, size_t data_offset, size_t data_size,
                         void *p_data, size_t *p_data_length)
{
    psa_status_t st = enter(PSA_ITS_FAKE_GET, uid);
    size_t       n;

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (present == 0u) {
        return PSA_ERROR_DOES_NOT_EXIST;
    }
    if (data_offset > object_len) {
        return PSA_ERROR_INVALID_ARGUMENT;
    }
    n = object_len - data_offset;
    if (n > data_size) {
        n = data_size;
    }
    memcpy(p_data, &object[data_offset], n);
    *p_data_length = n;
    return PSA_SUCCESS;
}

psa_status_t psa_its_remove(psa_storage_uid_t uid)
{
    psa_status_t st = enter(PSA_ITS_FAKE_REMOVE, uid);

    if (st == PSA_SUCCESS && present == 0u) {
        st = PSA_ERROR_DOES_NOT_EXIST;
    }
    if (st == PSA_SUCCESS) {
        present    = 0u;
        object_len = 0u;
    }
    return st;
}
