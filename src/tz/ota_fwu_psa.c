/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The OTA session over the PSA Firmware Update API (#1692): OTA_BEGIN,
 * OTA_DATA, OTA_END and OTA_STATUS for a board whose secure side is TF-M. The
 * service owns the slots; this file carries the stream to it.
 *
 *   OTA_BEGIN  [total_len:4]  the component emptied of what an earlier session
 *              left, then psa_fwu_start. TFW_ERR_BAD_STATE while an update is
 *              staged, on trial or being rolled back, and past
 *              TFW_OTA_BEGIN_BUDGET; TFW_ERR_RANGE for a length that is no
 *              larger than a trailer, larger than the component or not whole pages.
 *   OTA_DATA   [offset:4][bytes] in order. What lies before the tail window
 *              (ota_fwu_psa.h) is image and is written; the window is held.
 *   OTA_END    every byte arrived and the trailer parsed: the rest of the
 *              image written, then psa_fwu_finish.
 *   OTA_STATUS [state:1][received:4] the session's own counters.
 *
 * A session that fails drops its candidate. The service has no read call, so
 * the held trailer and envelope are the only copy: a candidate found at boot
 * has lost them, and is dropped too.
 */
#include <string.h>

#include "psa/update.h"

#include "tfw/boot.h"
#include "tfw/config.h"
#include "boot_image.h"
#include "../core/ota_stage.h"
#include "ota_fwu_psa.h"

#define COMPONENT   ((psa_fwu_component_t)FWU_COMPONENT_ID_NONSECURE)
#define WRITE_ALIGN (1u << PSA_FWU_LOG2_WRITE_ALIGN)

static uint8_t  state;
static uint32_t total;
static uint32_t received;
/* OTA_BEGINs since reset. */
static uint8_t  begins;
/* Where the tail window starts. */
static uint32_t tail_at;
/* The stream's bytes from offset written to received; those before it are with
 * the service. Outside the window less than one aligned block waits here. */
static uint32_t written;
static uint8_t  held[TFW_FWU_TAIL_MAX + WRITE_ALIGN];

static tfw_status_t from_psa(psa_status_t st)
{
    switch (st) {
    case PSA_ERROR_INVALID_SIGNATURE: return TFW_ERR_CRYPTO;
    case PSA_ERROR_BAD_STATE:         return TFW_ERR_BAD_STATE;
    default:                          return TFW_ERR_INTERNAL;
    }
}

/* Takes a component in state from to READY, where the API has a way there
 * without a reboot. */
static psa_status_t empty(uint8_t from)
{
    psa_status_t st = PSA_SUCCESS;

    if (from == PSA_FWU_WRITING || from == PSA_FWU_CANDIDATE) {
        st   = psa_fwu_cancel(COMPONENT);
        from = PSA_FWU_FAILED;
    }
    if (st == PSA_SUCCESS && (from == PSA_FWU_FAILED || from == PSA_FWU_UPDATED)) {
        st = psa_fwu_clean(COMPONENT);
    }
    return st;
}

/* Ends the session and drops its candidate. The service is asked for the
 * state: a refused write or finish may have left the component FAILED. */
static tfw_status_t fail(tfw_status_t st)
{
    psa_fwu_component_info_t info;

    if (psa_fwu_query(COMPONENT, &info) == PSA_SUCCESS) {
        (void)empty(info.state);
    }
    state = TFW_STAGE_FAILED;
    return st;
}

/* The first n held bytes to the service, in pieces it allows. Its largest
 * write is a multiple of its alignment, so only the last piece can be
 * unaligned. */
static psa_status_t write_held(uint32_t n)
{
    psa_status_t st = PSA_SUCCESS;

    for (uint32_t at = 0u; at < n && st == PSA_SUCCESS; at += PSA_FWU_MAX_WRITE_SIZE) {
        uint32_t piece = n - at;

        if (piece > PSA_FWU_MAX_WRITE_SIZE) {
            piece = PSA_FWU_MAX_WRITE_SIZE;
        }
        st = psa_fwu_write(COMPONENT, written + at, &held[at], piece);
    }
    return st;
}

/* At boot: no session. A failed or a finished update is left as the service
 * reports it. The stage is FAILED when the service does not answer, or keeps
 * a candidate that is to be dropped. */
void tfw_stage_init(void)
{
    psa_fwu_component_info_t info;
    psa_status_t             st;

    total    = 0u;
    received = 0u;
    begins   = 0u;
    tail_at  = 0u;
    written  = 0u;
    st = psa_fwu_query(COMPONENT, &info);
    if (st == PSA_SUCCESS &&
        (info.state == PSA_FWU_WRITING || info.state == PSA_FWU_CANDIDATE)) {
        st = empty(info.state);
    }
    state = st == PSA_SUCCESS ? TFW_STAGE_IDLE : TFW_STAGE_FAILED;
}

tfw_status_t tfw_stage_cmd_begin(tfw_reader_t *r, tfw_writer_t *w)
{
    uint32_t                 len = tfw_read_u32(r);
    psa_fwu_component_info_t info;
    psa_status_t             st;

    (void)w;
    /* Every refusal before the budget is spent leaves the stage, and an upload
     * under way, as it was. The per-boot budget, as the core stager's, comes
     * first: past it the service is not asked. */
    if (begins >= (uint8_t)TFW_OTA_BEGIN_BUDGET) {
        return TFW_ERR_BAD_STATE;
    }
    st = psa_fwu_query(COMPONENT, &info);
    if (st != PSA_SUCCESS) {
        return from_psa(st);
    }
    if (info.state == PSA_FWU_STAGED || info.state == PSA_FWU_TRIAL ||
        info.state == PSA_FWU_REJECTED) {
        return TFW_ERR_BAD_STATE;
    }
    if (len <= (uint32_t)TFW_BOOT_TRAILER_LEN || len > info.max_size ||
        (len % (uint32_t)TFW_OTA_PAGE_MAX) != 0u) {
        return TFW_ERR_RANGE;
    }
    begins++;   /* spent by the erase below, whether or not it succeeds */
    total    = len;
    received = 0u;
    written  = 0u;
    tail_at  = len > TFW_FWU_TAIL_MAX ? len - TFW_FWU_TAIL_MAX : 0u;
    st = empty(info.state);
    if (st == PSA_SUCCESS) {
        st = psa_fwu_start(COMPONENT, NULL, 0u);
    }
    if (st != PSA_SUCCESS) {
        return fail(from_psa(st));
    }
    state = TFW_STAGE_RECEIVING;
    return TFW_OK;
}

tfw_status_t tfw_stage_cmd_data(tfw_reader_t *r, tfw_writer_t *w)
{
    uint32_t       off = tfw_read_u32(r);
    uint8_t        n   = tfw_reader_remaining(r);
    const uint8_t *p   = tfw_read_blob(r, n);
    uint32_t       end;
    uint32_t       ready;
    psa_status_t   st;

    (void)w;
    if (state != TFW_STAGE_RECEIVING) {
        return TFW_ERR_BUSY;
    }
    if (off != received || (uint32_t)n > total - received) {
        return TFW_ERR_RANGE;
    }
    memcpy(&held[received - written], p, n);
    end = received + n;
    /* The whole blocks before the window. */
    ready = (end < tail_at ? end : tail_at) - written;
    ready &= ~(uint32_t)(WRITE_ALIGN - 1u);
    if (ready != 0u) {
        st = write_held(ready);
        if (st != PSA_SUCCESS) {
            return fail(from_psa(st));
        }
        written += ready;
        memmove(held, &held[ready], end - written);
    }
    /* Counted once taken: the bytes of a frame that failed are not. */
    received = end;
    return TFW_OK;
}

tfw_status_t tfw_stage_cmd_end(tfw_reader_t *r, tfw_writer_t *w)
{
    tfw_boot_trailer_t tr;
    uint32_t           image_max;
    tfw_status_t       parsed;
    psa_status_t       st;

    (void)r;
    (void)w;
    if (state != TFW_STAGE_RECEIVING) {
        return TFW_ERR_BUSY;
    }
    if (received != total) {
        return fail(TFW_ERR_FRAMING);
    }
    image_max = total - (uint32_t)TFW_BOOT_TRAILER_LEN;
    parsed = tfw_boot_trailer_parse(&held[image_max - written], &tr);
    if (parsed != TFW_OK) {
        return fail(parsed);
    }
    /* An image that ends before the window has had what follows it written as
     * if it were image. */
    if (tr.image_len < written || tr.image_len > image_max) {
        return fail(TFW_ERR_RANGE);
    }
    st = write_held(tr.image_len - written);
    if (st == PSA_SUCCESS) {
        st = psa_fwu_finish(COMPONENT);
    }
    if (st != PSA_SUCCESS) {
        return fail(from_psa(st));
    }
    state = TFW_STAGE_COMPLETE;
    return TFW_OK;
}

tfw_status_t tfw_stage_cmd_status(tfw_reader_t *r, tfw_writer_t *w)
{
    (void)r;
    tfw_write_u8(w, state);
    tfw_write_u32(w, received);
    return TFW_OK;
}
