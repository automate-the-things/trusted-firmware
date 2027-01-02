/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The crypto provider over the i.MX 95 EdgeLock Enclave (src/crypto/ele),
 * run against the model enclave behind the register model's ELE MU.
 *
 * The board's TFW_IMX95_ELE_MU_BASE stays zero: the test reaches the
 * model's MU through tfw_ele_provider_init_on(), the seam in
 * ele_provider.h. A wrapper around the model enclave records each request
 * and can fail one chosen command, so the fail-closed paths are reached
 * without changing the model. The image key slot and the NVM window that
 * holds the platform block are this file's.
 */
#include <string.h>

#include "unity.h"

#include "imx95_ele_model.h"
#include "imx95_model.h"
#include "ele_mu.h"
#include "uECC.h"

#include "tfw/boot.h"
#include "tfw/crypto.h"
#include "tfw/hal.h"
#include "tfw/protocol.h"
#include "tfw/status.h"
#include "tfw/types.h"

#include "boot_platform.h"
#include "verify/p256_key.h"
#include "../../src/crypto/ele/ele_provider.h"

#define MU 0x60200000u
#define LOG_MAX 64u
#define GEN_MAX 4u

/* In place of p256_key_slot.c: the slot is const, as p256_key.h declares it,
 * and its bytes are this file's, so each test installs the key it needs. */
static uint8_t slot[64];
extern const uint8_t tfw_boot_p256_key[64] __attribute__((alias("slot")));

static struct tfw_imx95_model *m;

static uint8_t  fail_cmd;            /* 0 = none: command to answer with failure */
static uint8_t  log_cmd[LOG_MAX];    /* command of each request, in order */
static uint32_t log_n;
static uint32_t gen_req[GEN_MAX][12]; /* each key generate, as sent */
static uint32_t gen_count;
static uint8_t  msg[300];            /* a message hmac hands the enclave */
static uint8_t  block[TFW_BOOT_EE_BLOCK_LEN]; /* the platform block */
static tfw_status_t nvm_status;      /* what the NVM window answers */
static uint8_t  late_cmd;            /* the command whose status word is late */
static uint32_t late_after;          /* by the bound and these reads */

/* Copies the block whatever it answers: a caller that ignores the status
 * reads a block that parses. */
tfw_status_t tfw_hal_nvm_read(uint16_t addr, uint8_t *buf, uint8_t len)
{
    TEST_ASSERT_EQUAL_UINT16(TFW_BOOT_EE_BASE, addr);
    TEST_ASSERT_EQUAL_UINT8(sizeof block, len);
    memcpy(buf, block, len);
    return nvm_status;
}

static uint8_t cmd_of(uint32_t hdr)
{
    return (uint8_t)((hdr >> 16) & 0xFFu);
}

static void enclave(struct tfw_imx95_model *mm)
{
    uint8_t cmd = cmd_of(mm->ele.req[0]);

    if (log_n < LOG_MAX) {
        log_cmd[log_n] = cmd;
    }
    log_n++;
    if (cmd == TFW_ELE_KEY_GENERATE) {
        if (gen_count < GEN_MAX) {
            memcpy(gen_req[gen_count], mm->ele.req, sizeof gen_req[0]);
        }
        gen_count++;
    }
    tfw_imx95_ele_model_answer(mm);
    if (fail_cmd != 0u && cmd == fail_cmd && mm->ele.rsp_len > 1u) {
        mm->ele.rsp[1] = TFW_ELE_STATUS_FAIL;
    }
    if (late_cmd != 0u && cmd == late_cmd) {
        late_cmd           = 0u;   /* once */
        mm->ele.late_word  = 1u;
        mm->ele.late_reads = TFW_IMX95_ELE_POLLS + late_after;
    }
}

static uint32_t count_cmd(uint8_t cmd)
{
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < log_n && i < LOG_MAX; i++) {
        if (log_cmd[i] == cmd) {
            n++;
        }
    }
    return n;
}

static void digest_of(const char *s, uint8_t out[TFW_SHA256_LEN])
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sha256((const uint8_t *)s,
                                                (uint16_t)strlen(s), out));
}

