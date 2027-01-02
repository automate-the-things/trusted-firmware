/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The OTA session over the PSA Firmware Update API (#1692): OTA_BEGIN,
 * OTA_DATA, OTA_END, OTA_STATUS, OTA_ACTIVATE, OTA_CONFIRM and OTA_INFO for a
 * board whose secure side is TF-M. The service owns the slots; this file
 * carries the stream to it, and keeps a record of the last update over a reset
 * (ota_fwu_record.h).
 *
 *   OTA_BEGIN  [total_len:4]  the component emptied of what an earlier session
 *              left, then psa_fwu_start. TFW_ERR_BAD_STATE while an update is
 *              staged, on trial or being rolled back, and past
 *              TFW_OTA_BEGIN_BUDGET; TFW_ERR_RANGE for a length that is no
 *              larger than a trailer, larger than the component or not whole pages.
 *   OTA_DATA   [offset:4][bytes] in order. What lies before the tail window
 *              (ota_fwu_psa.h) is image and is written; the window is held.
 *   OTA_END    every byte arrived and the trailer parsed; the trailer bound to
 *              this board, not below the floor nor more than
 *              TFW_BOOT_FLOOR_MAX_STEP above it, its length the image's and its
 *              version the image's security counter and its header's version;
 *              the rest of the image written, its hash the trailer's
 *              measurement; then psa_fwu_finish. TFW_ERR_PROTECTED_REGION below
 *              the floor and for a counter or a header that differs;
 *              TFW_ERR_RANGE for the step and for a version above
 *              TFW_FWU_COUNTER_MAX.
 *   OTA_STATUS [state:1][received:4] the session's own counters.
 *   OTA_ACTIVATE [mode:1] right after an OTA_AUTH whose signature, under the
 *              image key, names the staged image and the mode; then the install
 *              gate (ota_gate_trailer.h) on the held trailer and envelope; then
 *              the record, and psa_fwu_install. A refused authorization leaves
 *              the image staged for another; a refusal after it ends the
 *              session. Either mode installs at the next reset: the one that
 *              follows the reply in mode 1 is the non-secure client's.
 *   OTA_CONFIRM right after an OTA_AUTH whose signature, under the image key,
 *              names the image that runs; then the record, psa_fwu_accept and
 *              psa_fwu_clean. TFW_ERR_BAD_STATE when no trial is on.
 *   OTA_INFO   [slot:1] the reply of src/core/ota_ctl.c: slot 0 is the image
 *              that runs, slot 1 the one being staged.
 *
 * An image is known by one number: its security counter, its MCUboot version
 * and the trailer's image_version. The floor is the number of the last
 * confirmed image: the one that runs, or during a trial the one before it.
 * MCUboot raises its stored counter to the same number at the first start after
 * the confirm, and that counter, which no partition can read, stays the
 * authority. A trial is on while the service says so of the image the record
 * names; one that something else installed is not this file's to confirm. While
 * the service's answer or the record cannot be read, the commands that need
 * them answer an error, and nothing is installed or accepted.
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
#include "../core/ota_trial.h"
#include "../core/update_request.h"
#include "mcuboot_image.h"
#include "ota_fwu_psa.h"
#include "ota_fwu_record.h"

#define COMPONENT   ((psa_fwu_component_t)FWU_COMPONENT_ID_NONSECURE)
#define WRITE_ALIGN (1u << PSA_FWU_LOG2_WRITE_ALIGN)

/* The image that runs, and the one being staged. */
#define SLOTS 2u

/* OTA_INFO's flags, as src/core/ota_ctl.c. */
#define INFO_FLAG_FELL_BACK 0x01u
#define INFO_FLAG_REFUSED   0x02u
#define INFO_FLAG_TRIAL     0x04u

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
/* The mode of the OTA_ACTIVATE that installed it. */
static uint8_t  activated_mode;
/* The update record, once a start has settled it. */
static tfw_fwu_record_t rec;
static uint8_t          settled;

/* What the service says now. */
typedef struct {
    uint32_t running;    /* the running image's number */
    uint8_t  on_trial;   /* it is the record's installed image, on its trial */
} now_t;

static tfw_status_t from_psa(psa_status_t st)
{
    switch (st) {
    case PSA_SUCCESS:                 return TFW_OK;
    case PSA_ERROR_INVALID_SIGNATURE: return TFW_ERR_CRYPTO;
    case PSA_ERROR_BAD_STATE:         return TFW_ERR_BAD_STATE;
    default:                          return TFW_ERR_INTERNAL;
    }
}

/* The state the record is settled by. A component the bootloader has nothing
 * to do for is READY to it, whatever a session or a confirm left there. */
static uint8_t start_state(uint8_t from)
{
    return (from == PSA_FWU_TRIAL || from == PSA_FWU_STAGED || from == PSA_FWU_REJECTED)
               ? from : (uint8_t)PSA_FWU_READY;
}

/* Asks the service what runs, and settles the record where the start could
 * not. */
static tfw_status_t look(now_t *now)
{
    psa_fwu_component_info_t info;
    psa_status_t             got = psa_fwu_query(COMPONENT, &info);

    if (got != PSA_SUCCESS) {
        return from_psa(got);
    }
    now->running = TFW_MCUBOOT_NUMBER(info.version.major, info.version.minor, info.version.patch);
    if (settled == 0u) {
        tfw_status_t st = tfw_fwu_record_settle(&rec, start_state(info.state), now->running);

        if (st != TFW_OK) {
            return st;
        }
        settled = 1u;
    }
    now->on_trial = info.state == PSA_FWU_TRIAL &&
                    (rec.phase == TFW_FWU_TRIAL || rec.phase == TFW_FWU_CONFIRMING) &&
                    rec.installed.version == now->running;
    return TFW_OK;
}

static uint32_t floor_of(const now_t *now)
{
    return now->on_trial != 0u ? rec.earlier.version : now->running;
}

tfw_status_t tfw_fwu_floor(uint32_t *out)
{
    now_t        now;
    tfw_status_t st = look(&now);

    if (st == TFW_OK) {
        *out = floor_of(&now);
    }
    return st;
}

uint8_t tfw_ota_trial_on(void)
{
    now_t now;

    return look(&now) == TFW_OK && now.on_trial != 0u;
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
    now_t                    now;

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
    /* A record that cannot be settled here is by the first command that needs it. */
    settled = 0u;
    (void)look(&now);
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
    uint32_t            raised;
    tfw_status_t        st = tfw_boot_binding_permit(tr, (uint8_t)TFW_BOARD_ID);

    if (st == TFW_OK) {
        st = tfw_fwu_floor(&floor);
    }
    if (st == TFW_OK) {
        st = tfw_boot_rollback_permit(tr->image_version, floor);
    }
    /* A confirm raises MCUboot's counter to it, for good. */
    if (st == TFW_OK) {
        st = tfw_boot_floor_advance(tr->image_version, floor, &raised);
    }
    if (st == TFW_OK && raised > TFW_FWU_COUNTER_MAX) {
        st = TFW_ERR_RANGE;
    }
    if (st == TFW_OK) {
        st = tfw_mcuboot_read(head, held, written, image_max - written, &img);
    }
    if (st == TFW_OK && img.len != tr->image_len) {
        st = TFW_ERR_CRYPTO;
    }
    /* The one number: the version the host sees is the one MCUboot enforces,
     * and the one the service answers for the image once it runs. */
    if (st == TFW_OK &&
        (img.counter != tr->image_version || img.version != tr->image_version)) {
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

/* Verifies sig, under the image key, over the n bytes at tbs. */
static tfw_status_t verify(const uint8_t *tbs, uint8_t n, const uint8_t sig[TFW_OTA_AUTH_SIG_LEN])
{
    uint8_t      h[TFW_SHA256_LEN];
    tfw_status_t st = tfw_crypto_sha256(tbs, n, h);

    if (st == TFW_OK) {
        st = tfw_crypto_verify_image(h, sig);
    }
    return st;
}

/* Verifies sig as the authorization to install the staged image in mode.
 * TFW_ERR_BAD_STATE without one that waits for it. */
tfw_status_t tfw_stage_authorize(const uint8_t sig[TFW_OTA_AUTH_SIG_LEN], uint8_t mode)
{
    tfw_boot_trailer_t tr;
    uint8_t            tbs[TFW_BOOT_COSE_ACTIVATE_MAX];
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
    st = verify(tbs, n, sig);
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

/* Puts the staged image on record as installed, then hands it to MCUboot, which
 * moves it at the next reset. The record comes first: a reset between the two
 * finds it, and one that cannot be written stops the install. When the service
 * refuses, the earlier record is put back. */
static tfw_status_t install(void)
{
    tfw_fwu_record_t       before;
    const tfw_fwu_image_t *runs;
    tfw_boot_trailer_t     tr;
    now_t                  now;
    psa_status_t           installed;
    tfw_status_t           st = look(&now);

    if (st == TFW_OK) {
        st = tfw_boot_trailer_parse(held_trailer(), &tr);
    }
    if (st != TFW_OK) {
        return st;
    }
    before = rec;
    runs   = tfw_fwu_record_running(&before);
    memset(&rec, 0, sizeof rec);
    rec.phase             = TFW_FWU_INSTALLED;
    rec.installed.version = tr.image_version;
    memcpy(rec.installed.measurement, tr.measurement, TFW_BOOT_MEASURE_LEN);
    rec.earlier.version = now.running;
    if (runs != NULL) {
        memcpy(rec.earlier.measurement, runs->measurement, TFW_BOOT_MEASURE_LEN);
    }
    st = tfw_fwu_record_store(&rec);
    if (st != TFW_OK) {
        rec = before;
        return st;
    }
    installed = psa_fwu_install();
    if (installed == PSA_SUCCESS_REBOOT) {
        return TFW_OK;
    }
    rec = before;
    st  = tfw_fwu_record_store(&rec);
    return st == TFW_OK ? from_psa(installed) : st;
}

/* Installs the image tfw_stage_authorize accepted, once the gate has passed
 * it; the authorization is used up either way. */
tfw_status_t tfw_stage_activate(void)
{
    tfw_status_t st;

    if (state != TFW_STAGE_COMPLETE || activation != AUTHORIZED) {
        return TFW_ERR_BAD_STATE;
    }
    activation = NOT_AUTHORIZED;
    st = gate();
    if (st == TFW_OK) {
        st = install();
    }
    if (st != TFW_OK) {
        return fail(st);
    }
    activation = INSTALLED;
    return TFW_OK;
}

uint8_t tfw_stage_install_pending(void)
{
    return activation == INSTALLED;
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
    /* As src/core/ota_activate.c: the same exchange again, with no OTA_AUTH
     * since, is a retry whose reply was lost. */
    if (activation == INSTALLED) {
        return (sig == NULL && tfw_ota_auth_arrived() == 0u && mode == activated_mode)
                   ? TFW_OK : TFW_ERR_BAD_STATE;
    }
    if (sig == NULL) {
        return TFW_ERR_AUTH_REQUIRED;
    }
    st = tfw_stage_authorize(sig, mode);
    if (st == TFW_OK) {
        st = tfw_stage_activate();
    }
    if (st == TFW_OK) {
        activated_mode = mode;
        tfw_ota_auth_settle();
    }
    return st;
}

/* The operator gate is the non-secure client's here too. */
tfw_status_t tfw_otactl_cmd_confirm(tfw_reader_t *r, tfw_writer_t *w)
{
    const uint8_t *sig = tfw_ota_auth_take();
    uint8_t        tbs[TFW_BOOT_COSE_CONFIRM_MAX];
    uint8_t        n;
    now_t          now;
    tfw_status_t   st;

    (void)r;
    (void)w;
    if (sig == NULL) {
        return TFW_ERR_AUTH_REQUIRED;
    }
    st = look(&now);
    if (st != TFW_OK) {
        return st;
    }
    if (now.on_trial == 0u) {
        return TFW_ERR_BAD_STATE;
    }
    n  = tfw_boot_cose_confirm(tbs, rec.installed.measurement, rec.installed.version);
    st = verify(tbs, n, sig);
    if (st != TFW_OK) {
        return st;
    }
    /* A reset between the accept and the last write finds this phase, and the
     * image that runs then tells whether the accept was made. */
    rec.phase = TFW_FWU_CONFIRMING;
    st = tfw_fwu_record_store(&rec);
    if (st == TFW_OK) {
        st = from_psa(psa_fwu_accept());
    }
    if (st != TFW_OK) {
        return st;
    }
    /* The image is confirmed. What fails from here on does not undo it: the
     * next start settles the record, and the next OTA_BEGIN cleans. */
    rec.phase = TFW_FWU_CONFIRMED;
    (void)tfw_fwu_record_store(&rec);
    (void)psa_fwu_clean(COMPONENT);
    return TFW_OK;
}

tfw_status_t tfw_otactl_cmd_info(tfw_reader_t *r, tfw_writer_t *w)
{
    static const uint8_t   unknown[TFW_BOOT_MEASURE_LEN];
    uint8_t                slot        = tfw_read_u8(r);
    const uint8_t         *measurement = unknown;
    uint32_t               version     = 0u;
    uint8_t                flags       = 0u;
    uint8_t                slot_state  = state;
    const tfw_fwu_image_t *runs;
    tfw_boot_trailer_t     tr;
    now_t                  now;
    tfw_status_t           st;

    if (slot >= SLOTS) {
        return TFW_ERR_RANGE;
    }
    st = look(&now);
    if (st != TFW_OK) {
        return st;
    }
    if (now.on_trial != 0u) {
        flags = INFO_FLAG_TRIAL;
    } else if (rec.phase == TFW_FWU_FELL_BACK) {
        flags = INFO_FLAG_FELL_BACK;
    } else if (rec.phase == TFW_FWU_REFUSED) {
        flags = INFO_FLAG_FELL_BACK | INFO_FLAG_REFUSED;
    }
    if (slot == 0u) {
        slot_state = now.on_trial != 0u ? TFW_BOOT_STATE_TRIAL : TFW_BOOT_STATE_GOOD;
        version    = now.running;
        runs       = tfw_fwu_record_running(&rec);
        if (runs != NULL) {
            measurement = runs->measurement;
        }
    } else if (state == TFW_STAGE_COMPLETE &&
               tfw_boot_trailer_parse(held_trailer(), &tr) == TFW_OK) {
        version     = tr.image_version;
        measurement = tr.measurement;
    }
    tfw_write_u8(w, SLOTS);
    tfw_write_u8(w, 0u);   /* the active one */
    tfw_write_u8(w, flags);
    tfw_write_u32(w, floor_of(&now));
    tfw_write_u8(w, slot_state);
    tfw_write_u32(w, version);
    tfw_write_blob(w, measurement, TFW_BOOT_MEASURE_LEN);
    return TFW_OK;
}

_Static_assert(TFW_OTA_SLOTS <= SLOTS,
               "a board profile promises more update slots than the service has");

uint8_t tfw_update_slots(void)
{
    return SLOTS;
}
