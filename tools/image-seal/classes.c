/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The signature class record (classes.h). The trailer is parsed by
 * boot/boot_image.c and the envelope by src/core/suit.c, the device's own code.
 */
#include "classes.h"

#include "boot_image.h"
#include "seal.h"
#include "sha256.h"
#include "suit.h"
#include "tfw/config.h"
#include "tfw/crypto.h"

/* HSS/LMS in COSE: RFC 8778, and the SUIT profile of draft-ietf-suit-mti. */
#define COSE_ALG_HSS_LMS (-46)

#define ENTRY(covers, algorithm, class_name) \
    "    {\"covers\": \"" covers "\", \"algorithm\": \"" algorithm "\", \"class\": \"" class_name "\"}"
#define RECORD(entries)  "{\n  \"signatures\": [\n" entries "\n  ]\n}\n"
/* Trailer v1 holds one ES256 signature on every board. */
#define TRAILER          ENTRY("trailer", "ECDSA-SHA256", "classical")

static const char trailer_alone[] = RECORD(TRAILER);
static const char classical[] =
    RECORD(TRAILER ",\n" ENTRY("manifest", "ECDSA-SHA256", "classical"));
static const char hybrid[] =
    RECORD(TRAILER ",\n" ENTRY("manifest", "ECDSA-SHA256+HSS-LMS", "hybrid"));

/* Whether the reader found a second signature in the envelope. */
static int second;

/* The provider entries tfw_suit_read calls. The hash is real, so the manifest
 * digest is checked. The sealer has no key, so a signature the reader found
 * well formed is noted and not verified. */
tfw_status_t tfw_crypto_sha256(const uint8_t *data, uint16_t len, uint8_t out[TFW_SHA256_LEN])
{
    tfw_sha256(data, len, out);
    return TFW_OK;
}

tfw_status_t tfw_crypto_verify_image(const uint8_t digest[TFW_SHA256_LEN],
                                     const uint8_t sig[TFW_SIG_LEN])
{
    (void)digest;
    (void)sig;
    return TFW_OK;
}

tfw_status_t tfw_crypto_verify_image_pq(const uint8_t *tbs, uint16_t tbs_len,
                                        const uint8_t *sig, uint16_t sig_len)
{
    (void)tbs;
    (void)tbs_len;
    (void)sig;
    (void)sig_len;
    second = 1;
    return TFW_OK;
}

static int erased(const uint8_t *p, uint32_t n)
{
    while (n > 0u && *p == 0xFFu) {
        p++;
        n--;
    }
    return n == 0u;
}

tfw_status_t tfw_seal_classes(const uint8_t *stream, uint32_t total, const char **json)
{
    tfw_boot_trailer_t  tr;
    tfw_suit_manifest_t m;
    const uint8_t      *after;
    uint32_t            room;
    uint16_t            env_len;
    tfw_status_t        st;

    if (total <= TFW_BOOT_TRAILER_LEN) {
        return TFW_ERR_RANGE;
    }
    room = total - TFW_BOOT_TRAILER_LEN;
    st   = tfw_boot_trailer_parse(&stream[room], &tr);
    if (st == TFW_OK) st = tfw_boot_binding_permit(&tr, TFW_BOARD_ID);
    if (st != TFW_OK) {
        return st;
    }
    if (tr.image_len > room) {
        return TFW_ERR_RANGE;
    }
    after = &stream[tr.image_len];
    room -= tr.image_len;
    if (erased(after, room)) {
        if (total != tfw_seal_stream_len(tr.image_len, 0u)) {
            return TFW_ERR_RANGE;
        }
        *json = trailer_alone;
        return TFW_OK;
    }

    /* The envelope, where the device's gate reads it: its length first. */
    if (room < 2u) {
        return TFW_ERR_RANGE;
    }
    env_len = (uint16_t)(after[0] | ((uint16_t)after[1] << 8));
    after  += 2u;
    room   -= 2u;
    if (env_len == 0u || env_len > room || !erased(&after[env_len], room - env_len) ||
        total != tfw_seal_stream_len(tr.image_len, env_len)) {
        return TFW_ERR_RANGE;
    }
    second = 0;
    st     = tfw_suit_read(after, env_len, &m);
    if (st != TFW_OK) {
        return st;
    }
    /* The reader accepts the board's algorithm alone, so that is the one the
     * envelope names. */
    if (second && TFW_SUIT_PQ_ALG != COSE_ALG_HSS_LMS) {
        return TFW_ERR_UNSUPPORTED;
    }
    *json = second ? hybrid : classical;
    return TFW_OK;
}
