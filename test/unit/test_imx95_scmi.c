/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The SCMI messages the i.MX 95 M7 sends its System Manager
 * (src/hal/cortex-m/imx95/scmi.c), against literals written out from Arm
 * DEN0056E (sections 4.1 to 4.8, cited in scmi.h): the message header's fields (message_id 7:0, message_type 9:8,
 * protocol_id 17:10, token 27:18), the protocol and message identifiers, each
 * command's parameter words and the status codes. None is computed from the
 * code under test.
 *
 * And the console's clock request (console_pins.c) as the System Manager's
 * side of the board's channel sees it, over the register model's MU and shared
 * memory. The board's ids are the published ones: trusted-imx95,
 * system-manager/m7-scmi.txt at 0eb77123 (agent 0, clock 146
 * DEV_SM_CLK_LPUART7, logical machine 2, power domain 17 DEV_SM_PD_M7).
 */
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "imx95_model.h"
#include "console_pins.h"
#include "scmi.h"
#include "tfw/config.h"

static uint32_t asked;            /* the requests the platform saw */
static uint32_t request[2][5];    /* each one's length, header and three words */
static uint32_t answer_status[2]; /* the status each gets */
static uint32_t answer_version;   /* PROTOCOL_VERSION's answer */
static uint32_t answer_len;       /* PROTOCOL_VERSION's answer, header included */

/* CRC-32 (IEEE 802.3) bit by bit: the channel's check=crc32, written here
 * and not taken from scmi_mu.c. */
static uint32_t crc32_words(const uint32_t *w, uint32_t bytes)
{
    uint32_t crc = 0xFFFFFFFFu;
    uint32_t i, b;

    for (i = 0u; i < bytes; i++) {
        crc ^= (w[i / 4u] >> (8u * (i % 4u))) & 0xFFu;
        for (b = 0u; b < 8u; b++) {
            crc = (crc >> 1) ^ ((crc & 1u) != 0u ? 0xEDB88320u : 0u);
        }
    }
    return ~crc;
}

/* The System Manager: PROTOCOL_VERSION first, then whatever follows it. */
static void platform(struct tfw_imx95_model *mm)
{
    uint32_t k = asked < 2u ? asked : 1u;
    uint32_t i;

    for (i = 0u; i < 5u; i++) {
        request[k][i] = mm->scmi.shm[5u + i];
    }
    asked++;
    mm->scmi.shm[7] = answer_status[k];
    mm->scmi.shm[8] = answer_version;
    mm->scmi.shm[5] = k == 0u ? answer_len : 8u;
    mm->scmi.shm[3] = crc32_words(&mm->scmi.shm[6], mm->scmi.shm[5]);
    mm->scmi.shm[1] = 0x1u;                       /* free */
}

void setUp(void)
{
    struct tfw_imx95_model *m;

    tfw_imx95_model_reset();
    m = tfw_imx95_model_get();
    m->scmi.mu_base   = 0x44610000u;   /* MU5_MUA, agent 0's channel */
    m->scmi.shm_base  = 0x44611000u;   /* its doorbell 0 area */
    m->scmi.shm_words = 32u;
    m->scmi.shm[1]    = 0x1u;
    m->scmi.platform  = platform;
    asked = 0u;
    memset(request, 0, sizeof request);
    answer_status[0] = answer_status[1] = 0u;
    answer_version = 0x00030000u;
    answer_len     = 12u;
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_imx95_model_get()->unmodelled);
}

static struct tfw_scmi_msg cmd, rsp;

static void rsp_of(uint32_t header, const uint8_t *payload, uint32_t len)
{
    memset(&rsp, 0, sizeof rsp);
    rsp.header = header;
    rsp.len    = len;
    memcpy(rsp.payload, payload, len);
}

static void test_the_header_places_each_field(void)
{
    /* protocol 0x10, message 0x00, command, token 0 */
    TEST_ASSERT_EQUAL_HEX32(0x00004000u, tfw_scmi_header(0x10u, 0x00u, 0u, 0u));
    /* protocol 0x14, message 0x07, delayed response, token 0x155 */
    TEST_ASSERT_EQUAL_HEX32(0x05545207u, tfw_scmi_header(0x14u, 0x07u, 2u, 0x155u));
    /* every field at its widest: bits 31 to 28 stay zero */
    TEST_ASSERT_EQUAL_HEX32(0x0FFFFFFFu, tfw_scmi_header(0xFFu, 0xFFu, 3u, 0x3FFu));
    /* a token past ten bits wraps; it never reaches the reserved bits */
    TEST_ASSERT_EQUAL_HEX32(0x00004000u, tfw_scmi_header(0x10u, 0x00u, 0u, 0x400u));
}

