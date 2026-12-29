/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The OTA session over the PSA Firmware Update API (#1692): OTA_BEGIN,
 * OTA_DATA, OTA_END, OTA_STATUS and OTA_ACTIVATE for a board whose secure side
 * is TF-M. The service owns the slots; this file carries the stream to it.
 *
 *   OTA_BEGIN  [total_len:4]  the component emptied of what an earlier session
 *              left, then psa_fwu_start. TFW_ERR_BAD_STATE while an update is
 *              staged, on trial or being rolled back, and past
 *              TFW_OTA_BEGIN_BUDGET; TFW_ERR_RANGE for a length that is no
 *              larger than a trailer, larger than the component or not whole pages.
 *   OTA_DATA   [offset:4][bytes] in order. What lies before the tail window
 *              (ota_fwu_psa.h) is image and is written; the window is held.
 *   OTA_END    every byte arrived and the trailer parsed; the trailer bound to
 *              this board, not below the floor, its length the image's and its
 *              version the image's security counter; the rest of the image
 *              written, its hash the trailer's measurement; then
 *              psa_fwu_finish. TFW_ERR_PROTECTED_REGION for the floor and for
 *              the counter.
 *   OTA_STATUS [state:1][received:4] the session's own counters.
 *   OTA_ACTIVATE [mode:1] right after an OTA_AUTH whose signature, under the
 *              image key, names the staged image and the mode; then the install
 *              gate (ota_gate_trailer.h) on the held trailer and envelope; then
 *              psa_fwu_install. A refused authorization leaves the image staged
 *              for another; a refusal by the gate ends the session. Mode 0, the
 *              install at the next reset, is the only one: TFW_ERR_UNSUPPORTED
 *              for mode 1.
 *
 * A session that fails drops its candidate. When the service does not, the
 * command answers TFW_ERR_INTERNAL in place of its own refusal: the staged
 * bytes are still there, until an OTA_BEGIN drops them. The service has no
 * read call, so the held trailer and envelope are the only copy: a candidate
 * found at boot has lost them, and is dropped too.
 */
#include <string.h>

#include "psa/update.h"

#include "tfw/boot.h"
#include "tfw/config.h"
#include "tfw/crypto.h"
#include "boot_image.h"
#include "boot_verify.h"
#include "../core/ota_auth.h"
#include "../core/ota_ctl.h"
#include "../core/ota_gate_trailer.h"
#include "../core/ota_stage.h"
#include "mcuboot_image.h"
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
/* The stream's first bytes, MCUboot's header: OTA_END reads them when they are
 * with the service. */
static uint8_t  head[TFW_MCUBOOT_HDR_LEN];
/* How far the staged image is towards its install: an authorization verified
 * for it, which the install uses up, then installed until the reset. */
static enum {
    NOT_AUTHORIZED,
    AUTHORIZED,
    INSTALLED,
} activation;

static tfw_status_t from_psa(psa_status_t st)
{
    switch (st) {
    case PSA_SUCCESS:                 return TFW_OK;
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

/* Ends the session for st and drops its candidate. The service is asked for
 * the state: a refused write or finish may have left the component FAILED.
 * Returns st, or TFW_ERR_INTERNAL when the candidate could not be dropped. */
static tfw_status_t fail(tfw_status_t st)
{
    psa_fwu_component_info_t info;
    psa_status_t             dropped;

    dropped = psa_fwu_query(COMPONENT, &info);
    if (dropped == PSA_SUCCESS) {
        dropped = empty(info.state);
    }
    state = TFW_STAGE_FAILED;
    return dropped == PSA_SUCCESS ? st : TFW_ERR_INTERNAL;
}

/* The first n held bytes to the service, in pieces it allows, and into the
 * image's hash. Its largest write is a multiple of its alignment, so only the
 * last piece can be unaligned. */
static tfw_status_t write_held(uint32_t n)
{
    tfw_status_t st = TFW_OK;

    for (uint32_t at = 0u; at < n && st == TFW_OK; at += PSA_FWU_MAX_WRITE_SIZE) {
        uint32_t piece = n - at;

        if (piece > PSA_FWU_MAX_WRITE_SIZE) {
            piece = PSA_FWU_MAX_WRITE_SIZE;
        }
        st = from_psa(psa_fwu_write(COMPONENT, written + at, &held[at], piece));
        if (st == TFW_OK) {
            st = tfw_fwu_hash_add(&held[at], piece);
        }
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
    activation = NOT_AUTHORIZED;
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
    tfw_status_t             hashing;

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
    activation = NOT_AUTHORIZED;
    st = empty(info.state);
    if (st == PSA_SUCCESS) {
        st = psa_fwu_start(COMPONENT, NULL, 0u);
    }
    if (st != PSA_SUCCESS) {
        return fail(from_psa(st));
    }
    hashing = tfw_fwu_hash_begin();
    if (hashing != TFW_OK) {
        return fail(hashing);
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

    (void)w;
    if (state != TFW_STAGE_RECEIVING) {
        return TFW_ERR_BUSY;
    }
    if (off != received || (uint32_t)n > total - received) {
        return TFW_ERR_RANGE;
    }
    for (uint32_t i = 0u; i < n && off + i < sizeof head; i++) {
        head[off + i] = p[i];
    }
    memcpy(&held[received - written], p, n);
    end = received + n;
    /* The whole blocks before the window. */
    ready = (end < tail_at ? end : tail_at) - written;
    ready &= ~(uint32_t)(WRITE_ALIGN - 1u);
    if (ready != 0u) {
        tfw_status_t st = write_held(ready);

        if (st != TFW_OK) {
            return fail(st);
        }
        written += ready;
        memmove(held, &held[ready], end - written);
    }
    /* Counted once taken: the bytes of a frame that failed are not. */
    received = end;
    return TFW_OK;
}

/* The trailer, once every byte has arrived: the last held bytes, which stay
 * where they are after OTA_END. */
static const uint8_t *held_trailer(void)
{
    return &held[total - (uint32_t)TFW_BOOT_TRAILER_LEN - written];
}

/* Holds the trailer against this board, the floor, and what MCUboot reads in
 * the image that ends within the first image_max bytes of the stream. */
static tfw_status_t permit(const tfw_boot_trailer_t *tr, uint32_t image_max)
{
    tfw_mcuboot_image_t img;
    uint32_t            floor;
    tfw_status_t        st = tfw_boot_binding_permit(tr, (uint8_t)TFW_BOARD_ID);

    if (st == TFW_OK) {
        st = tfw_fwu_floor(&floor);
    }
    if (st == TFW_OK) {
        st = tfw_boot_rollback_permit(tr->image_version, floor);
    }
    if (st == TFW_OK) {
        st = tfw_mcuboot_read(head, held, written, image_max - written, &img);
    }
    if (st == TFW_OK && img.len != tr->image_len) {
        st = TFW_ERR_CRYPTO;
    }
    /* The one number: the version the host sees is the one MCUboot enforces. */
    if (st == TFW_OK && img.counter != tr->image_version) {
        st = TFW_ERR_PROTECTED_REGION;
    }
    return st;
}

tfw_status_t tfw_stage_cmd_end(tfw_reader_t *r, tfw_writer_t *w)
{
    tfw_boot_trailer_t tr;
    uint8_t            digest[TFW_BOOT_MEASURE_LEN];
    uint32_t           image_max;
    tfw_status_t       st;

    (void)r;
    (void)w;
    if (state != TFW_STAGE_RECEIVING) {
        return TFW_ERR_BUSY;
    }
    if (received != total) {
        return fail(TFW_ERR_FRAMING);
    }
    image_max = total - (uint32_t)TFW_BOOT_TRAILER_LEN;
    st = tfw_boot_trailer_parse(held_trailer(), &tr);
    if (st != TFW_OK) {
        return fail(st);
    }
    /* An image that ends before the window has had what follows it written as
     * if it were image. */
    if (tr.image_len < written || tr.image_len > image_max) {
        return fail(TFW_ERR_RANGE);
    }
    st = permit(&tr, image_max);
    if (st == TFW_OK) {
        st = write_held(tr.image_len - written);
    }
    if (st == TFW_OK) {
        st = tfw_fwu_hash_end(digest);
    }
    if (st == TFW_OK && memcmp(digest, tr.measurement, sizeof digest) != 0) {
        st = TFW_ERR_CRYPTO;
    }
    if (st == TFW_OK) {
        st = from_psa(psa_fwu_finish(COMPONENT));
    }
    if (st != TFW_OK) {
        return fail(st);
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

/* Verifies sig as the authorization to install the staged image in mode.
 * TFW_ERR_BAD_STATE without one that waits for it. */
tfw_status_t tfw_stage_authorize(const uint8_t sig[TFW_OTA_AUTH_SIG_LEN], uint8_t mode)
{
    tfw_boot_trailer_t tr;
    uint8_t            tbs[TFW_BOOT_COSE_ACTIVATE_MAX];
    uint8_t            h[TFW_SHA256_LEN];
    uint8_t            n;
    tfw_status_t       st;

    if (state != TFW_STAGE_COMPLETE || activation == INSTALLED) {
        return TFW_ERR_BAD_STATE;
    }
    activation = NOT_AUTHORIZED;
    st = tfw_boot_trailer_parse(held_trailer(), &tr);
    if (st != TFW_OK) {
        return st;
    }
    n  = tfw_boot_cose_activate(tbs, tr.measurement, tr.image_version, mode);
    st = tfw_crypto_sha256(tbs, n, h);
    if (st == TFW_OK) {
        st = tfw_crypto_verify_image(h, sig);
    }
    if (st == TFW_OK) {
        activation = AUTHORIZED;
    }
    return st;
}

/* The install gate on the held trailer and on the envelope between the image
 * and the trailer: a u16 length, then the envelope. One that would run into
 * the trailer is refused here, and so is none: erased padding reads as a
 * length of 0xFFFF. The gate refuses an empty one and one too long. */
static tfw_status_t gate(void)
{
    tfw_boot_platform_t p;
    tfw_boot_trailer_t  tr;
    const uint8_t      *env;
    uint32_t            room;
    uint16_t            len;
    tfw_status_t        st = tfw_boot_trailer_parse(held_trailer(), &tr);

    if (st != TFW_OK) {
        return st;
    }
    room = total - (uint32_t)TFW_BOOT_TRAILER_LEN - tr.image_len;
    /* The trailer follows, so the two bytes are held whatever the room. */
    env = &held[tr.image_len - written];
    len = (uint16_t)(env[0] | ((uint16_t)env[1] << 8));
    if (2u + (uint32_t)len > room) {
        return TFW_ERR_RANGE;
    }
    memset(&p, 0, sizeof p);
    st = tfw_fwu_floor(&p.rollback_floor);
    if (st != TFW_OK) {
        return st;
    }
    /* OTA_END measured the image and found it the trailer's. */
    return tfw_ota_gate_trailer(&p, held_trailer(), tr.measurement, tr.image_len, &env[2], len);
}

/* Installs the image tfw_stage_authorize accepted, once the gate has passed
 * it; the authorization is used up either way. */
tfw_status_t tfw_stage_activate(void)
{
    psa_status_t installed;
    tfw_status_t st;

    if (state != TFW_STAGE_COMPLETE || activation != AUTHORIZED) {
        return TFW_ERR_BAD_STATE;
    }
    activation = NOT_AUTHORIZED;
    st = gate();
    if (st == TFW_OK) {
        installed = psa_fwu_install();
        /* MCUboot moves the image at the next reset. */
        st = installed == PSA_SUCCESS_REBOOT ? TFW_OK : from_psa(installed);
    }
    if (st != TFW_OK) {
        return fail(st);
    }
    activation = INSTALLED;
    return TFW_OK;
}

/* The operator gate is the non-secure client's: nothing here asks for it. */
tfw_status_t tfw_otactl_cmd_activate(tfw_reader_t *r, tfw_writer_t *w)
{
    uint8_t        mode = tfw_read_u8(r);
    const uint8_t *sig;
    tfw_status_t   st;

    (void)w;
    if (mode > 1u) {
        return TFW_ERR_RANGE;
    }
    sig = tfw_ota_auth_take();
    if (mode != 0u) {
        return TFW_ERR_UNSUPPORTED;
    }
    /* As src/core/ota_activate.c: the same exchange again, with no OTA_AUTH
     * since, is a retry whose reply was lost. */
    if (activation == INSTALLED) {
        return (sig == NULL && tfw_ota_auth_arrived() == 0u) ? TFW_OK : TFW_ERR_BAD_STATE;
    }
    if (sig == NULL) {
        return TFW_ERR_AUTH_REQUIRED;
    }
    st = tfw_stage_authorize(sig, mode);
    if (st == TFW_OK) {
        st = tfw_stage_activate();
    }
    if (st == TFW_OK) {
        tfw_ota_auth_settle();
    }
    return st;
}
