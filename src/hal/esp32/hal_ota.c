/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The OTA session on esp_ota: OTA_BEGIN, OTA_DATA, OTA_END, OTA_STATUS,
 * OTA_INFO, OTA_ACTIVATE and OTA_CONFIRM, and the trial's state (issue #48,
 * docs/esp32-p4/architecture.md section 2.3).
 *
 * ESP-IDF owns the slots, otadata, the image check and the rollback (L2): the
 * image is written into the OTA partition that is not running, through
 * esp_ota; esp_ota_set_boot_partition activates it; ESP-IDF's bootloader
 * (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE) boots it once in PENDING_VERIFY and
 * falls back unless the entry is VALID by then: layer 0 (boot/hal/esp32/
 * boot_l0.c) writes it VALID when OTA_CONFIRM's request verifies.
 *
 *   OTA_BEGIN  [total_len:4]  the slot esp_ota_get_next_update_partition names,
 *              opened with OTA_WITH_SEQUENTIAL_WRITES: each sector is erased as
 *              the stream reaches it, so no command waits on a 6 MB erase.
 *              TFW_ERR_RANGE for a length that is no larger than a trailer or
 *              larger than the slot; TFW_ERR_BAD_STATE while the running image
 *              is ESP_OTA_IMG_PENDING_VERIFY (on trial, as tfw-boot refuses a
 *              session on a swapped 2560); TFW_ERR_UNSUPPORTED with no slot.
 *   OTA_DATA   [offset:4][bytes] in order, as the AVR stager takes them.
 *   OTA_END    every byte arrived, then esp_ota_end, which also runs
 *              ESP-IDF's image check: a bad image fails HERE with
 *              TFW_ERR_CRYPTO, the verify-failure status, where the AVR's
 *              stager would already have refused it -- a stronger refusal, not
 *              a different meaning (docs/ota/api.md).
 *   OTA_STATUS [state:1][received:4] the session's own counters.
 *   OTA_INFO   [slot:1] slot 0 is the running image, slot 1 the other.
 *   OTA_ACTIVATE [mode:1] after OTA_AUTH, ota_activate.c's wire: the ended
 *              image's trailer checked as layer 0 will check it, short of the
 *              ES256 signatures, which are layer 0's (tfw_stage_authorize);
 *              the authorization written to tfw_auth for layer 0 to verify at
 *              the trial boot; then esp_ota_set_boot_partition. Mode 1 resets.
 *   OTA_CONFIRM after OTA_AUTH, on trial only: the confirm request (include/
 *              tfw/boot.h TFW_BOOT_CONFIRM_*: magic, the running image's
 *              measurement prefix, the OTA_AUTH signature, CRC16) written to
 *              tfw_auth at TFW_BOOT_AUTH_CONFIRM_AT (owner q316 b). The
 *              signature is not verified here: the application has no route
 *              to the image key. The trial stays on and its deadline resets;
 *              layer 0 verifies the request at that reset and writes the
 *              otadata entry VALID, or leaves it for ESP-IDF to abort.
 *
 * The floor is layer 0's record in the tfw_floor partition (#52), which this
 * file reads through layer 0's parser (l0_floor.c) and never writes: layer 0
 * raises it at a verified confirm. Where the table has no tfw_floor it is the
 * eFuse secure version, also read only. The trailer's image_version is held
 * against it, and is no further above the record than layer 0 can raise it at
 * one confirm. Under anti-rollback the image's secure version is a second
 * number (ESP_SECURE_VERSION, mk/arch/esp32-targets.mk), held against the
 * eFuse, never above image_version and never past the bits the eFuse has for
 * it (SECURE_VERSION_MAX); where the table has no tfw_floor the
 * two are equal, which that table's bootloader wants. No application code
 * raises the eFuse version (esp_ota_mark_app_valid_cancel_rollback is not
 * called).
 */

#include <string.h>
#include "esp_err.h"
#include "esp_partition.h"
#include "esp_ota_ops.h"
#include "esp_image_format.h"
#include "esp_efuse.h"

#include "tfw/boot.h"
#include "tfw/config.h"
#include "boot_image.h"
#include "core/ota_stage.h"
#include "core/ota_ctl.h"
#include "core/ota_auth.h"
#include "core/ota_trial.h"
#include "core/auth_session.h"
#include "core/suit.h"
#include "core/update_request.h"
#include "caps/sys.h"
#include "crc16.h"
#include "hal_esp32.h"
#include "hal/esp32/l0_floor.h"