static void test_the_header_splits_into_its_fields(void)
{
    TEST_ASSERT_EQUAL_UINT32(0x07u, TFW_SCMI_HDR_MSG_ID(0x05545207u));
    TEST_ASSERT_EQUAL_UINT32(2u, TFW_SCMI_HDR_TYPE(0x05545207u));
    TEST_ASSERT_EQUAL_UINT32(0x14u, TFW_SCMI_HDR_PROTO(0x05545207u));
    TEST_ASSERT_EQUAL_UINT32(0x155u, TFW_SCMI_HDR_TOKEN(0x05545207u));
}

static void test_a_message_type_or_protocol_past_its_width_stays_in_its_field(void)
{
    /* message 0x107 keeps 0x07: bit 8 is message_type's */
    TEST_ASSERT_EQUAL_HEX32(0x00004007u, tfw_scmi_header(0x10u, 0x107u, 0u, 0u));
    /* type 5 keeps 1: bit 10 is protocol_id's */
    TEST_ASSERT_EQUAL_HEX32(0x00004100u, tfw_scmi_header(0x10u, 0x00u, 5u, 0u));
    /* protocol 0x110 keeps 0x10: bit 18 is the token's */
    TEST_ASSERT_EQUAL_HEX32(0x00004000u, tfw_scmi_header(0x110u, 0x00u, 0u, 0u));
}

static void test_a_word_the_length_cuts_short_is_short(void)
{
    static const uint8_t p[8] = { 0, 0, 0, 0, 0x11, 0x22, 0x33, 0x44 };
    uint32_t v = 0x5A5A5A5Au;

    rsp_of(0x00004000u, p, 8u);
    rsp.len = 7u;   /* word 1 has three of its four bytes; byte 7 is still in the buffer */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_SHORT, tfw_scmi_word(&rsp, 1u, &v));
    TEST_ASSERT_EQUAL_HEX32(0x5A5A5A5Au, v);
    rsp.len = 8u;
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_SUCCESS, tfw_scmi_word(&rsp, 1u, &v));
    TEST_ASSERT_EQUAL_HEX32(0x44332211u, v);
}

static void test_the_identifiers_are_the_specifications(void)
{
    TEST_ASSERT_EQUAL_HEX32(0x10u, TFW_SCMI_PROTO_BASE);
    TEST_ASSERT_EQUAL_HEX32(0x11u, TFW_SCMI_PROTO_POWER);
    TEST_ASSERT_EQUAL_HEX32(0x14u, TFW_SCMI_PROTO_CLOCK);
    TEST_ASSERT_EQUAL_HEX32(0x16u, TFW_SCMI_PROTO_RESET);
    TEST_ASSERT_EQUAL_HEX32(0x0u, TFW_SCMI_PROTOCOL_VERSION);
    TEST_ASSERT_EQUAL_HEX32(0x1u, TFW_SCMI_PROTOCOL_ATTRIBUTES);
    TEST_ASSERT_EQUAL_HEX32(0x4u, TFW_SCMI_POWER_STATE_SET);
    TEST_ASSERT_EQUAL_HEX32(0x6u, TFW_SCMI_CLOCK_RATE_GET);
    TEST_ASSERT_EQUAL_HEX32(0x7u, TFW_SCMI_CLOCK_CONFIG_SET);
    TEST_ASSERT_EQUAL_HEX32(0x4u, TFW_SCMI_RESET);
}

static void test_base_protocol_version_has_no_parameters(void)
{
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 1u);
    TEST_ASSERT_EQUAL_HEX32(0x00044000u, cmd.header);
    TEST_ASSERT_EQUAL_UINT32(0u, cmd.len);
}

static void test_base_protocol_attributes_has_no_parameters(void)
{
    tfw_scmi_protocol_attributes(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    TEST_ASSERT_EQUAL_HEX32(0x00004001u, cmd.header);
    TEST_ASSERT_EQUAL_UINT32(0u, cmd.len);
}

static void test_clock_config_set_v3_carries_extended_config_val(void)
{
    static const uint8_t want[12] = {
        0x2A, 0x00, 0x00, 0x00,   /* clock_id 42 */
        0x01, 0x00, 0x00, 0x00,   /* attributes: state 1, enabled */
        0x00, 0x00, 0x00, 0x00,   /* extended_config_val */
    };

    tfw_scmi_clock_config_set(&cmd, 5u, 0x00030000u, 42u, 1u);
    TEST_ASSERT_EQUAL_HEX32(0x00145007u, cmd.header);
    TEST_ASSERT_EQUAL_UINT32(12u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 12);
}

static void test_clock_config_set_before_v3_is_two_words(void)
{
    static const uint8_t want[8] = {
        0x04, 0x03, 0x02, 0x01,   /* clock_id 0x01020304 */
        0x00, 0x00, 0x00, 0x00,   /* attributes: disabled */
    };

    tfw_scmi_clock_config_set(&cmd, 5u, 0x00020000u, 0x01020304u, 0u);
    TEST_ASSERT_EQUAL_UINT32(8u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 8);
}

static void test_clock_rate_get_is_the_clock_id(void)
{
    static const uint8_t want[4] = { 0x2A, 0x00, 0x00, 0x00 };

    tfw_scmi_clock_rate_get(&cmd, 0x3FFu, 42u);
    TEST_ASSERT_EQUAL_HEX32(0x0FFC5006u, cmd.header);
    TEST_ASSERT_EQUAL_UINT32(4u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 4);
}

static void test_power_state_set_is_flags_domain_state(void)
{
    static const uint8_t want[12] = {
        0x00, 0x00, 0x00, 0x00,   /* flags: synchronous */
        0x07, 0x00, 0x00, 0x00,   /* domain_id 7 */
        0x00, 0x00, 0x00, 0x40,   /* power_state: generic OFF */
    };

    tfw_scmi_power_state_set(&cmd, 2u, 7u, TFW_SCMI_POWER_OFF);
    TEST_ASSERT_EQUAL_HEX32(0x00084404u, cmd.header);
    TEST_ASSERT_EQUAL_UINT32(12u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 12);
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, TFW_SCMI_POWER_ON);
}

