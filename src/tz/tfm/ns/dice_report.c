/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The non-secure application's DICE report (#608 slice 3): see
 * dice_report.h. Host-tested over the real partition (test_tfm_ns_report);
 * built into the NS image by src/tz/tfm/ns/CMakeLists.txt.
 */
#include "dice_report.h"
#include "tfw/tz_s_api.h"

#define EOL "\r\n"

static const char HEX[] = "0123456789abcdef";

/* put_hex writes n bytes of b as lowercase hex, in pieces of a small buffer. */
static void put_hex(tfw_ns_put_fn put, void *ctx, const uint8_t *b, size_t n)
{
    char   buf[65];
    size_t k = 0u;

    for (size_t i = 0u; i < n; i++) {
        buf[k++] = HEX[b[i] >> 4];
        buf[k++] = HEX[b[i] & 0x0Fu];
        if (k == sizeof buf - 1u) {
            buf[k] = '\0';
            put(buf, ctx);
            k = 0u;
        }
    }
    if (k != 0u) {
        buf[k] = '\0';
        put(buf, ctx);
    }
}

static void put_line(tfw_ns_put_fn put, void *ctx, const char *label,
                     const uint8_t *b, size_t n)
{
    put("tfw-ns: dice ", ctx);
    put(label, ctx);
    put(" ", ctx);
    put_hex(put, ctx, b, n);
    put(EOL, ctx);
}

static int fail(tfw_ns_put_fn put, void *ctx, const char *what, tfw_status_t st)
{
    char     num[12];
    size_t   k = sizeof num;
    uint32_t v = (uint32_t)st;

    num[--k] = '\0';
    do {
        num[--k] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v != 0u);
    put("tfw-ns: dice FAIL ", ctx);
    put(what, ctx);
    put(" ", ctx);
    put(&num[k], ctx);
    put(EOL, ctx);
    return -1;
}

int tfw_ns_dice_report(tfw_ns_put_fn put, void *ctx)
{
    static const uint8_t nonce[32] = TFW_NS_DICE_NONCE;
    uint8_t      pub[64];
    uint8_t      page[TFW_NS_DICE_PAGE];
    size_t       got = 0u;
    uint32_t     total = 0u;
    uint32_t     first = 0u;
    uint32_t     off = 0u;
    tfw_status_t st;

    put_line(put, ctx, "nonce", nonce, sizeof nonce);

    st = tfw_s_dice_deviceid_pub(pub);
    if (st != TFW_OK) {
        return fail(put, ctx, "deviceid-pub", st);
    }
    put_line(put, ctx, "deviceid-pub", pub, sizeof pub);

    st = tfw_s_dice_alias_pub(pub);
    if (st != TFW_OK) {
        return fail(put, ctx, "alias-pub", st);
    }
    put_line(put, ctx, "alias-pub", pub, sizeof pub);

    /* The first page gives the total; the line starts only once the
     * certificate is known to fit. A later page that fails ends the line
     * first, so the FAIL is a line of its own. */
    st = tfw_s_dice_alias_cert(nonce, 0u, page, sizeof page, &got, &first);
    if (st != TFW_OK) {
        return fail(put, ctx, "alias-cert", st);
    }
    if (first == 0u || first > TFW_NS_DICE_CERT_MAX || got > first) {
        return fail(put, ctx, "alias-cert-length", TFW_ERR_RANGE);
    }
    put("tfw-ns: dice alias-cert ", ctx);
    for (;;) {
        put_hex(put, ctx, page, got);
        off += (uint32_t)got;
        if (off >= first) {
            break;
        }
        st = tfw_s_dice_alias_cert(nonce, off, page, sizeof page, &got, &total);
        if (st != TFW_OK || total != first || got > first - off) {
            put(EOL, ctx);
            return fail(put, ctx, "alias-cert-page",
                        st != TFW_OK ? st : TFW_ERR_INTERNAL);
        }
    }
    put(EOL, ctx);
    put("tfw-ns: dice ok" EOL, ctx);
    return 0;
}