#define INFO_FLAG_FELL_BACK 0x01u
#define INFO_FLAG_REFUSED   0x02u
#define INFO_FLAG_TRIAL     0x04u

/* The eFuse field's 16 bits, one for each secure version: ESP_SEC_VER_MAX in
 * mk/arch/esp32-targets.mk, which bounds what the build stamps. */
#define SECURE_VERSION_MAX  16u

/* espsecure.py pads the image it signs to this length and appends a signature
 * block of the same length (docs/esp32-p4/architecture.md, section 2.2). */
#define SIGNATURE_SECTOR    4096u

static uint8_t                state;
static uint32_t               total;
static uint32_t               received;
static esp_ota_handle_t       handle;
static const esp_partition_t *slot;
/* OTA_BEGINs since reset; a successful activate refills them (the
 * peer-binding ADR's decision 1 B). RAM only: no NVS key. */
static uint8_t                begins;
/* The [mode:1] request of the pending activation (m1100 (3)). */
static uint8_t                activated;
/* 1 once this session's OTA_ACTIVATE set its slot to boot. */
static uint8_t                set_boot;

static tfw_status_t from_esp(esp_err_t err)
{
    switch (err) {
    case ESP_ERR_OTA_VALIDATE_FAILED:        return TFW_ERR_CRYPTO;
    case ESP_ERR_OTA_ROLLBACK_INVALID_STATE: return TFW_ERR_BAD_STATE;
    case ESP_ERR_INVALID_SIZE:               return TFW_ERR_RANGE;
    default:                                 return TFW_ERR_INTERNAL;
    }
}

/* A session that ends early gives its handle back: esp_ota_abort frees what
 * esp_ota_begin took. esp_ota_end frees it too, even when it fails, so END
 * never calls this after it. */
static tfw_status_t fail(tfw_status_t st)
{
    if (state == TFW_STAGE_RECEIVING) {
        (void)esp_ota_abort(handle);
    }
    state = TFW_STAGE_FAILED;
    return st;
}

static int in_state(const esp_partition_t *p, esp_ota_img_states_t want)
{
    esp_ota_img_states_t s;

    return p != NULL && esp_ota_get_state_partition(p, &s) == ESP_OK && s == want;
}

/* main.c's, at boot: no session. Any handle a session held is given back. */
void tfw_stage_init(void)
{
    if (state == TFW_STAGE_RECEIVING) {
        (void)esp_ota_abort(handle);
    }
    state    = TFW_STAGE_IDLE;
    total    = 0u;
    received = 0u;
    slot     = NULL;
    begins   = 0u;
    set_boot = 0u;
}

tfw_status_t tfw_stage_cmd_begin(tfw_reader_t *r, tfw_writer_t *w)
{
    uint32_t               len = tfw_read_u32(r);
    const esp_partition_t *next;
    esp_err_t              err;

    (void)w;
    if (in_state(esp_ota_get_running_partition(), ESP_OTA_IMG_PENDING_VERIFY)) {
        return TFW_ERR_BAD_STATE;
    }
    if (tfw_stage_install_pending()) {
        return TFW_ERR_BAD_STATE;   /* esp_ota_begin would erase the activated slot */
    }
    next = esp_ota_get_next_update_partition(NULL);
    if (next == NULL) {
        return TFW_ERR_UNSUPPORTED;
    }
    if (len <= (uint32_t)TFW_BOOT_TRAILER_LEN || len > next->size) {
        return TFW_ERR_RANGE;
    }
    /* The per-boot budget, as the core stager's: refused before
     * esp_ota_begin erases, and the upload under way is left as it was. */
    if (begins >= (uint8_t)TFW_OTA_BEGIN_BUDGET) {
        return TFW_ERR_BAD_STATE;
    }
    begins++;   /* spent by the erase below, whether or not it succeeds */
    if (state == TFW_STAGE_RECEIVING) {
        (void)esp_ota_abort(handle);   /* a new BEGIN starts over */
    }
    state    = TFW_STAGE_IDLE;
    set_boot = 0u;
    total    = len;
    received = 0u;
    slot     = next;
    err = esp_ota_begin(next, OTA_WITH_SEQUENTIAL_WRITES, &handle);
    if (err != ESP_OK) {
        return fail(from_esp(err));
    }
    state = TFW_STAGE_RECEIVING;
    return TFW_OK;
}