void setUp(void)
{
    struct tfw_ele_provider_dma *d = tfw_ele_provider_dma();

    /* Forget any provider state left by the last test; sends nothing. */
    tfw_ele_init();
    (void)tfw_ele_provider_init_on(0u);

    tfw_imx95_model_reset();
    tfw_imx95_ele_model_reset();
    m = tfw_imx95_model_get();
    m->ele.mu_base = MU;
    m->ele.par     = 0x00000408u;   /* 8 transmit registers, 4 receive */
    m->ele.enclave = enclave;
    TEST_ASSERT_EQUAL_INT(0, tfw_imx95_ele_model_map(tfw_ele_provider_addr(d),
                                                     d, sizeof(*d)));
    TEST_ASSERT_EQUAL_INT(0, tfw_imx95_ele_model_map(tfw_ele_provider_addr(msg),
                                                     msg, sizeof msg));
    memset(msg, 0, sizeof msg);
    fail_cmd = 0u;
    late_cmd = 0u;
    memset(log_cmd, 0, sizeof log_cmd);
    log_n = 0u;
    memset(gen_req, 0xFF, sizeof gen_req);
    gen_count = 0u;
    memset(slot, 0xFF, sizeof slot);
    memset(block, 0xFF, sizeof block);
    nvm_status = TFW_OK;
}

void tearDown(void)
{
}

static void up(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_ele_provider_init_on(MU));
}

/* What CAPS reads while the enclave is not up. */
static void reports_no_tier(void)
{
    TEST_ASSERT_EQUAL(TFW_CRYPTO_NONE, tfw_crypto_tier());
    TEST_ASSERT_EQUAL_HEX16(0u, tfw_crypto_algorithms());
}

/* Write a platform block whose pin is the hash of `key`. */
static void pin(const uint8_t key[64])
{
    tfw_boot_platform_t p;

    memset(&p, 0, sizeof p);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sha256(key, 64u, p.pubkey_hash));
    tfw_boot_platform_serialise(&p, block);
}

/* A key pair that is not the enclave's, derived from `name`, and its
 * signature over `digest`. */
static void sign_as(const char *name, const uint8_t digest[32], uint8_t pub[64],
                    uint8_t sig[64])
{
    uint8_t priv[32];

    digest_of(name, priv);
    TEST_ASSERT_EQUAL_INT(1, uECC_compute_public_key(priv, pub, uECC_secp256r1()));
    TEST_ASSERT_EQUAL_INT(1, uECC_sign(priv, digest, 32u, sig, uECC_secp256r1()));
}

/* The provider up, the slot and the pin holding one image key, and that key's
 * signature over `digest`. */
static void image_signed(uint8_t digest[32], uint8_t sig[64])
{
    up();
    digest_of("image", digest);
    sign_as("image key", digest, slot, sig);
    pin(slot);
}

void test_init_refuses_a_zero_base_and_sends_nothing(void)
{
    uint8_t pub[64];

    /* TFW_IMX95_ELE_MU_BASE stays zero until slice 4 fills it from IMX95SRM:
     * init refuses on it. */
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_crypto_init());
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_ele_provider_init_on(0u));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(0u, m->ele.requests);
    TEST_ASSERT_EQUAL_UINT32(0u, log_n);
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_imx95_ele_model_get()->answered);
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_crypto_pubkey(pub));
    reports_no_tier();
}

void test_sign_verifies_under_the_provider_pubkey(void)
{
    uint8_t digest[32], sig[64], pub[64];
    uint8_t alg = 0u;

    up();
    /* Up already: init again sends nothing. */
    uint32_t before = log_n;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_init());
    TEST_ASSERT_EQUAL_UINT32(before, log_n);

    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_pubkey(pub));
    TEST_ASSERT_EQUAL_MEMORY(tfw_imx95_ele_model_get()->pub, pub, sizeof pub);
    digest_of("trusted firmware", digest);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sign(digest, sig, &alg));
    TEST_ASSERT_EQUAL_UINT8(TFW_ALG_ECDSA_P256_SHA256, alg);
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_SIGN_GENERATE));
    TEST_ASSERT_EQUAL_INT(1, uECC_verify(pub, digest, sizeof digest, sig,
                                         uECC_secp256r1()));
}

