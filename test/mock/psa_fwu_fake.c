/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Host fake of the PSA Firmware Update service, API 1.0 (psa/update.h): one
 * component that needs a reboot to install, and the specification's state
 * machine over it:
 *
 *   READY -start-> WRITING -finish-> CANDIDATE -install-> STAGED
 *   WRITING, CANDIDATE -cancel-> FAILED      FAILED, UPDATED -clean-> READY
 *   STAGED -reject-> FAILED                  TRIAL -reject-> REJECTED
 *   TRIAL -accept-> UPDATED
 *
 * A call in any other state answers PSA_ERROR_BAD_STATE. A write the
 * specification refuses (an offset off the alignment, an empty or an oversized
 * block, a block past the staging area) answers PSA_ERROR_INVALID_ARGUMENT,
 * and one of an unaligned size is padded up to the alignment.
 */
#include <string.h>

#include "psa_fwu_fake.h"

#define ALIGN   (1u << PSA_FWU_LOG2_WRITE_ALIGN)
#define ERASED  0xFFu
#define PADDING 0x00u
/* The version in an MCUboot header: major, minor, revision little endian. */
#define AT_VERSION 20u

static uint8_t      state;
static psa_status_t error;
/* The active image's version, and that of the one a revert brings back. */
static uint32_t     active;
static uint32_t     previous;
static uint8_t      staging[PSA_FWU_FAKE_MAX_SIZE];
static size_t       staged_len;
static unsigned     calls[PSA_FWU_FAKE_CALLS];
static psa_status_t failure[PSA_FWU_FAKE_CALLS];

static void erase(void)
{
    memset(staging, ERASED, sizeof staging);
    staged_len = 0u;
}

void psa_fwu_fake_reset(void)
{
    state    = PSA_FWU_READY;
    error    = PSA_SUCCESS;
    active   = 0u;
    previous = 0u;
    erase();
    memset(calls, 0, sizeof calls);
    memset(failure, 0, sizeof failure);
}

void psa_fwu_fake_set_state(uint8_t s)
{
    state = s;
}

uint8_t psa_fwu_fake_state(void)
{
    return state;
}

void psa_fwu_fake_set_version(uint32_t number)
{
    active = number;
}

void psa_fwu_fake_reboot(uint8_t starts)
{
    const uint8_t *v = &staging[AT_VERSION];

    if (state == PSA_FWU_STAGED && starts != 0u) {
        previous = active;
        active   = ((uint32_t)v[0] << 24) | ((uint32_t)v[1] << 16) | ((uint32_t)v[3] << 8) | v[2];
        state    = PSA_FWU_TRIAL;
    } else {
        if (state == PSA_FWU_TRIAL) {
            active = previous;
        }
        state = PSA_FWU_READY;
    }
    error = PSA_SUCCESS;
    erase();
}

void psa_fwu_fake_fail(psa_fwu_fake_call_t call, psa_status_t status)
{
    failure[call] = status;
}

unsigned psa_fwu_fake_calls(psa_fwu_fake_call_t call)
{
    return calls[call];
}

const uint8_t *psa_fwu_fake_staged(size_t *len)
{
    *len = staged_len;
    return staging;
}

/* Counts the call and answers the failure set for it, once. */
static psa_status_t enter(psa_fwu_fake_call_t call)
{
    psa_status_t st = failure[call];

    calls[call]++;
    failure[call] = PSA_SUCCESS;
    return st;
}

/* enter() for a call on one component that needs it in state a or b. */
static psa_status_t enter_in(psa_fwu_fake_call_t call, psa_fwu_component_t component,
                             uint8_t a, uint8_t b)
{
    psa_status_t st = enter(call);

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (component != FWU_COMPONENT_ID_NONSECURE) {
        return PSA_ERROR_DOES_NOT_EXIST;
    }
    return (state == a || state == b) ? PSA_SUCCESS : PSA_ERROR_BAD_STATE;
}

static void set_failed(psa_status_t why)
{
    state = PSA_FWU_FAILED;
    error = why;
}

psa_status_t psa_fwu_query(psa_fwu_component_t component, psa_fwu_component_info_t *info)
{
    psa_status_t st = enter_in(PSA_FWU_FAKE_QUERY, component, state, state);

    if (st == PSA_SUCCESS) {
        memset(info, 0, sizeof *info);
        info->state    = state;
        info->error    = error;
        info->max_size = PSA_FWU_FAKE_MAX_SIZE;
        info->version.major = (uint8_t)(active >> 24);
        info->version.minor = (uint8_t)(active >> 16);
        info->version.patch = (uint16_t)active;
    }
    return st;
}

