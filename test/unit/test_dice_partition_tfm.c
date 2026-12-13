/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The TF-M side of the DICE partition (#608 slice 3) on host:
 * src/tz/tfm/tfw_dice_partition.c over this suite's PSA crypto key
 * derivation, Measured Boot read, psa_read and psa_write
 * (test/unit/tfw_dice_tfm has the headers it compiles against).
 *
 * The init must start the service exactly as tfw_dice_partition_start does
 * over the UDS HKDF derives from the HUK and the locked SHA-256 of Measured
 * Boot slot 3, and leave it stopped on any refusal; the service function must
 * hand the message's type, sizes and vectors to the dispatcher unchanged.
 */
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include "unity.h"
#include "psa/crypto.h"
#include "psa/service.h"
#include "psa_manifest/tfw_dice.h"
#include "tfm_builtin_key_ids.h"
#include "measured_boot_api.h"
#include "tfw/protocol.h"
#include "tz/dice_partition.h"
#include "tz/tfm/tfw_dice_partition.h"

#define MSG_HANDLE ((psa_handle_t)0x1234)

/* What the derivation hands back as the UDS. */
static const uint8_t UDS[32] = {
    0x5a, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
    0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
    0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0xa5,
};

/* ---------------------------------------------------- the crypto stand-in */

static struct {
    int fail_at;          /* 1 setup, 2 key, 3 info, 4 output; 0 none */
    psa_algorithm_t alg;
    psa_key_id_t key;
    psa_key_derivation_step_t key_step;
    psa_key_derivation_step_t info_step;
    uint8_t info[64];
    size_t info_len;
    size_t out_len;
    int aborts;
} s_kdf;

psa_status_t psa_key_derivation_setup(psa_key_derivation_operation_t *op,
                                      psa_algorithm_t alg)
{
    s_kdf.alg = alg;
    if (s_kdf.fail_at == 1) {
        return PSA_ERROR_NOT_PERMITTED;
    }
    op->alg = alg;
    op->live = 1;
    return PSA_SUCCESS;
}

psa_status_t psa_key_derivation_input_key(psa_key_derivation_operation_t *op,
                                          psa_key_derivation_step_t step,
                                          psa_key_id_t key)
{
    (void)op;
    s_kdf.key_step = step;
    s_kdf.key = key;
    return s_kdf.fail_at == 2 ? PSA_ERROR_DOES_NOT_EXIST : PSA_SUCCESS;
}

psa_status_t psa_key_derivation_input_bytes(psa_key_derivation_operation_t *op,
                                            psa_key_derivation_step_t step,
                                            const uint8_t *data,
                                            size_t data_length)
{
    (void)op;
    s_kdf.info_step = step;
    s_kdf.info_len = data_length;
    if (data_length <= sizeof(s_kdf.info)) {
        memcpy(s_kdf.info, data, data_length);
    }
    return s_kdf.fail_at == 3 ? PSA_ERROR_NOT_PERMITTED : PSA_SUCCESS;
}

psa_status_t psa_key_derivation_output_bytes(psa_key_derivation_operation_t *op,
                                             uint8_t *output,
                                             size_t output_length)
{
    (void)op;
    s_kdf.out_len = output_length;
    /* A refusal after a partial write: the partition must not keep it. */
    memcpy(output, UDS, output_length < 32u ? output_length : 32u);
    return s_kdf.fail_at == 4 ? PSA_ERROR_NOT_PERMITTED : PSA_SUCCESS;
}

psa_status_t psa_key_derivation_abort(psa_key_derivation_operation_t *op)
{
    op->live = 0;
    s_kdf.aborts++;
    return PSA_SUCCESS;
}

/* ----------------------------------------------- the Measured Boot stand-in */

static struct {
    psa_status_t status;
    bool locked;
    uint32_t algo;
    uint8_t value[64];
    size_t value_len;
    uint8_t index;
    int reads;
} s_mb;

psa_status_t tfm_measured_boot_read_measurement(
    uint8_t index, uint8_t *signer_id, size_t signer_id_size,
    size_t *signer_id_len, uint8_t *version, size_t version_size,
    size_t *version_len, uint32_t *measurement_algo, uint8_t *sw_type,
    size_t sw_type_size, size_t *sw_type_len, uint8_t *measurement_value,
    size_t measurement_value_size, size_t *measurement_value_len,
    bool *is_locked)
{
    s_mb.index = index;
    s_mb.reads++;
    if (s_mb.status != PSA_SUCCESS) {
        return s_mb.status;
    }
    TEST_ASSERT_TRUE(signer_id_size >= 32u && version_size >= 14u &&
                     sw_type_size >= 20u &&
                     measurement_value_size >= s_mb.value_len);
    memset(signer_id, 0xcc, 32u);
    *signer_id_len = 32u;
    memcpy(version, "1.0.0+0", 7u);
    *version_len = 7u;
    memcpy(sw_type, "NSPE", 4u);
    *sw_type_len = 4u;
    *measurement_algo = s_mb.algo;
    memcpy(measurement_value, s_mb.value, s_mb.value_len);
    *measurement_value_len = s_mb.value_len;
    *is_locked = s_mb.locked;
    return PSA_SUCCESS;
}

/* ------------------------------------------------------ the SPM stand-in */

static struct {
    const void *in[2];
    size_t in_len[2];
    uint8_t out[2][300];
    size_t written[2];
    int writes;
} s_call;

size_t psa_read(psa_handle_t msg_handle, uint32_t invec_idx, void *buffer,
                size_t num_bytes)
{
    size_t n;

    TEST_ASSERT_EQUAL_INT32(MSG_HANDLE, msg_handle);
    TEST_ASSERT_LESS_THAN_UINT32(2u, invec_idx);
    n = s_call.in_len[invec_idx] < num_bytes ? s_call.in_len[invec_idx]
                                              : num_bytes;
    memcpy(buffer, s_call.in[invec_idx], n);
    return n;
}

void psa_write(psa_handle_t msg_handle, uint32_t outvec_idx,
               const void *buffer, size_t num_bytes)
{
    TEST_ASSERT_EQUAL_INT32(MSG_HANDLE, msg_handle);
    TEST_ASSERT_LESS_THAN_UINT32(2u, outvec_idx);
    TEST_ASSERT_TRUE(num_bytes <= sizeof(s_call.out[0]));
    memcpy(s_call.out[outvec_idx], buffer, num_bytes);
    s_call.written[outvec_idx] = num_bytes;
    s_call.writes++;
}

/* ------------------------------------------------------------- helpers */

static void good_slot(void)
{
    size_t i;

    s_mb.status = PSA_SUCCESS;
    s_mb.locked = true;
    s_mb.algo = PSA_ALG_SHA_256;
    for (i = 0u; i < 32u; i++) {
        s_mb.value[i] = (uint8_t)(0x80u + i);
    }
    s_mb.value_len = 32u;
}

/* One call through the service function. */
static psa_status_t sfn(int32_t type, const void *in0, size_t in0_len,
                        const void *in1, size_t in1_len, size_t out0,
                        size_t out1)
{
    psa_msg_t msg;

    memset(&s_call, 0, sizeof(s_call));
    s_call.in[0] = in0;
    s_call.in_len[0] = in0_len;
    s_call.in[1] = in1;
    s_call.in_len[1] = in1_len;
    memset(&msg, 0, sizeof(msg));
    msg.type = type;
    msg.handle = MSG_HANDLE;
    msg.in_size[0] = in0_len;
    msg.in_size[1] = in1_len;
    msg.out_size[0] = out0;
    msg.out_size[1] = out1;
    return tfw_dice_service_sfn(&msg);
}

/* The reference: tfw_dice_partition_start's own answer over the same inputs,
 * read through the dispatcher directly. */
static uint8_t ref_out[300];
static size_t ref_len;

static size_t ref_read(void *ctx, uint32_t vec, void *buf, size_t len)
{
    (void)ctx;
    memcpy(buf, s_call.in[vec], len);
    return len;
}

static void ref_write(void *ctx, uint32_t vec, const void *buf, size_t len)
{
    (void)ctx;
    if (vec == 0u) {
        memcpy(ref_out, buf, len);
        ref_len = len;
    }
}

static tfw_status_t reference(int32_t op, const uint8_t meas[32],
                              const void *in0, size_t in0_len,
                              const void *in1, size_t in1_len)
{
    tfw_dice_msg_t m;

    TEST_ASSERT_EQUAL_INT(TFW_OK,
                          tfw_dice_partition_start(UDS, meas,
                                                   TFW_CRYPTO_SOFTWARE));
    s_call.in[0] = in0;
    s_call.in[1] = in1;
    memset(&m, 0, sizeof(m));
    m.in_size[0] = in0_len;
    m.in_size[1] = in1_len;
    m.out_size[0] = 255u;
    m.out_size[1] = sizeof(uint32_t);
    m.read = ref_read;
    m.write = ref_write;
    ref_len = 0u;
    return tfw_dice_dispatch(op, &m);
}

static void assert_stopped(void)
{
    TEST_ASSERT_EQUAL_INT32(TFW_ERR_NOT_PROVISIONED,
                            sfn(TFW_DICE_OP_DEVICEID_PUB, NULL, 0u, NULL, 0u,
                                64u, 0u));
    TEST_ASSERT_EQUAL_INT(0, s_call.writes);
}

void setUp(void)
{
    memset(&s_kdf, 0, sizeof(s_kdf));
    memset(&s_mb, 0, sizeof(s_mb));
    memset(&s_call, 0, sizeof(s_call));
    good_slot();
}

void tearDown(void) {}

/* ---------------------------------------------------------------- tests */

static void test_uds_is_hkdf_sha256_of_the_huk_under_the_info(void)
{
    uint8_t uds[32];

    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_dice_tfm_uds(uds));
    TEST_ASSERT_EQUAL_HEX32(PSA_ALG_HKDF(PSA_ALG_SHA_256), s_kdf.alg);
    TEST_ASSERT_EQUAL_HEX32(TFM_BUILTIN_KEY_ID_HUK, s_kdf.key);
    TEST_ASSERT_EQUAL_HEX16(PSA_KEY_DERIVATION_INPUT_SECRET, s_kdf.key_step);
    TEST_ASSERT_EQUAL_HEX16(PSA_KEY_DERIVATION_INPUT_INFO, s_kdf.info_step);
    TEST_ASSERT_EQUAL_size_t(strlen("tfw-dice-uds-v1"), s_kdf.info_len);
    TEST_ASSERT_EQUAL_MEMORY("tfw-dice-uds-v1", s_kdf.info, s_kdf.info_len);
    TEST_ASSERT_EQUAL_size_t(32u, s_kdf.out_len);
    TEST_ASSERT_EQUAL_MEMORY(UDS, uds, 32u);
    TEST_ASSERT_EQUAL_INT(1, s_kdf.aborts);
}