void test_changed_message_does_not_verify(void)
{
    uint8_t digest[32], other[32], sig[64], pub[64];
    uint8_t alg = 0u;

    up();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_pubkey(pub));
    digest_of("trusted firmware", digest);
    digest_of("trusted firmwarf", other);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sign(digest, sig, &alg));
    TEST_ASSERT_EQUAL_INT(0, uECC_verify(pub, other, sizeof other, sig,
                                         uECC_secp256r1()));
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO,
                      tfw_crypto_verify_operator(other, sig, pub));
}

void test_verify_operator_accepts_good_refuses_bad(void)
{
    uint8_t digest[32], sig[64], pub[64], bad[64];
    uint8_t alg = 0u;

    up();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_pubkey(pub));
    digest_of("operator request", digest);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sign(digest, sig, &alg));

    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_verify_operator(digest, sig, pub));
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_SIGN_VERIFY));
    /* The key travels in the call: the enclave saw this key. */
    TEST_ASSERT_EQUAL_MEMORY(pub, tfw_ele_provider_dma()->peer, sizeof pub);

    memcpy(bad, sig, sizeof bad);
    bad[10] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_operator(digest, bad, pub));
    TEST_ASSERT_EQUAL_UINT32(2u, count_cmd(TFW_ELE_SIGN_VERIFY));
}

void test_random_comes_from_the_enclave(void)
{
    uint8_t a[32], b[32], zero[32];

    memset(zero, 0, sizeof zero);
    up();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_random(a, sizeof a));
    TEST_ASSERT_EQUAL_UINT32(32u, tfw_imx95_ele_model_get()->random_bytes);
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_GET_RANDOM));
    TEST_ASSERT_TRUE(memcmp(a, zero, sizeof a) != 0);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_random(b, sizeof b));
    TEST_ASSERT_EQUAL_UINT32(64u, tfw_imx95_ele_model_get()->random_bytes);
    TEST_ASSERT_TRUE(memcmp(a, b, sizeof a) != 0);
}

void test_algorithms_is_es256_only(void)
{
    up();
    TEST_ASSERT_EQUAL_HEX16(TFW_ALGBIT_ECDSA_P256_SHA256, tfw_crypto_algorithms());
}

void test_counter_is_unsupported(void)
{
    uint32_t ctr = 0u;

    up();
    uint32_t before = log_n;
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_crypto_counter(0u, &ctr));
    TEST_ASSERT_EQUAL_UINT32(before, log_n);
}

/* The model's HMAC-SHA256 against RFC 4231 test cases 1 and 2. */
static void model_hmac_holds(void)
{
    static const uint8_t tc1[32] = {
        0xb0, 0x34, 0x4c, 0x61, 0xd8, 0xdb, 0x38, 0x53, 0x5c, 0xa8, 0xaf, 0xce, 0xaf, 0x0b, 0xf1, 0x2b,
        0x88, 0x1d, 0xc2, 0x00, 0xc9, 0x83, 0x3d, 0xa7, 0x26, 0xe9, 0x37, 0x6c, 0x2e, 0x32, 0xcf, 0xf7,
    };
    static const uint8_t tc2[32] = {
        0x5b, 0xdc, 0xc1, 0x46, 0xbf, 0x60, 0x75, 0x4e, 0x6a, 0x04, 0x24, 0x26, 0x08, 0x95, 0x75, 0xc7,
        0x5a, 0x00, 0x3f, 0x08, 0x9d, 0x27, 0x39, 0x83, 0x9d, 0xec, 0x58, 0xb9, 0x64, 0xec, 0x38, 0x43,
    };
    uint8_t key[20], out[32];

    memset(key, 0x0b, sizeof key);
    tfw_imx95_ele_model_hmac(key, sizeof key, (const uint8_t *)"Hi There", 8u, out);
    TEST_ASSERT_EQUAL_MEMORY(tc1, out, sizeof out);
    tfw_imx95_ele_model_hmac((const uint8_t *)"Jefe", 4u,
                             (const uint8_t *)"what do ya want for nothing?", 28u, out);
    TEST_ASSERT_EQUAL_MEMORY(tc2, out, sizeof out);
}

