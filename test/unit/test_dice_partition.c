/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The DICE partition's PSA service (#608 slice 4) on host, through the PSA
 * service fake (test/mock/psa/service.h).
 */
#include <stddef.h>
#include <string.h>
#include "unity.h"
#include "psa/service.h"
#include "tfw/dice_psa.h"
#include "tfw/protocol.h"
#include "../../src/tz/dice_core.h"

void setUp(void) { psa_fake_service_reset(); }
void tearDown(void) {}

/* ---- the shared header ------------------------------------------------------ */

/* The header the non-secure client includes holds plain numbers; they are the
 * core's sizes. */
void test_header_sizes_are_the_cores(void)
{
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_KEY_LEN, TFW_DICE_PSA_DEVICEID_PUB_OUT0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_KEY_LEN, TFW_DICE_PSA_ALIAS_PUB_OUT0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_DIGEST_LEN, TFW_DICE_PSA_ALIAS_SIGN_IN0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_SIG_LEN, TFW_DICE_PSA_ALIAS_SIGN_OUT0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_NONCE_LEN, TFW_DICE_PSA_ALIAS_CERT_IN0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_PAGE_MAX, TFW_DICE_PSA_PAGE_MAX);
    TEST_ASSERT_EQUAL_UINT(TFW_ATTEST_NONCE_LEN, TFW_DICE_PSA_ATTEST_IN0);
    TEST_ASSERT_EQUAL_UINT(TFW_ATTEST_LEN, TFW_DICE_PSA_ATTEST_OUT0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_NONCE_LEN, TFW_DICE_PSA_CSR_IN0);
    TEST_ASSERT_EQUAL_UINT(TFW_DICE_SIG_LEN, TFW_DICE_PSA_CSR_OUT0);
}

/* ---- the fake itself -------------------------------------------------------- */

void test_fake_hands_over_one_message_and_records_writes_and_reply(void)
{
    static const uint8_t in0[3] = { 1u, 2u, 3u };
    psa_fake_msg_t m;
    psa_msg_t      msg;
    uint8_t        buf[8];
    const uint8_t *w;
    size_t         len;
    psa_status_t   st;

    memset(&m, 0, sizeof m);
    m.type        = 7;
    m.in[0]       = in0;
    m.in_size[0]  = sizeof in0;
    m.out_size[1] = 4u;
    psa_fake_post(&m);

    TEST_ASSERT_EQUAL_INT(PSA_SUCCESS, psa_get(1u, &msg));
    TEST_ASSERT_EQUAL_INT(7, msg.type);
    TEST_ASSERT_EQUAL_UINT(3u, msg.in_size[0]);
    TEST_ASSERT_EQUAL_UINT(4u, msg.out_size[1]);
    TEST_ASSERT_EQUAL_UINT(2u, psa_read(msg.handle, 0u, buf, 2u));
    TEST_ASSERT_EQUAL_UINT(1u, psa_read(msg.handle, 0u, buf + 2, 8u));
    TEST_ASSERT_EQUAL_MEMORY(in0, buf, 3u);
    psa_write(msg.handle, 1u, in0, 3u);
    psa_reply(msg.handle, PSA_ERROR_NOT_SUPPORTED);

    w = psa_fake_written(1u, &len);
    TEST_ASSERT_EQUAL_UINT(3u, len);
    TEST_ASSERT_EQUAL_MEMORY(in0, w, 3u);
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_replies(&st));
    TEST_ASSERT_EQUAL_INT(PSA_ERROR_NOT_SUPPORTED, st);
    TEST_ASSERT_EQUAL_UINT(0u, psa_fake_violations());
}

void test_fake_counts_what_tfm_would_panic_on(void)
{
    psa_fake_msg_t m;
    psa_msg_t      msg;
    uint8_t        buf[8] = { 0 };

    TEST_ASSERT_EQUAL_INT(PSA_ERROR_DOES_NOT_EXIST, psa_get(1u, &msg));
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_violations());

    memset(&m, 0, sizeof m);
    m.out_size[0] = 2u;
    psa_fake_post(&m);
    TEST_ASSERT_EQUAL_INT(PSA_SUCCESS, psa_get(1u, &msg));
    psa_write(msg.handle, 0u, buf, 3u);          /* past the vector */
    psa_write(msg.handle, PSA_MAX_IOVEC, buf, 1u); /* no such vector */
    psa_reply(msg.handle, PSA_SUCCESS);
    psa_reply(msg.handle, PSA_SUCCESS);          /* a second reply */
    TEST_ASSERT_EQUAL_UINT(3u, psa_fake_violations());
    TEST_ASSERT_EQUAL_UINT(1u, psa_fake_replies(&(psa_status_t){ 0 }));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_header_sizes_are_the_cores);
    RUN_TEST(test_fake_hands_over_one_message_and_records_writes_and_reply);
    RUN_TEST(test_fake_counts_what_tfm_would_panic_on);
    return UNITY_END();
}