static void test_reset_is_domain_flags_state(void)
{
    static const uint8_t want[12] = {
        0x03, 0x00, 0x00, 0x00,   /* domain_id 3 */
        0x01, 0x00, 0x00, 0x00,   /* flags: autonomous */
        0x00, 0x00, 0x00, 0x00,   /* reset_state: cold */
    };

    tfw_scmi_reset(&cmd, 3u, 3u, TFW_SCMI_RESET_AUTONOMOUS, TFW_SCMI_RESET_COLD);
    TEST_ASSERT_EQUAL_HEX32(0x000C5804u, cmd.header);
    TEST_ASSERT_EQUAL_UINT32(12u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 12);
    TEST_ASSERT_EQUAL_HEX32(0x2u, TFW_SCMI_RESET_ASSERT);
    TEST_ASSERT_EQUAL_HEX32(0x4u, TFW_SCMI_RESET_ASYNC);
}

/* DEN0056E section 4.8.2.6: RESET's flag bits 31 to 3 are reserved and must be zero,
 * so they are cleared, as SYSTEM_POWER_STATE_SET's and LMM_SHUTDOWN's are. */
static void test_reset_clears_reserved_flags(void)
{
    static const uint8_t want[12] = {
        0x03, 0x00, 0x00, 0x00,   /* domain_id 3 */
        0x02, 0x00, 0x00, 0x00,   /* flags: explicit assert, bits 31 to 3 zero */
        0x00, 0x00, 0x00, 0x00,   /* reset_state: cold */
    };

    tfw_scmi_reset(&cmd, 3u, 3u, 0xFFFFFFF8u | TFW_SCMI_RESET_ASSERT, TFW_SCMI_RESET_COLD);
    TEST_ASSERT_EQUAL_UINT32(12u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 12);
}

/* DEN0056E section 4.4.2.5, SYSTEM_POWER_STATE_SET: protocol 0x12, message 0x3,
 * parameters flags then system_state. */
static void test_system_power_state_set_is_flags_state(void)
{
    static const uint8_t want[8] = {
        0x01, 0x00, 0x00, 0x00,   /* flags: graceful */
        0x00, 0x00, 0x00, 0x00,   /* system_state: shutdown */
    };

    tfw_scmi_system_power_state_set(&cmd, 4u, TFW_SCMI_SYSTEM_GRACEFUL, TFW_SCMI_SYSTEM_SHUTDOWN);
    TEST_ASSERT_EQUAL_HEX32(0x00104803u, cmd.header);
    TEST_ASSERT_EQUAL_UINT32(8u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 8);
}

static void test_system_power_state_set_clears_reserved_flags(void)
{
    static const uint8_t want[8] = {
        0x00, 0x00, 0x00, 0x00,   /* flags: forceful, bits 31 to 1 zero */
        0x01, 0x00, 0x00, 0x80,   /* system_state: a vendor's, 0x80000001 */
    };

    tfw_scmi_system_power_state_set(&cmd, 4u, 0xFFFFFFFEu, 0x80000001u);
    TEST_ASSERT_EQUAL_UINT32(8u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 8);
}

/* DEN0056E section 4.1.2, Table 2 (protocol 0x12); section 4.4.2.5 (message,
 * flags, system_state). */
static void test_the_system_states_are_the_specifications(void)
{
    TEST_ASSERT_EQUAL_HEX32(0x12u, TFW_SCMI_PROTO_SYSTEM);
    TEST_ASSERT_EQUAL_HEX32(0x3u, TFW_SCMI_SYSTEM_POWER_STATE_SET);
    TEST_ASSERT_EQUAL_HEX32(0x0u, TFW_SCMI_SYSTEM_FORCEFUL);
    TEST_ASSERT_EQUAL_HEX32(0x1u, TFW_SCMI_SYSTEM_GRACEFUL);
    TEST_ASSERT_EQUAL_HEX32(0x0u, TFW_SCMI_SYSTEM_SHUTDOWN);
    TEST_ASSERT_EQUAL_HEX32(0x1u, TFW_SCMI_SYSTEM_COLD_RESET);
    TEST_ASSERT_EQUAL_HEX32(0x2u, TFW_SCMI_SYSTEM_WARM_RESET);
    TEST_ASSERT_EQUAL_HEX32(0x3u, TFW_SCMI_SYSTEM_POWER_UP);
    TEST_ASSERT_EQUAL_HEX32(0x4u, TFW_SCMI_SYSTEM_SUSPEND);
}