void test_hmac_is_hmac_sha256_under_the_enclave_key(void)
{
    static const uint16_t lens[] = { 0u, 1u, 32u, 64u, sizeof msg };
    uint8_t want[32], out[32];
    uint32_t i;

    model_hmac_holds();
    up();
    for (i = 0u; i < sizeof msg; i++) {
        msg[i] = (uint8_t)i;
    }
    for (i = 0u; i < sizeof lens / sizeof lens[0]; i++) {
        tfw_imx95_ele_model_hmac(tfw_imx95_ele_model_get()->mac_key, 32u, msg, lens[i], want);
        memset(out, 0xA5, sizeof out);
        TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_hmac(0u, msg, lens[i], out));
        TEST_ASSERT_EQUAL_MEMORY(want, out, sizeof out);
        TEST_ASSERT_EQUAL_UINT32(i + 1u, count_cmd(TFW_ELE_MAC_ONE_GO));
        TEST_ASSERT_EACH_EQUAL_UINT8(0u, tfw_ele_provider_dma()->mac, 32u);
    }
    /* No message is an empty one; a missing message with a length is not. */
    tfw_imx95_ele_model_hmac(tfw_imx95_ele_model_get()->mac_key, 32u, msg, 0u, want);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_hmac(0u, NULL, 0u, out));
    TEST_ASSERT_EQUAL_MEMORY(want, out, sizeof out);
    uint32_t before = log_n;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_hmac(0u, NULL, 1u, out));
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, out, sizeof out);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_hmac(0u, msg, 1u, NULL));
    TEST_ASSERT_EQUAL_UINT32(before, log_n);
}

void test_hmac_refuses_another_slot(void)
{
    static const uint8_t others[] = { 1u, 2u, 0x80u, 0xFFu };
    uint8_t out[32];

    up();
    uint32_t before = log_n;
    for (uint32_t i = 0u; i < sizeof others; i++) {
        memset(out, 0xA5, sizeof out);
        TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_crypto_hmac(others[i], msg, 32u, out));
        TEST_ASSERT_EACH_EQUAL_UINT8(0u, out, sizeof out);
    }
    TEST_ASSERT_EQUAL_UINT32(before, log_n);
}

void test_hmac_key_is_never_exported(void)
{
    const struct tfw_imx95_ele_model *e = tfw_imx95_ele_model_get();
    const uint8_t *dma = (const uint8_t *)tfw_ele_provider_dma();
    uint8_t out[32];

    up();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_hmac(0u, msg, 32u, out));
    /* The request: it signs messages and nothing else, and names no buffer. */
    TEST_ASSERT_EQUAL_UINT32(2u, gen_count);
    TEST_ASSERT_EQUAL_HEX32(0x01001100u, gen_req[1][4]);   /* 256 bits, HMAC */
    TEST_ASSERT_EQUAL_HEX32(1u << 10, gen_req[1][6]);
    TEST_ASSERT_EQUAL_HEX32(0x03800009u, gen_req[1][7]);
    TEST_ASSERT_EQUAL_HEX32(0u, gen_req[1][3] & 0xFFFFu);
    TEST_ASSERT_EQUAL_HEX32(0u, gen_req[1][10]);
    /* The one export is the signing key's, and no buffer holds the HMAC key. */
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_PUB_KEY_EXPORT));
    TEST_ASSERT_NOT_EQUAL(e->key_id, e->mac_key_id);
    TEST_ASSERT_EQUAL_MEMORY(e->pub, tfw_ele_provider_dma()->key, sizeof e->pub);
    for (uint32_t i = 0u; i + 32u <= sizeof(struct tfw_ele_provider_dma); i++) {
        TEST_ASSERT_TRUE(memcmp(&dma[i], e->mac_key, 32u) != 0);
    }
}