/* The component's manifest is in the image, so a detached one is refused. */
psa_status_t psa_fwu_start(psa_fwu_component_t component, const void *manifest,
                           size_t manifest_size)
{
    psa_status_t st = enter_in(PSA_FWU_FAKE_START, component, PSA_FWU_READY, PSA_FWU_READY);

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (manifest != NULL || manifest_size != 0u) {
        return PSA_ERROR_INVALID_ARGUMENT;
    }
    state = PSA_FWU_WRITING;
    return PSA_SUCCESS;
}

psa_status_t psa_fwu_write(psa_fwu_component_t component, size_t image_offset,
                           const void *block, size_t block_size)
{
    psa_status_t st = enter_in(PSA_FWU_FAKE_WRITE, component, PSA_FWU_WRITING, PSA_FWU_WRITING);
    size_t       end;

    if (st == PSA_ERROR_INVALID_SIGNATURE) {
        set_failed(st);
    }
    if (st != PSA_SUCCESS) {
        return st;
    }
    if (image_offset % ALIGN != 0u || block_size == 0u || block_size > PSA_FWU_MAX_WRITE_SIZE ||
        image_offset > sizeof staging || block_size > sizeof staging - image_offset) {
        return PSA_ERROR_INVALID_ARGUMENT;
    }
    end = image_offset + block_size;
    memcpy(&staging[image_offset], block, block_size);
    if (end > staged_len) {
        staged_len = end;
    }
    for (; end % ALIGN != 0u; end++) {
        staging[end] = PADDING;
    }
    return PSA_SUCCESS;
}

psa_status_t psa_fwu_finish(psa_fwu_component_t component)
{
    psa_status_t st = enter_in(PSA_FWU_FAKE_FINISH, component, PSA_FWU_WRITING, PSA_FWU_WRITING);

    if (st == PSA_ERROR_INVALID_SIGNATURE) {
        set_failed(st);
    }
    if (st == PSA_SUCCESS) {
        state = PSA_FWU_CANDIDATE;
    }
    return st;
}

psa_status_t psa_fwu_cancel(psa_fwu_component_t component)
{
    psa_status_t st = enter_in(PSA_FWU_FAKE_CANCEL, component, PSA_FWU_WRITING, PSA_FWU_CANDIDATE);

    if (st == PSA_SUCCESS) {
        set_failed(PSA_SUCCESS);
    }
    return st;
}

psa_status_t psa_fwu_clean(psa_fwu_component_t component)
{
    psa_status_t st = enter_in(PSA_FWU_FAKE_CLEAN, component, PSA_FWU_FAILED, PSA_FWU_UPDATED);

    if (st == PSA_SUCCESS) {
        state = PSA_FWU_READY;
        error = PSA_SUCCESS;
        erase();
    }
    return st;
}

psa_status_t psa_fwu_install(void)
{
    psa_status_t st = enter_in(PSA_FWU_FAKE_INSTALL, FWU_COMPONENT_ID_NONSECURE,
                               PSA_FWU_CANDIDATE, PSA_FWU_CANDIDATE);

    if (st != PSA_SUCCESS) {
        return st;
    }
    state = PSA_FWU_STAGED;
    return PSA_SUCCESS_REBOOT;
}

psa_status_t psa_fwu_request_reboot(void)
{
    return enter(PSA_FWU_FAKE_REQUEST_REBOOT);
}

psa_status_t psa_fwu_reject(psa_status_t why)
{
    psa_status_t st = enter_in(PSA_FWU_FAKE_REJECT, FWU_COMPONENT_ID_NONSECURE,
                               PSA_FWU_STAGED, PSA_FWU_TRIAL);

    if (st != PSA_SUCCESS) {
        return st;
    }
    if (state == PSA_FWU_STAGED) {
        set_failed(why);
        return PSA_SUCCESS;
    }
    state = PSA_FWU_REJECTED;
    error = why;
    return PSA_SUCCESS_REBOOT;
}

psa_status_t psa_fwu_accept(void)
{
    psa_status_t st = enter_in(PSA_FWU_FAKE_ACCEPT, FWU_COMPONENT_ID_NONSECURE,
                               PSA_FWU_TRIAL, PSA_FWU_TRIAL);

    if (st == PSA_SUCCESS) {
        state = PSA_FWU_UPDATED;
    }
    return st;
}