/* The statuses section 4.4.2.5 lists for SYSTEM_POWER_STATE_SET, then the
 * client's timeout, then every other: unrecognised, never one of the four. */
static void test_every_system_power_status_maps(void)
{
    static const int32_t others[11] = { -4, -5, -6, -7, -8, -9, -10, -11, -12, 2, 0x7FFFFFFF };
    uint32_t i;

    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_scmi_system_power_status(0));
    TEST_ASSERT_EQUAL_INT(TFW_ERR_RANGE, tfw_scmi_system_power_status(-2));
    TEST_ASSERT_EQUAL_INT(TFW_ERR_UNSUPPORTED, tfw_scmi_system_power_status(-1));
    TEST_ASSERT_EQUAL_INT(TFW_ERR_PROTECTED_REGION, tfw_scmi_system_power_status(-3));
    TEST_ASSERT_EQUAL_INT(TFW_ERR_TIMEOUT, tfw_scmi_system_power_status(1));
    for (i = 0u; i < 11u; i++) {
        TEST_ASSERT_EQUAL_INT(TFW_ERR_INTERNAL, tfw_scmi_system_power_status(others[i]));
    }
}

static void test_the_lmm_identifiers_are_imx_sms(void)
{
    TEST_ASSERT_EQUAL_HEX32(0x80u, TFW_SCMI_PROTO_LMM);
    TEST_ASSERT_EQUAL_HEX32(0x6u, TFW_SCMI_LMM_SHUTDOWN);
    TEST_ASSERT_EQUAL_HEX32(0x0u, TFW_SCMI_LMM_FORCEFUL);
    TEST_ASSERT_EQUAL_HEX32(0x1u, TFW_SCMI_LMM_GRACEFUL);
}

static void test_lmm_shutdown_is_lm_id_flags(void)
{
    static const uint8_t want[8] = {
        0x01, 0x02, 0x03, 0x04,   /* lm_id */
        0x00, 0x00, 0x00, 0x00,   /* flags: forceful */
    };

    TEST_ASSERT_EQUAL_INT(TFW_OK,
                          tfw_scmi_lmm_shutdown(&cmd, 4u, 0x04030201u, TFW_SCMI_LMM_FORCEFUL));
    TEST_ASSERT_EQUAL_HEX32(0x00120006u, cmd.header);
    TEST_ASSERT_EQUAL_UINT32(8u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 8);
}

static void test_lmm_shutdown_clears_reserved_flags(void)
{
    static const uint8_t want[8] = {
        0x02, 0x00, 0x00, 0x00,   /* lm_id */
        0x01, 0x00, 0x00, 0x00,   /* flags: graceful, bits 31 to 1 zero */
    };

    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_scmi_lmm_shutdown(&cmd, 0x3FFu, 2u, 0xFFFFFFFFu));
    TEST_ASSERT_EQUAL_HEX32(0x0FFE0006u, cmd.header);
    TEST_ASSERT_EQUAL_UINT32(8u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 8);
}

static void test_lmm_shutdown_of_lm_zero_is_unsupported(void)
{
    struct tfw_scmi_msg before;

    memset(&cmd, 0xA5, sizeof cmd);
    memcpy(&before, &cmd, sizeof cmd);
    TEST_ASSERT_EQUAL_INT(TFW_ERR_UNSUPPORTED,
                          tfw_scmi_lmm_shutdown(&cmd, 4u, 0u, TFW_SCMI_LMM_FORCEFUL));
    TEST_ASSERT_EQUAL_MEMORY(&before, &cmd, sizeof cmd);
    memset(&cmd, 0, sizeof cmd);
}

static void test_every_lmm_status_maps(void)
{
    static const int32_t others[11] = { -1, -5, -6, -7, -8, -9, -10, -11, -12, 2, 0x7FFFFFFF };
    uint32_t i;

    TEST_ASSERT_EQUAL_INT(TFW_OK, tfw_scmi_lmm_status(0));
    TEST_ASSERT_EQUAL_INT(TFW_ERR_UNSUPPORTED, tfw_scmi_lmm_status(-4));
    TEST_ASSERT_EQUAL_INT(TFW_ERR_RANGE, tfw_scmi_lmm_status(-2));
    TEST_ASSERT_EQUAL_INT(TFW_ERR_PROTECTED_REGION, tfw_scmi_lmm_status(-3));
    TEST_ASSERT_EQUAL_INT(TFW_ERR_TIMEOUT, tfw_scmi_lmm_status(1));
    for (i = 0u; i < 11u; i++) {
        TEST_ASSERT_EQUAL_INT(TFW_ERR_INTERNAL, tfw_scmi_lmm_status(others[i]));
    }
}

