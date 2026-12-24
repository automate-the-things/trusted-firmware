/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * micro-ecc's AVR assembly against known answers, on the 2560 under simavr
 * (#55 slice 3; make uecc-avr-vectors-run, harness
 * test/integration/simavr/uecc_vectors_harness.c). Test-only: never linked
 * into an image.
 *
 * The application builds micro-ecc at level 2 on the 2560 (mk/firmware.mk
 * FW_UECC_OPT), where asm_avr.inc's add, subtract, clear, set and right shift
 * replace upstream's C. This program is built with the same flags and -flto,
 * and includes uECC.c so its static vli calls are reached exactly as the
 * library reaches them. It checks the add and subtract on carry and borrow out
 * of the top byte and on values next to p and n, with the result aliasing an
 * operand, then the RFC 6979 A.2.5 P-256 key and its SHA-256 "sample"
 * signature through src/crypto/deviceid_p256.c. Without patches/0004 the
 * assembly wrote memory the compiler did not know it wrote, and the signature
 * came out wrong.
 *
 * On AVR each check writes its number to GPIOR0 before it runs; the first
 * that fails writes 0xFE and stops, and 0xFF ends a run where every check
 * passed. Built for the host, the same known answers run through the host's
 * micro-ecc, the reference the vectors were taken against.
 */

#include <stdint.h>
#include <string.h>
#include "uECC.c"
#include "sha256.h"
#include "deviceid_p256.h"

#ifdef __AVR__
/* GPIOR0, at the data address mk/boot.mk passes (TFW_BENCH_MARK_ADDR). */
#define BENCH_MARK (*(volatile uint8_t *)(TFW_BENCH_MARK_ADDR))
#define CHECK(n) (BENCH_MARK = (uint8_t)(n))
#else
#include <stdio.h>
#include <stdlib.h>
static int check_at;
#define CHECK(n) (check_at = (n))
#endif

static void expect(int cond)
{
    if (!cond) {
#ifdef __AVR__
        BENCH_MARK = 0xFEu;
        for (;;) {
        }
#else
        printf("uecc-avr-vectors (host): check %d FAILED\n", check_at);
        exit(1);
#endif
    }
}

/* RFC 6979 A.2.5: the P-256 key, its public point and the SHA-256 signature
 * over "sample", every value big-endian. */
static const uint8_t rfc_d[32] = {
    0xC9, 0xAF, 0xA9, 0xD8, 0x45, 0xBA, 0x75, 0x16, 0x6B, 0x5C, 0x21, 0x57, 0x67, 0xB1, 0xD6, 0x93,
    0x4E, 0x50, 0xC3, 0xDB, 0x36, 0xE8, 0x9B, 0x12, 0x7B, 0x8A, 0x62, 0x2B, 0x12, 0x0F, 0x67, 0x21,
};
static const uint8_t rfc_pub[64] = {
    0x60, 0xFE, 0xD4, 0xBA, 0x25, 0x5A, 0x9D, 0x31, 0xC9, 0x61, 0xEB, 0x74, 0xC6, 0x35, 0x6D, 0x68,
    0xC0, 0x49, 0xB8, 0x92, 0x3B, 0x61, 0xFA, 0x6C, 0xE6, 0x69, 0x62, 0x2E, 0x60, 0xF2, 0x9F, 0xB6,
    0x79, 0x03, 0xFE, 0x10, 0x08, 0xB8, 0xBC, 0x99, 0xA4, 0x1A, 0xE9, 0xE9, 0x56, 0x28, 0xBC, 0x64,
    0xF2, 0xF1, 0xB2, 0x0C, 0x2D, 0x7E, 0x9F, 0x51, 0x77, 0xA3, 0xC2, 0x94, 0xD4, 0x46, 0x22, 0x99,
};
static const uint8_t rfc_sig[64] = {
    0xEF, 0xD4, 0x8B, 0x2A, 0xAC, 0xB6, 0xA8, 0xFD, 0x11, 0x40, 0xDD, 0x9C, 0xD4, 0x5E, 0x81, 0xD6,
    0x9D, 0x2C, 0x87, 0x7B, 0x56, 0xAA, 0xF9, 0x91, 0xC3, 0x4D, 0x0E, 0xA8, 0x4E, 0xAF, 0x37, 0x16,
    0xF7, 0xCB, 0x1C, 0x94, 0x2D, 0x65, 0x7C, 0x41, 0xD4, 0x36, 0xC7, 0xA1, 0xB6, 0xE2, 0x9F, 0x65,
    0xF3, 0xE9, 0x00, 0xDB, 0xB9, 0xAF, 0xF4, 0x06, 0x4D, 0xC4, 0xAB, 0x2F, 0x84, 0x3A, 0xCD, 0xA8,
};
static const uint8_t sample[6] = {'s', 'a', 'm', 'p', 'l', 'e'};