void test_verify_image_accepts_the_pinned_key(void)
{
    uint8_t digest[32], sig[64];

    image_signed(digest, sig);
    uint32_t before = log_n;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_verify_image(digest, sig));
    /* One message, the verify, under the slot's key. */
    TEST_ASSERT_EQUAL_UINT32(before + 1u, log_n);
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_SIGN_VERIFY));
    TEST_ASSERT_EQUAL_MEMORY(slot, tfw_ele_provider_dma()->peer, 64u);
}

void test_verify_image_refuses_a_changed_digest(void)
{
    uint8_t digest[32], sig[64];

    image_signed(digest, sig);
    digest[0] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));
    /* The enclave's verdict, not a refusal before it was asked. */
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_SIGN_VERIFY));
}

void test_verify_image_refuses_a_key_that_is_not_the_pin(void)
{
    uint8_t digest[32], sig[64];

    /* The signature is good under the slot's key; the pin names another. */
    image_signed(digest, sig);
    sign_as("another key", digest, slot, sig);
    uint32_t before = log_n;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));
    TEST_ASSERT_EQUAL_UINT32(before, log_n);
}

void test_verify_image_refuses_an_erased_key_or_block(void)
{
    uint8_t digest[32], sig[64], key[64];

    image_signed(digest, sig);
    memcpy(key, slot, sizeof key);
    uint32_t before = log_n;

    /* An erased slot, under a pin that names it. */
    memset(slot, 0xFF, sizeof slot);
    pin(slot);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));

    memcpy(slot, key, sizeof key);
    memset(block, 0xFF, sizeof block);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));

    /* The right pin in a block whose CRC does not hold. */
    pin(key);
    block[TFW_BOOT_EE_O_CRC] ^= 0x01u;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));

    pin(key);
    nvm_status = TFW_ERR_RANGE;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));

    TEST_ASSERT_EQUAL_UINT32(before, log_n);
    nvm_status = TFW_OK;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_verify_image(digest, sig));
}

void test_verify_image_fails_closed_on_an_enclave_error(void)
{
    uint8_t digest[32], sig[64];

    image_signed(digest, sig);
    fail_cmd = TFW_ELE_SIGN_VERIFY;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_SIGN_VERIFY));

    /* The enclave not up: refused, with no key loaded and nothing sent. */
    fail_cmd = 0u;
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_ele_provider_init_on(0u));
    uint32_t before = log_n;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));
    TEST_ASSERT_EQUAL_UINT32(before, log_n);
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, tfw_ele_provider_dma()->peer,
                                 sizeof tfw_ele_provider_dma()->peer);
}

void test_enclave_error_fails_closed(void)
{
    uint8_t digest[32], sig[64], pub[64], rnd[16], mac[32], zero[64];
    uint8_t alg = 0u;

    memset(zero, 0, sizeof zero);
    digest_of("fail closed", digest);

    /* A failed key generate leaves the provider down. */
    fail_cmd = TFW_ELE_KEY_GENERATE;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_ele_provider_init_on(MU));
    reports_no_tier();
    TEST_ASSERT_EQUAL(TFW_ERR_NOT_PROVISIONED, tfw_crypto_pubkey(pub));
    memset(sig, 0xA5, sizeof sig);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_sign(digest, sig, &alg));
    TEST_ASSERT_EQUAL_MEMORY(zero, sig, sizeof sig);
    memset(mac, 0xA5, sizeof mac);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_hmac(0u, msg, 32u, mac));
    TEST_ASSERT_EQUAL_MEMORY(zero, mac, sizeof mac);

    /* No MAC service, no provider. A failure after it is open closes it. */
    fail_cmd = TFW_ELE_MAC_OPEN;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_ele_provider_init_on(MU));
    reports_no_tier();
    tfw_imx95_ele_model_reset();
    TEST_ASSERT_EQUAL_INT(0, tfw_imx95_ele_model_map(tfw_ele_provider_addr(tfw_ele_provider_dma()),
                                                     tfw_ele_provider_dma(),
                                                     sizeof *tfw_ele_provider_dma()));
    fail_cmd = TFW_ELE_PUB_KEY_EXPORT;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_ele_provider_init_on(MU));
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_MAC_CLOSE));
    TEST_ASSERT_EQUAL_HEX32(0u, tfw_imx95_ele_model_get()->mac);
    TEST_ASSERT_EQUAL_HEX32(0u, tfw_imx95_ele_model_get()->session);

    /* Up, then each enclave call that fails gives an error and no data. */
    fail_cmd = 0u;
    up();
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_pubkey(pub));

    fail_cmd = TFW_ELE_SIGN_GENERATE;
    memset(sig, 0xA5, sizeof sig);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_sign(digest, sig, &alg));
    TEST_ASSERT_EQUAL_MEMORY(zero, sig, sizeof sig);

    fail_cmd = TFW_ELE_GET_RANDOM;
    memset(rnd, 0xA5, sizeof rnd);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_random(rnd, sizeof rnd));
    TEST_ASSERT_EQUAL_MEMORY(zero, rnd, sizeof rnd);
    /* No byte the enclave wrote before failing stays in the DMA buffer. */
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, tfw_ele_provider_dma()->rnd,
                                 sizeof tfw_ele_provider_dma()->rnd);

    fail_cmd = TFW_ELE_MAC_ONE_GO;
    memset(mac, 0xA5, sizeof mac);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_hmac(0u, tfw_ele_provider_dma()->digest, 32u, mac));
    TEST_ASSERT_EQUAL_MEMORY(zero, mac, sizeof mac);
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, tfw_ele_provider_dma()->mac,
                                 sizeof tfw_ele_provider_dma()->mac);

    fail_cmd = 0u;
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sign(digest, sig, &alg));
    fail_cmd = TFW_ELE_SIGN_VERIFY;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_operator(digest, sig, pub));
}

