/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * suit-emit: the build's SUIT manifest emitter (issue #78; emit.h).
 *
 *   suit-emit tbs <image.bin> <seq> <manifest.out> <tbs.out> [<tbs-pq.out>]
 *       the manifest for this board and image, and the bytes go-xkms signs
 *   suit-emit envelope <manifest> <sig.bin> <envelope.out> [<sig-pq.bin>]
 *       the envelope, around go-xkms's 64-byte r||s signature over the TBS
 *   suit-emit class
 *       this board's signature class, `classical` or `hybrid`: the name of the
 *       reader's file, src/core/suit_sig_<class>.c, for mk/suit.mk
 *
 * Built per board: the vendor and class ids are this build's
 * TFW_SUIT_VENDOR_ID and TFW_SUIT_CLASS_ID (include/tfw/config.h and the
 * board's profile), the ids the device's gate compares against.
 *
 * So is the signature class. A hybrid board, whose profile names a
 * TFW_SUIT_PQ_ALG, takes two signatures: tbs writes the second one's bytes to
 * <tbs-pq.out>, envelope takes it from <sig-pq.bin>, and neither runs without
 * its name. A classical board takes one: tbs removes the <tbs-pq.out> an
 * earlier hybrid build left, and envelope refuses a <sig-pq.bin>.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "emit.h"
#include "sha256.h"
#include "suit.h"
#include "tfw/config.h"

/* An ESP32 app slot, up to the 16 MiB of flash its addressing reaches. */
#define IMAGE_MAX (16ul * 1024ul * 1024ul)
#define OUT_MAX   512u

#define HYBRID    (TFW_SUIT_PQ_ALG != 0)
/* The envelope: what a hybrid board's reader takes. A classical board's is
 * held to OUT_MAX here, and to its reader's bound by the sealer. */
#define ENV_MAX   (HYBRID ? TFW_SUIT_ENVELOPE_MAX : OUT_MAX)

static size_t slurp(const char *path, uint8_t *buf, size_t cap)
{
    FILE  *f = fopen(path, "rb");
    size_t n;

    if (!f) {
        fprintf(stderr, "suit-emit: cannot open %s\n", path);
        return 0u;
    }
    n = fread(buf, 1u, cap, f);
    if (!feof(f) && fgetc(f) != EOF) {
        fprintf(stderr, "suit-emit: %s is larger than %zu bytes\n", path, cap);
        n = 0u;
    } else if (n == 0u) {
        fprintf(stderr, "suit-emit: %s is empty\n", path);
    }
    fclose(f);
    return n;
}

static int spill(const char *path, const uint8_t *buf, size_t n)
{
    FILE *f = fopen(path, "wb");

    if (!f || fwrite(buf, 1u, n, f) != n) {
        fprintf(stderr, "suit-emit: cannot write %s\n", path);
        if (f) {
            fclose(f);
        }
        return 1;
    }
    return fclose(f) == 0 ? 0 : 1;
}

static int cmd_tbs(char **argv, const char *pq_path)
{
    static const uint8_t vendor[16]   = TFW_SUIT_VENDOR_ID;
    static const uint8_t class_id[16] = TFW_SUIT_CLASS_ID;
    static const uint8_t unbound[16]  = { 0u };
    static uint8_t       image[IMAGE_MAX];
    uint8_t              digest[32], man[OUT_MAX], tbs[OUT_MAX], tbs_pq[OUT_MAX];
    tfw_sha256_t         ctx;
    char                *end;
    unsigned long        seq = strtoul(argv[3], &end, 0);
    size_t               len = slurp(argv[2], image, sizeof image);
    size_t               off, mn, tn, pn = 0u;

    if (memcmp(class_id, unbound, sizeof unbound) == 0) {
        fprintf(stderr, "suit-emit: this board's profile states no TFW_SUIT_CLASS_ID;\n"
                        "  its gate refuses every manifest, so none is emitted\n");
        return 1;
    }
    if (*argv[3] == '\0' || *end != '\0' || seq == 0ul || seq > 0xFFFFFFFFul) {
        fprintf(stderr, "suit-emit: sequence must be 1..4294967295, the trailer's image_version\n");
        return 1;
    }
    if (HYBRID && pq_path == NULL) {
        fprintf(stderr, "suit-emit: this board's manifest takes two signatures;\n"
                        "  name the file for the second one's bytes, <tbs-pq.out>\n");
        return 1;
    }
    if (len == 0u) {
        return 1;
    }
    tfw_sha256_init(&ctx);
    for (off = 0u; off < len; off += 4096u) {
        size_t k = len - off < 4096u ? len - off : 4096u;
        tfw_sha256_update(&ctx, &image[off], (uint16_t)k);
    }
    tfw_sha256_final(&ctx, digest);

    mn = tfw_suit_emit_manifest(man, sizeof man, digest, (uint32_t)len,
                                (uint32_t)seq, vendor, class_id);
    tn = mn ? tfw_suit_emit_tbs(tbs, sizeof tbs, man, mn) : 0u;
    if (HYBRID && mn != 0u) {
        pn = tfw_suit_emit_tbs_pq(tbs_pq, sizeof tbs_pq, man, mn, TFW_SUIT_PQ_ALG);
    }
    if (tn == 0u || (HYBRID && pn == 0u)) {
        fprintf(stderr, "suit-emit: encoding overflowed\n");
        return 1;
    }
    if (!HYBRID && pq_path != NULL && remove(pq_path) != 0 && errno != ENOENT) {
        fprintf(stderr, "suit-emit: cannot remove %s, which an earlier build left\n", pq_path);
        return 1;
    }
    return spill(argv[4], man, mn) || spill(argv[5], tbs, tn) ||
           (HYBRID && spill(pq_path, tbs_pq, pn));
}

static int cmd_envelope(char **argv, const char *pq_path)
{
    uint8_t man[OUT_MAX], sig[65], pq_sig[TFW_SUIT_PQ_SIG_MAX], env[ENV_MAX];
    size_t  mn = slurp(argv[2], man, sizeof man);
    size_t  sn = slurp(argv[3], sig, sizeof sig);
    size_t  pn, en;

    if (sn != 64u) {
        fprintf(stderr, "suit-emit: %s must be exactly 64 bytes, r||s\n", argv[3]);
        return 1;
    }
    if (mn == 0u) {
        return 1;
    }
    if (HYBRID) {
        if (pq_path == NULL) {
            fprintf(stderr, "suit-emit: this board's manifest takes two signatures;\n"
                            "  name the second, over the .suit-tbs-pq: SUIT_SIG_PQ=<file>\n");
            return 1;
        }
        pn = slurp(pq_path, pq_sig, sizeof pq_sig);
        if (pn == 0u) {
            return 1;
        }
        en = tfw_suit_emit_envelope_hybrid(env, sizeof env, man, mn, sig,
                                           TFW_SUIT_PQ_ALG, pq_sig, pn);
    } else {
        if (pq_path != NULL) {
            fprintf(stderr, "suit-emit: this board's manifest takes one signature;\n"
                            "  leave out SUIT_SIG_PQ, %s\n", pq_path);
            return 1;
        }
        en = tfw_suit_emit_envelope(env, sizeof env, man, mn, sig);
    }
    if (en == 0u) {
        fprintf(stderr, "suit-emit: encoding overflowed\n");
        return 1;
    }
    return spill(argv[4], env, en);
}

int main(int argc, char **argv)
{
    if ((argc == 6 || argc == 7) && strcmp(argv[1], "tbs") == 0) {
        return cmd_tbs(argv, argc == 7 ? argv[6] : NULL);
    }
    if ((argc == 5 || argc == 6) && strcmp(argv[1], "envelope") == 0) {
        return cmd_envelope(argv, argc == 6 ? argv[5] : NULL);
    }
    if (argc == 2 && strcmp(argv[1], "class") == 0) {
        return puts(HYBRID ? "hybrid" : "classical") < 0;
    }
    fprintf(stderr, "usage: suit-emit tbs <image.bin> <seq> <manifest.out> <tbs.out> [<tbs-pq.out>]\n"
                    "       suit-emit envelope <manifest> <sig.bin> <envelope.out> [<sig-pq.bin>]\n"
                    "       suit-emit class\n");
    return 2;
}