static void test_uds_refusal_at_any_step_zeroes_it_and_aborts(void)
{
    static const uint8_t zero[32];
    uint8_t uds[32];
    int step;

    for (step = 1; step <= 4; step++) {
        memset(&s_kdf, 0, sizeof(s_kdf));
        s_kdf.fail_at = step;
        memset(uds, 0xee, sizeof(uds));
        TEST_ASSERT_EQUAL_INT(TFW_ERR_NOT_PROVISIONED, tfw_dice_tfm_uds(uds));
        TEST_ASSERT_EQUAL_MEMORY(zero, uds, 32u);
        TEST_ASSERT_EQUAL_INT(1, s_kdf.aborts);
    }
}

static void test_measurement_is_the_locked_sha256_of_slot_3(void)
{
    uint8_t meas[32];

    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_dice_tfm_measurement(meas));
    TEST_ASSERT_EQUAL_UINT8(3u, s_mb.index);
    TEST_ASSERT_EQUAL_MEMORY(s_mb.value, meas, 32u);
}

static void test_measurement_unlocked_other_hash_or_error_is_refused(void)
{
    uint8_t meas[32];

    s_mb.locked = false;
    TEST_ASSERT_EQUAL_INT(TFW_ERR_NOT_PROVISIONED, tfw_dice_tfm_measurement(meas));
    good_slot();
    s_mb.algo = PSA_ALG_SHA_512;
    s_mb.value_len = 64u;
    TEST_ASSERT_EQUAL_INT(TFW_ERR_NOT_PROVISIONED, tfw_dice_tfm_measurement(meas));
    good_slot();
    s_mb.value_len = 31u;
    TEST_ASSERT_EQUAL_INT(TFW_ERR_NOT_PROVISIONED, tfw_dice_tfm_measurement(meas));
    good_slot();
    s_mb.status = PSA_ERROR_DOES_NOT_EXIST;
    TEST_ASSERT_EQUAL_INT(TFW_ERR_NOT_PROVISIONED, tfw_dice_tfm_measurement(meas));
}