void test_no_persistent_key_is_requested(void)
{
    up();
    TEST_ASSERT_EQUAL_UINT32(2u, gen_count);
    TEST_ASSERT_EQUAL_UINT32(TFW_ELE_LIFETIME_VOLATILE, gen_req[0][5]);
    TEST_ASSERT_EQUAL_UINT32(TFW_ELE_LIFETIME_VOLATILE, gen_req[1][5]);
    TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_PUB_KEY_EXPORT));
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_imx95_ele_model_get()->refused);
}

void test_tier_is_soc_enclave(void)
{
    TEST_ASSERT_EQUAL(5, TFW_CRYPTO_SOC_ENCLAVE);
    up();
    TEST_ASSERT_EQUAL(TFW_CRYPTO_SOC_ENCLAVE, tfw_crypto_tier());
}

/* The MAC may go where the message is: the enclave reads the message before
 * anything is written there, and a refusal leaves zeros. */
void test_hmac_out_may_be_the_message(void)
{
    uint8_t want[32];
    uint32_t i;

    up();
    for (i = 0u; i < sizeof msg; i++) {
        msg[i] = (uint8_t)(i + 1u);
    }
    tfw_imx95_ele_model_hmac(tfw_imx95_ele_model_get()->mac_key, 32u, msg, 64u, want);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_hmac(0u, msg, 64u, msg));
    TEST_ASSERT_EQUAL_MEMORY(want, msg, sizeof want);

    memset(msg, 0xA5, sizeof msg);
    fail_cmd = TFW_ELE_MAC_ONE_GO;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_hmac(0u, msg, 64u, msg));
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, msg, 32u);
    TEST_ASSERT_EACH_EQUAL_UINT8(0xA5u, &msg[32], 32u);
}

void test_hmac_clears_out_on_every_refusal(void)
{
    uint8_t out[32];

    memset(out, 0xA5, sizeof out);   /* not up */
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_hmac(0u, msg, 32u, out));
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, out, sizeof out);
    up();
    memset(out, 0xA5, sizeof out);
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, tfw_crypto_hmac(1u, msg, 32u, out));
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, out, sizeof out);
    memset(out, 0xA5, sizeof out);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_hmac(0u, NULL, 32u, out));
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, out, sizeof out);
    m = tfw_imx95_model_get();
    m->ele.late_reads = 0xFFFFFFFFu;
    memset(out, 0xA5, sizeof out);   /* sent, no answer */
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_hmac(0u, msg, 32u, out));
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, out, sizeof out);
    memset(out, 0xA5, sizeof out);   /* not sent, an answer owed */
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_hmac(0u, msg, 32u, out));
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_imx95_model_get()->ele.early);
}