tfw_status_t tfw_stage_cmd_data(tfw_reader_t *r, tfw_writer_t *w)
{
    uint32_t       off = tfw_read_u32(r);
    uint8_t        n   = tfw_reader_remaining(r);
    const uint8_t *p   = tfw_read_blob(r, n);
    esp_err_t      err;

    (void)w;
    if (state != TFW_STAGE_RECEIVING) {
        return TFW_ERR_BUSY;
    }
    if (off != received || (uint32_t)n > total - received) {
        return TFW_ERR_RANGE;
    }
    err = esp_ota_write(handle, p, n);
    if (err != ESP_OK) {
        return fail(from_esp(err));
    }
    received += n;
    return TFW_OK;
}

tfw_status_t tfw_stage_cmd_end(tfw_reader_t *r, tfw_writer_t *w)
{
    esp_err_t err;

    (void)r;
    (void)w;
    if (state != TFW_STAGE_RECEIVING) {
        return TFW_ERR_BUSY;
    }
    if (received != total) {
        return fail(TFW_ERR_FRAMING);
    }
    err = esp_ota_end(handle);
    if (err != ESP_OK) {
        state = TFW_STAGE_FAILED;   /* the handle is already freed */
        return from_esp(err);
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

/* The floor in the tfw_floor record, by layer 0's parser (l0_floor.h): 0 where
 * none was ever written, TFW_ERR_CRC where one was lost or a copy cannot be
 * read. With no tfw_floor partition it is the eFuse secure version, and
 * *old_table is 1. */
static tfw_status_t floor_now(uint32_t *floor, uint8_t *old_table)
{
    uint8_t      a[TFW_L0_FLOOR_LEN];
    uint8_t      b[TFW_L0_FLOOR_LEN];
    tfw_status_t st = tfw_esp_part_read(TFW_ESP_PART_FLOOR, 0u, a, sizeof a);

    *old_table = 0u;
    if (st == TFW_ERR_UNSUPPORTED) {
        *old_table = 1u;
        *floor     = esp_efuse_read_secure_version();
        return TFW_OK;
    }
    if (st == TFW_OK) {
        st = tfw_esp_part_read(TFW_ESP_PART_FLOOR, TFW_BOOT_FLOOR_COPY_SPAN, b, sizeof b);
    }
    if (st != TFW_OK) {
        return TFW_ERR_CRC;
    }
    st = tfw_l0_floor_load(a, b, floor);
    if (st == TFW_ERR_NOT_PROVISIONED) {
        st = TFW_OK;   /* both copies erased: floor 0, as layer 0 reads it */
    }
    return st;
}

/* Where the image in the first `len` bytes of p ends, its digest included: 0
 * for an image with no appended digest, which no trailer follows.
 * TFW_ERR_RANGE when ESP-IDF cannot walk the image, or walks it past `len`:
 * what lies there, its digest too, is an earlier upload's. */
static tfw_status_t image_end(const esp_partition_t *p, uint32_t len, uint32_t *image_len)
{
    esp_partition_pos_t  pos = { p->address, p->size };
    esp_image_metadata_t md;

    memset(&md, 0, sizeof md);
    if (esp_image_get_metadata(&pos, &md) != ESP_OK || md.image_len > len) {
        return TFW_ERR_RANGE;
    }
    *image_len = md.image.hash_appended ? md.image_len : 0u;
    return TFW_OK;
}

/* The trailer after the image that ends at image_len (image_end's, so within
 * `len`), in the first `len` bytes of p. TFW_ERR_RANGE when they have no room
 * for one. */
static tfw_status_t read_trailer(const esp_partition_t *p, uint32_t len, uint32_t image_len,
                                 uint8_t raw[TFW_BOOT_TRAILER_LEN])
{
    if (image_len <= TFW_BOOT_MEASURE_LEN || len - image_len < TFW_BOOT_TRAILER_LEN) {
        return TFW_ERR_RANGE;
    }
    return esp_partition_read(p, image_len, raw, TFW_BOOT_TRAILER_LEN) == ESP_OK
               ? TFW_OK : TFW_ERR_INTERNAL;
}

/* What follows the trailer in a sealed image lies in the first `len` bytes of p
 * too: the envelope's u16 length and the envelope, the padding, and the
 * signature sector. TFW_ERR_RANGE when it does not, or when layer 0 would
 * refuse the length (l0_gate.c). image_len is one read_trailer took. */
static tfw_status_t sealed_fits(const esp_partition_t *p, uint32_t len, uint32_t image_len)
{
    const uint32_t at = image_len + TFW_BOOT_TRAILER_LEN;
    uint8_t        raw[2];
    uint32_t       env_len;
    uint32_t       signature;

    if (len - at < sizeof raw) {
        return TFW_ERR_RANGE;
    }
    if (esp_partition_read(p, at, raw, sizeof raw) != ESP_OK) {
        return TFW_ERR_INTERNAL;
    }
    env_len = (uint32_t)raw[0] | ((uint32_t)raw[1] << 8);
    if (env_len == 0u || env_len > TFW_SUIT_ENVELOPE_MAX) {
        return TFW_ERR_RANGE;
    }
    signature = (at + (uint32_t)sizeof raw + env_len + SIGNATURE_SECTOR - 1u)
                / SIGNATURE_SECTOR * SIGNATURE_SECTOR;
    return signature + SIGNATURE_SECTOR <= len ? TFW_OK : TFW_ERR_RANGE;
}

/* The ended image's trailer v1, as layer 0's tfw_l0_gate will read it at the
 * trial boot: just past the digest ESP-IDF appended, bound to this board, at
 * or above the floor, naming the image's span and that digest, with an
 * envelope and the signature sector after it (sealed_fits). So an image layer
 * 0 would refuse on any of these is refused here, with the same status, before
 * anything is written. The parser's length bound is the board profile's
 * geometry, which layer 0 builds with too. esp_image_get_metadata's image_len
 * ends at the appended digest (esp_image_format.c,
 * process_appended_hash_and_sig); esp_image_verify's would reach past the
 * signature. The whole sealed image must lie inside the stream this session
 * uploaded: flash past it holds whatever an earlier session left. Each part's
 * bound comes before its read; a part inside it that cannot be read is
 * TFW_ERR_INTERNAL. */
static tfw_status_t check_staged(void)
{
    esp_app_desc_t       desc;
    tfw_boot_trailer_t   tr;
    uint8_t              raw[TFW_BOOT_TRAILER_LEN];
    uint8_t              hash[TFW_BOOT_MEASURE_LEN];
    uint32_t             image_len = 0u;
    uint32_t             floor = 0u;
    uint32_t             raised;
    uint8_t              old_table = 0u;
    tfw_status_t         st;

    st = image_end(slot, total, &image_len);
    if (st == TFW_OK) {
        st = read_trailer(slot, total, image_len, raw);
    }
    if (st != TFW_OK) {
        return st;
    }
    if (esp_partition_get_sha256(slot, hash) != ESP_OK
        || esp_ota_get_partition_description(slot, &desc) != ESP_OK) {
        return TFW_ERR_INTERNAL;
    }
    st = tfw_boot_trailer_parse(raw, &tr);
    if (st == TFW_OK) {
        st = tfw_boot_binding_permit(&tr, (uint8_t)TFW_BOARD_ID);
    }
    if (st == TFW_OK) {
        st = floor_now(&floor, &old_table);
    }
    if (st == TFW_OK) {
        st = tfw_boot_rollback_permit(tr.image_version, floor);
    }
    /* Layer 0 advances the record by a bounded step at the confirm: a version
     * past it would be a trial no confirm can settle. The old bootloader keeps
     * no record and has no such step. Called for its status alone: the raised
     * value is layer 0's to write. */
    if (st == TFW_OK && !old_table) {
        st = tfw_boot_floor_advance(tr.image_version, floor, &raised);
    }
    if (st != TFW_OK) {
        return st;
    }
    if (tr.image_len != image_len - TFW_BOOT_MEASURE_LEN
        || memcmp(tr.measurement, hash, TFW_BOOT_MEASURE_LEN) != 0) {
        return TFW_ERR_CRYPTO;
    }
    st = sealed_fits(slot, total, image_len);
    if (st != TFW_OK) {
        return st;
    }
#if CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK
    if (desc.secure_version > SECURE_VERSION_MAX) {
        return TFW_ERR_RANGE;
    }
    /* Layer 0's rule for ESP-IDF's number (boot_l0.c): no lower than the eFuse
     * and no higher than the trailer's. The old bootloader boots only an image
     * whose two numbers are equal. */
    if (old_table && desc.secure_version != tr.image_version) {
        return TFW_ERR_PROTECTED_REGION;
    }
    return tfw_l0_secure_version_check(desc.secure_version, tr.image_version);
#else
    (void)desc;
    return TFW_OK;
#endif
}

/* OTA_ACTIVATE's first half: the ended image checked, then OTA_AUTH's
 * signature stored in tfw_auth (include/tfw/boot.h, TFW_BOOT_AUTH_*) for layer
 * 0, which verifies it with the image key at the trial boot. One record, for
 * whichever slot is activated: it names its image's measurement and version,
 * so an earlier activate's record authorizes nothing else. Each activation
 * first erases any confirm request an earlier trial left at
 * TFW_BOOT_AUTH_CONFIRM_AT (a reset between layer 0 marking that trial VALID
 * and clearing the request leaves it), so only an OTA_CONFIRM sent during
 * this trial can confirm it; if the erase fails, nothing is authorized. */
tfw_status_t tfw_stage_authorize(const uint8_t sig[TFW_OTA_AUTH_SIG_LEN], uint8_t mode)
{
    uint8_t      rec[TFW_BOOT_AUTH_LEN];
    uint8_t      blank[TFW_BOOT_CONFIRM_LEN];
    tfw_status_t st;

    if (state != TFW_STAGE_COMPLETE
        || in_state(esp_ota_get_running_partition(), ESP_OTA_IMG_PENDING_VERIFY)) {
        return TFW_ERR_BAD_STATE;
    }
    st = check_staged();
    if (st != TFW_OK) {
        return st;
    }
    memset(blank, 0xFF, sizeof blank);
    st = tfw_esp_part_write(TFW_ESP_PART_AUTH, TFW_BOOT_AUTH_CONFIRM_AT, blank,
                            TFW_BOOT_CONFIRM_LEN);
    if (st != TFW_OK) {
        return st;
    }
    memset(rec, 0, sizeof rec);
    rec[TFW_BOOT_AUTH_O_MAGIC]      = (uint8_t)TFW_BOOT_AUTH_MAGIC;
    rec[TFW_BOOT_AUTH_O_MAGIC + 1u] = (uint8_t)(TFW_BOOT_AUTH_MAGIC >> 8);
    rec[TFW_BOOT_AUTH_O_MAGIC + 2u] = (uint8_t)(TFW_BOOT_AUTH_MAGIC >> 16);
    rec[TFW_BOOT_AUTH_O_MAGIC + 3u] = (uint8_t)(TFW_BOOT_AUTH_MAGIC >> 24);
    rec[TFW_BOOT_AUTH_O_MODE]       = mode;
    memcpy(&rec[TFW_BOOT_AUTH_O_SIG], sig, TFW_OTA_AUTH_SIG_LEN);
    return tfw_esp_part_write(TFW_ESP_PART_AUTH, 0u, rec, TFW_BOOT_AUTH_LEN);
}

/* The second half: ESP-IDF's own activate, which verifies the image again and
 * writes otadata; the next reset boots it once, in PENDING_VERIFY. */
tfw_status_t tfw_stage_activate(void)
{
    if (state != TFW_STAGE_COMPLETE || esp_ota_set_boot_partition(slot) != ESP_OK) {
        return TFW_ERR_BAD_STATE;
    }
    begins = 0u;   /* a successful activate refills the budget */
    set_boot = 1u;
    return TFW_OK;
}

/* RESET's question (#51): this session's OTA_ACTIVATE named its slot in
 * otadata, and no OTA_BEGIN has started over since. otadata alone is not
 * enough: after layer 0 refused a trial it still names the refused slot. */
uint8_t tfw_stage_install_pending(void)
{
    return (uint8_t)(state == TFW_STAGE_COMPLETE && slot != NULL
                     && esp_ota_get_boot_partition() == slot
                     && set_boot != 0u);
}

/* OTA_ACTIVATE [mode:1], src/core/ota_activate.c's wire. That file reads
 * tfw-boot's platform block, which this port has not got: here the trial is
 * the running image's otadata state, which tfw_stage_authorize refuses. */
tfw_status_t tfw_otactl_cmd_activate(tfw_reader_t *r, tfw_writer_t *w)
{
    uint8_t        mode = tfw_read_u8(r);
    const uint8_t *sig;
    uint8_t        pending;
    tfw_status_t   st;

    (void)w;
    if (mode > 1u) {
        return TFW_ERR_RANGE;
    }
    sig = tfw_ota_auth_take();
    pending = tfw_stage_install_pending();
    if (sig == NULL && pending == 0u) {
        return TFW_ERR_AUTH_REQUIRED;
    }
    st = tfw_auth_gate();
    if (st != TFW_OK) {
        return st;
    }
    /* While an activation is pending, the same exchange again, its mode byte
     * unchanged and no OTA_AUTH since (m1117 (1)), is a retry that answers
     * its success and changes nothing; any other is refused. */
    if (pending != 0u) {
        return (sig == NULL && tfw_ota_auth_arrived() == 0u && mode == activated)
                   ? TFW_OK : TFW_ERR_BAD_STATE;
    }
    st = tfw_stage_authorize(sig, mode);
    if (st != TFW_OK) {
        return st;
    }
    if (tfw_stage_activate() != TFW_OK) {
        return TFW_ERR_BAD_STATE;
    }
    activated = mode;
    tfw_ota_auth_settle();
    if (mode == 1u) {
        tfw_sys_reset_soon();
    }
    return TFW_OK;
}

/* The trial is ESP-IDF's: the running image is PENDING_VERIFY until it is
 * confirmed (src/core/ota_trial.c resets at the deadline while it is). */
uint8_t tfw_ota_trial_on(void)
{
    return (uint8_t)in_state(esp_ota_get_running_partition(), ESP_OTA_IMG_PENDING_VERIFY);
}

static tfw_status_t describe(const esp_partition_t *p, uint32_t len, uint32_t *version,
                             uint8_t hash[TFW_BOOT_MEASURE_LEN]);

tfw_status_t tfw_otactl_cmd_confirm(tfw_reader_t *r, tfw_writer_t *w)
{
    const esp_partition_t *run = esp_ota_get_running_partition();
    const uint8_t *signature;
    uint8_t hash[TFW_BOOT_MEASURE_LEN];
    uint8_t rec[TFW_BOOT_CONFIRM_LEN];
    uint32_t version;
    uint16_t crc;
    tfw_status_t st;

    (void)r;
    (void)w;
    signature = tfw_ota_auth_take();
    if (signature == NULL) {
        return TFW_ERR_AUTH_REQUIRED;
    }
    st = tfw_auth_gate();
    if (st != TFW_OK) {
        return st;
    }
    if (run == NULL) {
        return TFW_ERR_INTERNAL;
    }
    if (tfw_ota_trial_on() == 0u) {
        return TFW_ERR_BAD_STATE;
    }
    /* Owner q316 b: the request goes to layer 0, which verifies it with the
     * image key at the next reset and writes the otadata entry VALID. The
     * trial stays on here: the deadline (ota_trial.c) still resets. */
    if (describe(run, run->size, &version, hash) != TFW_OK) {
        return TFW_ERR_INTERNAL;
    }
    memset(rec, 0, sizeof rec);
    rec[0] = TFW_BOOT_CONFIRM_MAGIC;
    memcpy(&rec[TFW_BOOT_CONFIRM_O_MEAS], hash, TFW_BOOT_CONFIRM_O_SIG - TFW_BOOT_CONFIRM_O_MEAS);
    memcpy(&rec[TFW_BOOT_CONFIRM_O_SIG], signature, TFW_BOOT_CONFIRM_O_CRC - TFW_BOOT_CONFIRM_O_SIG);
    crc = tfw_crc16(rec, TFW_BOOT_CONFIRM_O_CRC);
    rec[TFW_BOOT_CONFIRM_O_CRC] = (uint8_t)crc;
    rec[TFW_BOOT_CONFIRM_O_CRC + 1u] = (uint8_t)(crc >> 8);
    return tfw_esp_part_write(TFW_ESP_PART_AUTH, TFW_BOOT_AUTH_CONFIRM_AT, rec, TFW_BOOT_CONFIRM_LEN);
}

/* The image in the first `len` bytes of p: its trailer's image_version, 0 where
 * no trailer follows it in them (layer 0 boots no such image, and no trailer
 * names version 0), and the digest ESP-IDF appended to it, the measurement
 * layer 0 logs. Past `len` a slot still holds what an earlier upload left, so
 * an image that runs on past it is TFW_ERR_INTERNAL. */
static tfw_status_t describe(const esp_partition_t *p, uint32_t len, uint32_t *version,
                             uint8_t hash[TFW_BOOT_MEASURE_LEN])
{
    esp_app_desc_t     desc;
    tfw_boot_trailer_t tr;
    uint8_t            raw[TFW_BOOT_TRAILER_LEN];
    uint32_t           image_len = 0u;
    tfw_status_t       st;

    if (image_end(p, len, &image_len) != TFW_OK ||
        esp_ota_get_partition_description(p, &desc) != ESP_OK ||
        esp_partition_get_sha256(p, hash) != ESP_OK) {
        return TFW_ERR_INTERNAL;
    }
    st = read_trailer(p, len, image_len, raw);
    if (st == TFW_ERR_INTERNAL) {
        return st;
    }
    *version = 0u;
    if (st == TFW_OK && tfw_boot_trailer_parse(raw, &tr) == TFW_OK) {
        *version = tr.image_version;
    }
    return TFW_OK;
}

tfw_status_t tfw_otactl_cmd_info(tfw_reader_t *r, tfw_writer_t *w)
{
    uint8_t                which = tfw_read_u8(r);
    const esp_partition_t *run   = esp_ota_get_running_partition();
    const esp_partition_t *other = esp_ota_get_next_update_partition(NULL);
    uint8_t                hash[TFW_BOOT_MEASURE_LEN];
    uint8_t                flags = 0u;
    uint8_t                st;
    uint32_t               version = 0u;
    uint32_t               floor   = 0u;
    uint8_t                old_table;
    tfw_status_t           fst;

    if (which > 1u) {
        return TFW_ERR_RANGE;
    }
    if (run == NULL) {
        return TFW_ERR_INTERNAL;
    }
    fst = floor_now(&floor, &old_table);
    if (fst != TFW_OK) {
        return fst;
    }
    /* A trial the bootloader rolled back from is ABORTED, and one the app
     * marked is INVALID: either way the other slot fell back. A trial still
     * PENDING_VERIFY while this image runs was refused by layer 0 at its one
     * boot (no activate authorization), so it is a fall-back after a
     * refusal, 0x03, until ESP-IDF marks it ABORTED at the next reset. */
    if (in_state(other, ESP_OTA_IMG_PENDING_VERIFY)) {
        flags |= INFO_FLAG_FELL_BACK | INFO_FLAG_REFUSED;
    } else if (in_state(other, ESP_OTA_IMG_ABORTED) || in_state(other, ESP_OTA_IMG_INVALID)) {
        flags |= INFO_FLAG_FELL_BACK;
    }
    if (in_state(run, ESP_OTA_IMG_PENDING_VERIFY)) {
        flags |= INFO_FLAG_TRIAL;
    }
    memset(hash, 0, sizeof hash);
    if (which == 0u) {
        st = (flags & INFO_FLAG_TRIAL) != 0u ? TFW_BOOT_STATE_TRIAL : TFW_BOOT_STATE_GOOD;
        if (describe(run, run->size, &version, hash) != TFW_OK) {
            return TFW_ERR_INTERNAL;
        }
    } else {
        st = state;
        if (state == TFW_STAGE_COMPLETE && describe(slot, total, &version, hash) != TFW_OK) {
            return TFW_ERR_INTERNAL;
        }
    }
    tfw_write_u8(w, 2u);
    tfw_write_u8(w, 0u);
    tfw_write_u8(w, flags);
    tfw_write_u32(w, floor);
    tfw_write_u8(w, st);
    tfw_write_u32(w, version);
    tfw_write_blob(w, hash, TFW_BOOT_MEASURE_LEN);
    return TFW_OK;
}

/* This image's update path is this file's, not a tfw-boot session (RESET(1)
 * stays refused by update_request_none.c): ESP-IDF's two OTA slots, ota_0 and
 * ota_1 of the board's partitions.csv, A/B. An application relying on an
 * update (TFW_APP_OTA_SINGLE or TFW_APP_OTA_AB) is served. */
#define ESP_OTA_SLOTS 2u
_Static_assert(TFW_OTA_SLOTS <= ESP_OTA_SLOTS,
               "a board profile promises more update slots than ESP-IDF's two");

uint8_t tfw_update_slots(void)
{
    return ESP_OTA_SLOTS;
}
