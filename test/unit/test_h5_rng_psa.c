/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The STM32H5's random words in the Non-secure image TF-M boots
 * (hal_rng_psa.c, #1891): each word is the crypto service's own output, and a
 * service that refuses gives an error and no word, also when it had written
 * part of its answer. The service is a psa_generate_random of this file.
 */
#include <stdint.h>
#include <string.h>

#include "unity.h"

#include "hal_rng.h"
#include "psa/crypto.h"

#define WORD_BEFORE 0x5A5A5A5AuL  /* the caller's word before a read */

static psa_status_t init_status, draw_status;
static unsigned     draws;      /* calls of psa_generate_random */
static size_t       drawn_len;  /* bytes the last call asked for */
static uint8_t      next_byte;  /* the service's next output byte */

psa_status_t psa_crypto_init(void)
{
    return init_status;
}

/* Writes its bytes whatever it answers: a refusal may leave a part behind. */
psa_status_t psa_generate_random(uint8_t *output, size_t output_size)
{
    draws++;
    drawn_len = output_size;
    for (size_t i = 0; i < output_size; i++) {
        output[i] = next_byte++;
    }
    return draw_status;
}

void setUp(void)
{
    init_status = PSA_SUCCESS;
    draw_status = PSA_SUCCESS;
    draws = 0;
    drawn_len = 0;
    next_byte = 1;
}

void tearDown(void)
{
}

/* The word the service writes when its next byte is first. */
static uint32_t word_from(uint8_t first)
{
    uint8_t  b[4];
    uint32_t w;

    for (size_t i = 0; i < sizeof b; i++) {
        b[i] = (uint8_t)(first + i);
    }
    memcpy(&w, b, sizeof w);
    return w;
}

static void test_words_come_from_the_crypto_service(void)
{
    uint32_t w = WORD_BEFORE;

    TEST_ASSERT_EQUAL_INT(0, tfw_h5_rng_init(&tfw_h5_rng));
    TEST_ASSERT_EQUAL_INT(0, tfw_h5_rng_read(&tfw_h5_rng, &w));
    TEST_ASSERT_EQUAL_HEX32(word_from(1), w);
    TEST_ASSERT_EQUAL_UINT(1, draws);
    TEST_ASSERT_EQUAL_UINT(sizeof w, drawn_len);

    /* The second word is a second draw, not the first one kept. */
    TEST_ASSERT_EQUAL_INT(0, tfw_h5_rng_read(&tfw_h5_rng, &w));
    TEST_ASSERT_EQUAL_HEX32(word_from(5), w);
    TEST_ASSERT_EQUAL_UINT(2, draws);
}

static void test_a_refusal_is_an_error_and_never_a_word(void)
{
    static const psa_status_t refusals[] = {
        PSA_ERROR_INSUFFICIENT_ENTROPY,
        PSA_ERROR_COMMUNICATION_FAILURE,
        PSA_ERROR_GENERIC_ERROR,
        1,  /* no PSA Crypto status, and not success either */
    };

    for (size_t i = 0; i < sizeof refusals / sizeof refusals[0]; i++) {
        uint32_t w = WORD_BEFORE;

        draw_status = refusals[i];
        TEST_ASSERT_EQUAL_INT(-1, tfw_h5_rng_read(&tfw_h5_rng, &w));
        TEST_ASSERT_EQUAL_HEX32(WORD_BEFORE, w);
    }

    init_status = PSA_ERROR_COMMUNICATION_FAILURE;
    TEST_ASSERT_EQUAL_INT(-1, tfw_h5_rng_init(&tfw_h5_rng));
}

/* hal_eth_netif.c hands the SoC's RNG to both calls, so it stays declared. */
static void test_the_image_names_no_rng_register(void)
{
    TEST_ASSERT_NULL((const void *)(uintptr_t)tfw_h5_rng.regs);
    TEST_ASSERT_NULL((const void *)(uintptr_t)tfw_h5_rng.rcc_cr);
    TEST_ASSERT_NULL((const void *)(uintptr_t)tfw_h5_rng.rcc_ahb2enr);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_words_come_from_the_crypto_service);
    RUN_TEST(test_a_refusal_is_an_error_and_never_a_word);
    RUN_TEST(test_the_image_names_no_rng_register);
    return UNITY_END();
}