static void test_init_starts_the_service_over_the_uds_and_measurement(void)
{
    uint8_t meas[32];
    int32_t op;

    memcpy(meas, s_mb.value, 32u);
    for (op = TFW_DICE_OP_DEVICEID_PUB; op <= TFW_DICE_OP_ALIAS_PUB; op++) {
        TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, tfw_dice_partition_init());
        TEST_ASSERT_EQUAL_INT32(TFW_OK, sfn(op, NULL, 0u, NULL, 0u, 64u, 0u));
        TEST_ASSERT_EQUAL_size_t(64u, s_call.written[0]);
        TEST_ASSERT_EQUAL_INT(TFW_OK, reference(op, meas, NULL, 0u, NULL, 0u));
        TEST_ASSERT_EQUAL_size_t(64u, ref_len);
        TEST_ASSERT_EQUAL_MEMORY(ref_out, s_call.out[0], 64u);
    }
}

static void test_sfn_hands_the_vectors_through(void)
{
    uint8_t nonce[32];
    uint8_t digest[32];
    uint32_t off = 0u;
    uint8_t meas[32];
    uint8_t cert[300];
    size_t cert_len;
    uint32_t total;

    memset(nonce, 0x4e, sizeof(nonce));
    memset(digest, 0xd1, sizeof(digest));
    memcpy(meas, s_mb.value, 32u);

    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, tfw_dice_partition_init());
    TEST_ASSERT_EQUAL_INT32(TFW_OK, sfn(TFW_DICE_OP_ALIAS_CERT, nonce, 32u,
                                        &off, sizeof(off), 255u, 4u));
    TEST_ASSERT_EQUAL_size_t(4u, s_call.written[1]);
    cert_len = s_call.written[0];
    memcpy(cert, s_call.out[0], cert_len);
    memcpy(&total, s_call.out[1], sizeof(total));
    TEST_ASSERT_TRUE(cert_len > 0u && cert_len <= total);
    TEST_ASSERT_EQUAL_INT(TFW_OK, reference(TFW_DICE_OP_ALIAS_CERT, meas, nonce,
                                            32u, &off, sizeof(off)));
    TEST_ASSERT_EQUAL_size_t(cert_len, ref_len);
    TEST_ASSERT_EQUAL_MEMORY(ref_out, cert, cert_len);

    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, tfw_dice_partition_init());
    TEST_ASSERT_EQUAL_INT32(TFW_OK, sfn(TFW_DICE_OP_ALIAS_SIGN, digest, 32u,
                                        NULL, 0u, 64u, 0u));
    TEST_ASSERT_EQUAL_size_t(64u, s_call.written[0]);

    /* A wrong size, a short out-vector and an unknown type reach the
     * dispatcher as they are and write nothing. */
    TEST_ASSERT_EQUAL_INT32(TFW_ERR_BAD_ARGC, sfn(TFW_DICE_OP_ALIAS_SIGN,
                                                  digest, 31u, NULL, 0u, 64u, 0u));
    TEST_ASSERT_EQUAL_INT(0, s_call.writes);
    TEST_ASSERT_EQUAL_INT32(TFW_ERR_RANGE, sfn(TFW_DICE_OP_ALIAS_PUB, NULL, 0u,
                                               NULL, 0u, 63u, 0u));
    TEST_ASSERT_EQUAL_INT(0, s_call.writes);
    TEST_ASSERT_EQUAL_INT32(TFW_ERR_UNKNOWN_CMD, sfn(99, NULL, 0u, NULL, 0u,
                                                     64u, 0u));
    TEST_ASSERT_EQUAL_INT(0, s_call.writes);
}

static void test_init_refusals_leave_the_service_stopped_and_boot(void)
{
    int step;

    for (step = 1; step <= 4; step++) {
        TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, tfw_dice_partition_init());
        memset(&s_kdf, 0, sizeof(s_kdf));
        s_kdf.fail_at = step;
        TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, tfw_dice_partition_init());
        assert_stopped();
    }
    memset(&s_kdf, 0, sizeof(s_kdf));
    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, tfw_dice_partition_init());
    s_mb.locked = false;
    TEST_ASSERT_EQUAL_INT32(PSA_SUCCESS, tfw_dice_partition_init());
    assert_stopped();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_uds_is_hkdf_sha256_of_the_huk_under_the_info);
    RUN_TEST(test_uds_refusal_at_any_step_zeroes_it_and_aborts);
    RUN_TEST(test_measurement_is_the_locked_sha256_of_slot_3);
    RUN_TEST(test_measurement_unlocked_other_hash_or_error_is_refused);
    RUN_TEST(test_init_starts_the_service_over_the_uds_and_measurement);
    RUN_TEST(test_sfn_hands_the_vectors_through);
    RUN_TEST(test_init_refusals_leave_the_service_stopped_and_boot);
    return UNITY_END();
}