static void test_every_status_code_reads_back_as_numbered(void)
{
    static const int32_t codes[12] = { 0, -1, -2, -3, -4, -5, -6, -7, -8, -9, -10, -11 };
    uint8_t p[4];
    uint32_t i, w;

    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 9u);
    for (i = 0u; i < 12u; i++) {
        w    = (uint32_t)codes[i];
        p[0] = (uint8_t)w; p[1] = (uint8_t)(w >> 8); p[2] = (uint8_t)(w >> 16); p[3] = (uint8_t)(w >> 24);
        rsp_of(0x00244000u, p, 4u);
        TEST_ASSERT_EQUAL_INT32(codes[i], tfw_scmi_check(&cmd, &rsp));
        TEST_ASSERT_TRUE(tfw_scmi_status_known(codes[i]));
    }
    TEST_ASSERT_EQUAL_INT32(0, TFW_SCMI_SUCCESS);
    TEST_ASSERT_EQUAL_INT32(-1, TFW_SCMI_NOT_SUPPORTED);
    TEST_ASSERT_EQUAL_INT32(-2, TFW_SCMI_INVALID_PARAMETERS);
    TEST_ASSERT_EQUAL_INT32(-3, TFW_SCMI_DENIED);
    TEST_ASSERT_EQUAL_INT32(-4, TFW_SCMI_NOT_FOUND);
    TEST_ASSERT_EQUAL_INT32(-5, TFW_SCMI_OUT_OF_RANGE);
    TEST_ASSERT_EQUAL_INT32(-6, TFW_SCMI_BUSY);
    TEST_ASSERT_EQUAL_INT32(-7, TFW_SCMI_COMMS_ERROR);
    TEST_ASSERT_EQUAL_INT32(-8, TFW_SCMI_GENERIC_ERROR);
    TEST_ASSERT_EQUAL_INT32(-9, TFW_SCMI_HARDWARE_ERROR);
    TEST_ASSERT_EQUAL_INT32(-10, TFW_SCMI_PROTOCOL_ERROR);
    TEST_ASSERT_EQUAL_INT32(-11, TFW_SCMI_IN_USE);
}

static void test_an_unnumbered_status_is_unrecognised(void)
{
    static const uint8_t p[4] = { 0xF4, 0xFF, 0xFF, 0xFF };   /* -12 */

    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 9u);
    rsp_of(0x00244000u, p, 4u);
    TEST_ASSERT_EQUAL_INT32(-12, tfw_scmi_check(&cmd, &rsp));
    TEST_ASSERT_FALSE(tfw_scmi_status_known(-12));
    TEST_ASSERT_FALSE(tfw_scmi_status_known(1));
}

/* The specification numbers no positive status, so a positive word from
 * the platform is unrecognised, never one of the client's own results. */
static void test_a_positive_status_word_is_not_a_client_result(void)
{
    static const uint32_t words[] = { 1u, 2u, 3u, 4u, 5u, 0x7FFFFFFFu };
    uint8_t p[4];
    int32_t rc;
    size_t i;

    for (i = 0u; i < sizeof(words) / sizeof(words[0]); i++) {
        p[0] = (uint8_t)words[i];
        p[1] = (uint8_t)(words[i] >> 8);
        p[2] = (uint8_t)(words[i] >> 16);
        p[3] = (uint8_t)(words[i] >> 24);
        tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 9u);
        rsp_of(0x00244000u, p, 4u);
        rc = tfw_scmi_check(&cmd, &rsp);
        TEST_ASSERT_TRUE(rc <= 0);
        TEST_ASSERT_FALSE(tfw_scmi_status_known(rc));
        TEST_ASSERT_EQUAL_INT(TFW_ERR_INTERNAL, tfw_scmi_lmm_status(rc));
        TEST_ASSERT_EQUAL_INT(TFW_ERR_INTERNAL, tfw_scmi_system_power_status(rc));
    }
}

static void test_a_wrong_message_or_type_is_refused(void)
{
    static const uint8_t p[4] = { 0, 0, 0, 0 };

    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 9u);
    rsp_of(0x00244001u, p, 4u);   /* message 1 */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_HEADER, tfw_scmi_check(&cmd, &rsp));
    rsp_of(0x00244200u, p, 4u);   /* a delayed response */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_HEADER, tfw_scmi_check(&cmd, &rsp));
}

static void test_a_response_without_a_status_is_short(void)
{
    static const uint8_t p[4] = { 0, 0, 0, 0 };

    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 9u);
    rsp_of(0x00244000u, p, 0u);
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_SHORT, tfw_scmi_check(&cmd, &rsp));
}