/* The next request's answer comes `after` reads past the call that asks. */
static void answer_late(uint32_t after)
{
    m = tfw_imx95_model_get();
    m->ele.late_word  = 0u;
    m->ele.late_reads = TFW_IMX95_ELE_POLLS + after;
}

static void sent_nothing_early(void)
{
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(0u, m->ele.early);
    TEST_ASSERT_EQUAL_UINT32(0u, m->ele.out_of_turn);
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_imx95_ele_model_get()->refused);
}

void test_a_late_result_is_not_a_later_calls(void)
{
    static const uint32_t after[] = { 0u, 5u };   /* before the next call, during it */
    const struct tfw_ele_provider_dma *d = tfw_ele_provider_dma();
    uint8_t want[32], out[32], one[32], two[32], sig[64], pub[64];
    uint32_t i;

    for (i = 0u; i < sizeof after / sizeof after[0]; i++) {
        setUp();
        up();
        TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_pubkey(pub));

        memset(msg, 0x11, 32u);
        memset(&msg[32], 0x22, 32u);
        tfw_imx95_ele_model_hmac(tfw_imx95_ele_model_get()->mac_key, 32u, &msg[32], 32u, want);
        answer_late(after[i]);
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_hmac(0u, msg, 32u, out));
        TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_hmac(0u, &msg[32], 32u, out));
        TEST_ASSERT_EQUAL_MEMORY(want, out, sizeof out);
        sent_nothing_early();

        digest_of("one", one);
        digest_of("two", two);
        answer_late(after[i]);
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_sign(one, sig, NULL));
        TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sign(two, sig, NULL));
        TEST_ASSERT_EQUAL_INT(1, uECC_verify(pub, two, 32u, sig, uECC_secp256r1()));
        sent_nothing_early();

        /* a verdict: the late one holds, the next one does not */
        answer_late(after[i]);
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_operator(two, sig, pub));
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_operator(one, sig, pub));
        TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_verify_operator(two, sig, pub));
        sent_nothing_early();

        /* what the enclave wrote late is wiped once its reply is taken */
        answer_late(after[i]);
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_hmac(0u, msg, 32u, out));
        TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_random(out, sizeof out));
        TEST_ASSERT_EACH_EQUAL_UINT8(0u, d->mac, sizeof d->mac);
        answer_late(after[i]);
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_random(one, sizeof one));
        TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_hmac(0u, &msg[32], 32u, out));
        TEST_ASSERT_EQUAL_MEMORY(want, out, sizeof out);
        TEST_ASSERT_EACH_EQUAL_UINT8(0u, d->rnd, sizeof d->rnd);
        sent_nothing_early();
    }
}

/* While its reply is owed the enclave may read the request's buffers, so no
 * call changes them. */
void test_no_buffer_is_reused_while_a_reply_is_owed(void)
{
    struct tfw_ele_provider_dma *d = tfw_ele_provider_dma();
    static struct tfw_ele_provider_dma held;
    uint8_t digest[32], other[32], sig[64], bad[64], out[32];
    uint32_t requests;

    image_signed(digest, sig);
    digest_of("other", other);
    memset(bad, 0x5A, sizeof bad);
    m = tfw_imx95_model_get();
    m->ele.late_reads = 0xFFFFFFFFu;
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(digest, sig));
    TEST_ASSERT_EQUAL_MEMORY(digest, d->digest, sizeof digest);
    memset(d->rnd, 0x3C, sizeof d->rnd);   /* as the enclave would, late */
    memset(d->mac, 0x3C, sizeof d->mac);
    held     = *d;
    requests = tfw_imx95_model_get()->ele.requests;

    memset(slot, 0x77, sizeof slot);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_image(other, bad));
    TEST_ASSERT_EQUAL_MEMORY(&held, d, sizeof held);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_verify_operator(other, bad, bad));
    TEST_ASSERT_EQUAL_MEMORY(&held, d, sizeof held);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_sign(other, bad, NULL));
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, bad, sizeof bad);
    TEST_ASSERT_EQUAL_MEMORY(&held, d, sizeof held);
    memset(out, 0xA5, sizeof out);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_random(out, sizeof out));
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, out, sizeof out);
    TEST_ASSERT_EQUAL_MEMORY(&held, d, sizeof held);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_crypto_hmac(0u, msg, 32u, out));
    TEST_ASSERT_EQUAL_MEMORY(&held, d, sizeof held);
    TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_ele_provider_init_on(MU));
    TEST_ASSERT_EQUAL_MEMORY(&held, d, sizeof held);
    reports_no_tier();
    sent_nothing_early();
    TEST_ASSERT_EQUAL_UINT32(requests, m->ele.requests);

    /* The reply comes and the enclave has no session: the provider comes up. */
    tfw_imx95_ele_model_reset();
    TEST_ASSERT_EQUAL_INT(0, tfw_imx95_ele_model_map(tfw_ele_provider_addr(d), d, sizeof *d));
    m->ele.late_reads = 1u;
    up();
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, d->mac, sizeof d->mac);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_random(out, sizeof out));
}