#if uECC_WORD_SIZE == 1
/* Whether a 256-bit value, least significant byte first (micro-ecc's native
 * order when a word is one byte), is `low` then 31 bytes of `rest`. */
static int vli_is(const uECC_word_t *v, uint8_t low, uint8_t rest)
{
    uint8_t i;
    uint8_t diff = (uint8_t)(v[0] ^ low);

    for (i = 1u; i < 32u; i++) {
        diff |= (uint8_t)(v[i] ^ rest);
    }
    return diff == 0u;
}

/* Add and subtract on the edges: carry and borrow out of the top byte, and
 * p and n minus one, each with the result in an operand's place. */
static void vli_vectors(void)
{
    const struct uECC_Curve_t *c = uECC_secp256r1();
    uECC_word_t a[32];
    uECC_word_t b[32];
    uECC_word_t one[32];
    uECC_word_t carry;

    uECC_vli_clear(one, 32);
    one[0] = 1u;

    CHECK(1);   /* (2^256 - 1) + 1 = 0, carry 1 */
    memset(a, 0xFF, sizeof a);
    carry = uECC_vli_add(a, a, one, 32);
    expect(carry == 1u && vli_is(a, 0x00, 0x00));

    CHECK(2);   /* 0 - 1 = 2^256 - 1, borrow 1 */
    uECC_vli_clear(a, 32);
    carry = uECC_vli_sub(a, a, one, 32);
    expect(carry == 1u && vli_is(a, 0xFF, 0xFF));

    CHECK(3);   /* (2^255 - 1) + (2^255 - 1) = 2^256 - 2, no carry */
    memset(a, 0xFF, sizeof a);
    a[31] = 0x7Fu;
    uECC_vli_set(b, a, 32);
    carry = uECC_vli_add(b, a, b, 32);
    expect(carry == 0u && vli_is(b, 0xFE, 0xFF));

    CHECK(4);   /* (p - 1) + 1 = 0 mod p */
    uECC_vli_sub(a, c->p, one, 32);
    uECC_vli_modAdd(a, a, one, c->p, 32);
    expect(vli_is(a, 0x00, 0x00));

    CHECK(5);   /* 0 - 1 = p - 1 mod p */
    uECC_vli_clear(a, 32);
    uECC_vli_modSub(a, a, one, c->p, 32);
    uECC_vli_sub(b, c->p, one, 32);
    expect(uECC_vli_cmp_unsafe(a, b, 32) == 0);

    CHECK(6);   /* (n - 1) + (n - 1) = n - 2 mod n, past 2^256 on the way */
    uECC_vli_sub(a, c->n, one, 32);
    uECC_vli_modAdd(a, a, a, c->n, 32);
    uECC_vli_sub(b, c->n, one, 32);
    uECC_vli_sub(b, b, one, 32);
    expect(uECC_vli_cmp_unsafe(a, b, 32) == 0);

    CHECK(7);   /* n is odd: n >> 1, doubled, with its low bit added back, is n */
    uECC_vli_set(a, c->n, 32);
    uECC_vli_rshift1(a, 32);
    carry = uECC_vli_add(a, a, a, 32);
    uECC_vli_add(a, a, one, 32);
    expect(carry == 0u && uECC_vli_cmp_unsafe(a, c->n, 32) == 0);
}
#endif

/* RFC 6979 A.2.5 through the soft root's own calls. */
static void rfc6979_vectors(void)
{
    uint8_t pub[64];
    uint8_t digest[32];
    uint8_t sig[64];

    CHECK(8);   /* d.G */
    expect(uECC_compute_public_key(rfc_d, pub, uECC_secp256r1()) == 1);
    expect(memcmp(pub, rfc_pub, sizeof pub) == 0);

    CHECK(9);   /* the deterministic signature, byte for byte */
    tfw_sha256(sample, sizeof sample, digest);
    expect(tfw_p256_sign_rfc6979(rfc_d, digest, sig) == 1);
    expect(memcmp(sig, rfc_sig, sizeof sig) == 0);

    CHECK(10);  /* and it verifies */
    expect(uECC_verify(rfc_pub, digest, sizeof digest, sig, uECC_secp256r1()) == 1);
}

int main(void)
{
#if uECC_WORD_SIZE == 1
    vli_vectors();
#endif
    rfc6979_vectors();
#ifdef __AVR__
    BENCH_MARK = 0xFFu;
    for (;;) {
    }
#else
    printf("uecc-avr-vectors (host): ok\n");
    return 0;
#endif
}