static void test_protocol_version_reads_major_and_minor(void)
{
    static const uint8_t p[8] = { 0, 0, 0, 0, 0x02, 0x00, 0x02, 0x00 };   /* 2.2 */
    uint32_t v = 0u;

    rsp_of(0x00004000u, p, 8u);
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_SUCCESS, tfw_scmi_word(&rsp, 1u, &v));
    TEST_ASSERT_EQUAL_HEX32(0x00020002u, v);
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_SHORT, tfw_scmi_word(&rsp, 2u, &v));
}

static void test_base_attributes_reads_protocols_and_agents(void)
{
    static const uint8_t p[8] = { 0, 0, 0, 0, 0x09, 0x04, 0xAA, 0xBB };
    uint32_t protocols = 0u, agents = 0u;

    rsp_of(0x00004001u, p, 8u);
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_SUCCESS, tfw_scmi_base_attributes(&rsp, &protocols, &agents));
    TEST_ASSERT_EQUAL_UINT32(9u, protocols);
    TEST_ASSERT_EQUAL_UINT32(4u, agents);
    rsp.len = 4u;
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_SHORT, tfw_scmi_base_attributes(&rsp, &protocols, &agents));
}

static void test_clock_rate_is_low_word_first(void)
{
    static const uint8_t p[12] = {
        0x00, 0x00, 0x00, 0x00,   /* SUCCESS */
        0x00, 0x36, 0x6E, 0x01,   /* rate_lower: 24 000 000 */
        0x01, 0x00, 0x00, 0x00,   /* rate_upper: 1 */
    };
    uint64_t hz = 0u;

    rsp_of(0x00005006u, p, 12u);
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_SUCCESS, tfw_scmi_clock_rate(&rsp, &hz));
    TEST_ASSERT_TRUE(hz == 0x00000001016E3600ull);
    rsp.len = 8u;
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_SHORT, tfw_scmi_clock_rate(&rsp, &hz));
}

static void test_clock_config_set_sends_every_clock_id_byte_and_any_enable_as_1(void)
{
    static const uint8_t want[8] = {
        0x84, 0x83, 0x82, 0x81,   /* clock_id 0x81828384: bit 7 of each byte set */
        0x01, 0x00, 0x00, 0x00,   /* attributes: enable 2 is sent as enabled */
    };

    tfw_scmi_clock_config_set(&cmd, 5u, 0x00020000u, 0x81828384u, 2u);
    TEST_ASSERT_EQUAL_UINT32(8u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 8);
}

static void test_a_word_past_the_buffer_is_short_whatever_the_length_says(void)
{
    static const uint8_t p[TFW_SCMI_PAYLOAD_MAX] = { 0 };
    uint32_t v = 0x5A5A5A5Au;

    rsp_of(0x00004000u, p, TFW_SCMI_PAYLOAD_MAX);
    /* 4 * (0x3FFFFFFF + 1) wraps to 0: only the index bound refuses it. */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_SHORT, tfw_scmi_word(&rsp, 0x3FFFFFFFu, &v));
    rsp.len = TFW_SCMI_PAYLOAD_MAX + 4u;
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_SHORT,
                            tfw_scmi_word(&rsp, TFW_SCMI_PAYLOAD_MAX / 4u, &v));
    TEST_ASSERT_EQUAL_HEX32(0x5A5A5A5Au, v);
}

static void test_base_attributes_keeps_bit_7_of_each_count(void)
{
    static const uint8_t p[8] = { 0, 0, 0, 0, 0x9B, 0x8A, 0xCC, 0xDD };
    uint32_t protocols = 0u, agents = 0u;

    rsp_of(0x00004001u, p, 8u);
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_SUCCESS, tfw_scmi_base_attributes(&rsp, &protocols, &agents));
    TEST_ASSERT_EQUAL_HEX32(0x9Bu, protocols);   /* bits 31 to 16 dropped */
    TEST_ASSERT_EQUAL_HEX32(0x8Au, agents);
}

static void test_a_response_with_another_token_or_protocol_is_refused(void)
{
    static const uint8_t p[4] = { 0, 0, 0, 0 };

    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 9u);
    TEST_ASSERT_EQUAL_HEX32(0x00244000u, cmd.header);
    rsp_of(0x00284000u, p, 4u);   /* token 10, a reply to another command */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_HEADER, tfw_scmi_check(&cmd, &rsp));
    rsp_of(0x00244400u, p, 4u);   /* protocol 0x11 */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_HEADER, tfw_scmi_check(&cmd, &rsp));
    rsp_of(0x00244000u, p, 4u);   /* the command's own header */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_SUCCESS, tfw_scmi_check(&cmd, &rsp));
}