/* A bring-up whose last answer is late takes it before it closes what it
 * opened, so every close is sent and the next bring-up finds no session. */
void test_init_after_a_timeout_takes_the_owed_reply(void)
{
    static const uint32_t after[] = { 0u, 50u };
    uint8_t digest[32], sig[64], pub[64];
    uint32_t i;

    for (i = 0u; i < sizeof after / sizeof after[0]; i++) {
        setUp();
        late_cmd   = TFW_ELE_PUB_KEY_EXPORT;
        late_after = after[i];
        TEST_ASSERT_EQUAL(TFW_ERR_CRYPTO, tfw_ele_provider_init_on(MU));
        reports_no_tier();
        TEST_ASSERT_EQUAL_UINT32(1u, count_cmd(TFW_ELE_MAC_CLOSE));
        TEST_ASSERT_EQUAL_HEX32(0u, tfw_imx95_ele_model_get()->session);
        sent_nothing_early();
        up();
        TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_pubkey(pub));
        digest_of("again", digest);
        TEST_ASSERT_EQUAL(TFW_OK, tfw_crypto_sign(digest, sig, NULL));
        TEST_ASSERT_EQUAL_INT(1, uECC_verify(pub, digest, 32u, sig, uECC_secp256r1()));
        sent_nothing_early();
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_refuses_a_zero_base_and_sends_nothing);
    RUN_TEST(test_sign_verifies_under_the_provider_pubkey);
    RUN_TEST(test_changed_message_does_not_verify);
    RUN_TEST(test_verify_operator_accepts_good_refuses_bad);
    RUN_TEST(test_random_comes_from_the_enclave);
    RUN_TEST(test_algorithms_is_es256_only);
    RUN_TEST(test_counter_is_unsupported);
    RUN_TEST(test_hmac_is_hmac_sha256_under_the_enclave_key);
    RUN_TEST(test_hmac_refuses_another_slot);
    RUN_TEST(test_hmac_key_is_never_exported);
    RUN_TEST(test_verify_image_accepts_the_pinned_key);
    RUN_TEST(test_verify_image_refuses_a_changed_digest);
    RUN_TEST(test_verify_image_refuses_a_key_that_is_not_the_pin);
    RUN_TEST(test_verify_image_refuses_an_erased_key_or_block);
    RUN_TEST(test_verify_image_fails_closed_on_an_enclave_error);
    RUN_TEST(test_enclave_error_fails_closed);
    RUN_TEST(test_no_persistent_key_is_requested);
    RUN_TEST(test_tier_is_soc_enclave);
    RUN_TEST(test_hmac_out_may_be_the_message);
    RUN_TEST(test_hmac_clears_out_on_every_refusal);
    RUN_TEST(test_a_late_result_is_not_a_later_calls);
    RUN_TEST(test_no_buffer_is_reused_while_a_reply_is_owed);
    RUN_TEST(test_init_after_a_timeout_takes_the_owed_reply);
    return UNITY_END();
}