static void test_clock_config_set_reads_only_the_major_version(void)
{
    /* clock_id 42, attributes enabled, extended_config_val */
    static const uint8_t want[12] = { 0x2A, 0, 0, 0, 0x01, 0, 0, 0, 0, 0, 0, 0 };

    tfw_scmi_clock_config_set(&cmd, 5u, 0x0002FFFFu, 42u, 1u);   /* 2.65535 */
    TEST_ASSERT_EQUAL_UINT32(8u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 8);

    memset(&cmd, 0xA5, sizeof cmd);
    tfw_scmi_clock_config_set(&cmd, 5u, 0x00040000u, 42u, 1u);   /* 4.0 */
    TEST_ASSERT_EQUAL_HEX32(0x00145007u, cmd.header);
    TEST_ASSERT_EQUAL_UINT32(12u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 12);
}

/* SCMI 3.2 section 4.11, PINCTRL_SETTINGS_CONFIGURE: identifier, then
 * function_id, then attributes (bits 9:2 the number of configs, bits 1:0 the
 * selector, 0 a pin; bit 10 clear, no function), then each (type, value). */
static void test_pinctrl_settings_configure_fills_the_payload_with_two_configs(void)
{
    static const uint32_t types[2]  = { TFW_SCMI_PINCTRL_TYPE_MUX, TFW_SCMI_PINCTRL_TYPE_CONFIG };
    static const uint32_t values[2] = { 0x11223344u, 5u };
    static const uint8_t want[28] = {
        0x02, 0x01, 0x00, 0x00,   /* identifier: pin 0x0102 */
        0x00, 0x00, 0x00, 0x00,   /* function_id: none */
        0x08, 0x00, 0x00, 0x00,   /* attributes: 2 configs, selector 0 (a pin) */
        0xC0, 0x00, 0x00, 0x00,   /* type 192, mux */
        0x44, 0x33, 0x22, 0x11,   /* value 0x11223344 */
        0xC1, 0x00, 0x00, 0x00,   /* type 193, config */
        0x05, 0x00, 0x00, 0x00,   /* value 5 */
    };

    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_pinctrl_settings_configure(&cmd, 3u, 0x0102u, types,
                                                                   values, 2u));
    /* message 6, command, protocol 0x19, token 3 */
    TEST_ASSERT_EQUAL_HEX32(0x000C6406u, cmd.header);
    TEST_ASSERT_EQUAL_UINT32(28u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd.payload, 28);
}

/* A third config needs 36 bytes, past the 32-byte payload: refused, and the
 * caller's message is left as it was (scmi.h). */
static void test_pinctrl_settings_configure_refuses_a_third_config_untouched(void)
{
    static const uint32_t types[3]  = { 192u, 193u, 194u };
    static const uint32_t values[3] = { 1u, 2u, 3u };

    memset(&cmd, 0xA5, sizeof cmd);
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_TOO_LONG,
                            tfw_scmi_pinctrl_settings_configure(&cmd, 3u, 7u, types, values, 3u));
    TEST_ASSERT_EQUAL_HEX32(0xA5A5A5A5u, cmd.header);
    TEST_ASSERT_EQUAL_HEX32(0xA5A5A5A5u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8(0xA5u, cmd.payload[0]);

    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_pinctrl_settings_configure(&cmd, 3u, 7u, types, values, 0u));
    TEST_ASSERT_EQUAL_UINT32(12u, cmd.len);
    TEST_ASSERT_EQUAL_HEX8(0x00u, cmd.payload[8]);   /* attributes: no configs */
}

/* The board's ids, as the published file gives them. */
static void test_the_boards_ids_are_the_published_ones(void)
{
    TEST_ASSERT_EQUAL_UINT32(0u, TFW_IMX95_SCMI_AGENT);
    TEST_ASSERT_EQUAL_UINT32(146u, TFW_IMX95_SCMI_LPUART7_CLOCK);
    TEST_ASSERT_EQUAL_UINT32(2u, TFW_IMX95_SCMI_LM);
    TEST_ASSERT_EQUAL_UINT32(17u, TFW_IMX95_SCMI_M7_POWER);
}

/* The clock protocol's version is asked, then clock 146 is enabled, on the
 * channel setUp gives the platform; the token (bits 27:18) is the channel's. */
static void test_the_console_clock_request_enables_clock_146(void)
{
    TEST_ASSERT_EQUAL_INT32(0, tfw_imx95_console_clock());
    TEST_ASSERT_EQUAL_UINT32(2u, asked);
    TEST_ASSERT_EQUAL_UINT32(4u, request[0][0]);                    /* no parameters */
    TEST_ASSERT_EQUAL_HEX32(0x00005000u, request[0][1] & 0x3FFFFu); /* 0x14, message 0 */
    TEST_ASSERT_EQUAL_UINT32(4u + 12u, request[1][0]);
    TEST_ASSERT_EQUAL_HEX32(0x00005007u, request[1][1] & 0x3FFFFu); /* 0x14, message 7 */
    TEST_ASSERT_EQUAL_UINT32(146u, request[1][2]);
    TEST_ASSERT_EQUAL_HEX32(1u, request[1][3]);                     /* enable */
    TEST_ASSERT_EQUAL_HEX32(0u, request[1][4]);                     /* extended_config_val */
}

/* The layout is the answered version's: before 3.0, two words. */
static void test_the_console_clock_request_follows_the_answered_version(void)
{
    answer_version = 0x00020000u;
    TEST_ASSERT_EQUAL_INT32(0, tfw_imx95_console_clock());
    TEST_ASSERT_EQUAL_UINT32(2u, asked);
    TEST_ASSERT_EQUAL_UINT32(4u + 8u, request[1][0]);
    TEST_ASSERT_EQUAL_UINT32(146u, request[1][2]);
    TEST_ASSERT_EQUAL_HEX32(1u, request[1][3]);
}

/* No version, no request: its layout would be a guess. */
static void test_the_console_clock_is_not_asked_for_without_a_version(void)
{
    answer_status[0] = 0xFFFFFFFFu;                                 /* NOT_SUPPORTED */
    TEST_ASSERT_EQUAL_INT32(-1, tfw_imx95_console_clock());
    TEST_ASSERT_EQUAL_UINT32(1u, asked);

    setUp();
    answer_len = 8u;                                                /* a status alone */
    TEST_ASSERT_EQUAL_INT32(4, tfw_imx95_console_clock());          /* TFW_SCMI_E_SHORT */
    TEST_ASSERT_EQUAL_UINT32(1u, asked);
}

static void test_a_refused_console_clock_comes_back(void)
{
    answer_status[1] = 0xFFFFFFFDu;                                 /* DENIED */
    TEST_ASSERT_EQUAL_INT32(-3, tfw_imx95_console_clock());
    TEST_ASSERT_EQUAL_UINT32(2u, asked);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_header_places_each_field);
    RUN_TEST(test_the_header_splits_into_its_fields);
    RUN_TEST(test_a_message_type_or_protocol_past_its_width_stays_in_its_field);
    RUN_TEST(test_a_word_the_length_cuts_short_is_short);
    RUN_TEST(test_the_identifiers_are_the_specifications);
    RUN_TEST(test_base_protocol_version_has_no_parameters);
    RUN_TEST(test_base_protocol_attributes_has_no_parameters);
    RUN_TEST(test_clock_config_set_v3_carries_extended_config_val);
    RUN_TEST(test_clock_config_set_before_v3_is_two_words);
    RUN_TEST(test_clock_rate_get_is_the_clock_id);
    RUN_TEST(test_power_state_set_is_flags_domain_state);
    RUN_TEST(test_reset_is_domain_flags_state);
    RUN_TEST(test_reset_clears_reserved_flags);
    RUN_TEST(test_system_power_state_set_is_flags_state);
    RUN_TEST(test_system_power_state_set_clears_reserved_flags);
    RUN_TEST(test_the_system_states_are_the_specifications);
    RUN_TEST(test_every_system_power_status_maps);
    RUN_TEST(test_the_lmm_identifiers_are_imx_sms);
    RUN_TEST(test_lmm_shutdown_is_lm_id_flags);
    RUN_TEST(test_lmm_shutdown_clears_reserved_flags);
    RUN_TEST(test_lmm_shutdown_of_lm_zero_is_unsupported);
    RUN_TEST(test_every_lmm_status_maps);
    RUN_TEST(test_every_status_code_reads_back_as_numbered);
    RUN_TEST(test_an_unnumbered_status_is_unrecognised);
    RUN_TEST(test_a_positive_status_word_is_not_a_client_result);
    RUN_TEST(test_a_wrong_message_or_type_is_refused);
    RUN_TEST(test_a_response_without_a_status_is_short);
    RUN_TEST(test_protocol_version_reads_major_and_minor);
    RUN_TEST(test_base_attributes_reads_protocols_and_agents);
    RUN_TEST(test_clock_rate_is_low_word_first);
    RUN_TEST(test_clock_config_set_sends_every_clock_id_byte_and_any_enable_as_1);
    RUN_TEST(test_a_word_past_the_buffer_is_short_whatever_the_length_says);
    RUN_TEST(test_base_attributes_keeps_bit_7_of_each_count);
    RUN_TEST(test_a_response_with_another_token_or_protocol_is_refused);
    RUN_TEST(test_clock_config_set_reads_only_the_major_version);
    RUN_TEST(test_pinctrl_settings_configure_fills_the_payload_with_two_configs);
    RUN_TEST(test_pinctrl_settings_configure_refuses_a_third_config_untouched);
    RUN_TEST(test_the_boards_ids_are_the_published_ones);
    RUN_TEST(test_the_console_clock_request_enables_clock_146);
    RUN_TEST(test_the_console_clock_request_follows_the_answered_version);
    RUN_TEST(test_the_console_clock_is_not_asked_for_without_a_version);
    RUN_TEST(test_a_refused_console_clock_comes_back);
    return UNITY_END();
}
