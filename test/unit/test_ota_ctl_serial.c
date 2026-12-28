/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * OTA_INFO, OTA_AUTH and OTA_CONFIRM on an image without the stager (#618):
 * an application of a two-slot board built OTA_STAGE=0, which tfw-boot's own
 * serial session installs. The link is that image's: ota_ctl.c and ota_auth.c
 * beside ota_stage_none.c, TFW_FEATURE_OTA_CTL without TFW_FEATURE_OTA_STAGE
 * or TFW_FEATURE_OTA_ACTIVATE. Every command goes through the dispatcher, so
 * the table's rows are under test with the handlers. The stager's own image is
 * test_ota_stage.c's.
 */
#include <string.h>
#include "unity.h"
#include "tfw/config.h"
#include "tfw/board.h"
#include "tfw/boot.h"
#include "tfw/hal.h"
#include "tfw/protocol.h"
#include "hal_mock.h"
#include "boot_measure.h"
#include "boot_platform.h"
#include "crc16.h"
#include "dispatch.h"
#include "handoff.h"
#include "ota_auth.h"

#define INFO_LEN   44u
#define FLAG_TRIAL 0x04u
#define FLOOR      7u

/* What tfw-boot measured, as its handoff names the running image. */
static uint8_t meas[32];
static uint8_t sig[TFW_OTA_AUTH_SIG_LEN];
static uint8_t out[INFO_LEN];
static uint8_t out_n;

static tfw_status_t cmd(uint8_t id, const uint8_t *in, uint8_t n)
{
    tfw_reader_t r;
    tfw_writer_t w;
    tfw_status_t st;

    memset(out, 0xEE, sizeof out);
    tfw_reader_init(&r, in, n);
    tfw_writer_init(&w, out, (uint8_t)sizeof out);
    st    = tfw_dispatch(id, &r, &w);
    out_n = tfw_writer_len(&w);
    return st;
}

static void put_block(uint8_t boot_state, uint8_t ota_state)
{
    uint8_t             raw[TFW_BOOT_EE_BLOCK_LEN];
    tfw_boot_platform_t p;

    memset(&p, 0, sizeof p);
    p.rollback_floor = FLOOR;
    p.boot_state     = boot_state;
    p.ota_state      = ota_state;
    tfw_boot_platform_serialise(&p, raw);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_hal_eeprom_write(TFW_BOOT_EE_BASE, raw,
                                                   (uint8_t)sizeof raw));
}

/* The running image as tfw-boot hands it to the application. */
static void hand_off(void)
{
    uint8_t block[TFW_BOOT_HANDOFF_LEN], cdi[32] = { 0 };

    tfw_boot_handoff_build(block, 0u, cdi, meas, 3u, 0u);
    memcpy(tfw_mock_handoff(), block, sizeof block);
    tfw_boot_handoff_init();
}

void setUp(void)
{
    uint8_t i;

    tfw_mock_reset();
    for (i = 0u; i < sizeof meas; i++) {
        meas[i] = (uint8_t)(i + 0x40u);
    }
    for (i = 0u; i < sizeof sig; i++) {
        sig[i] = (uint8_t)(i * 7u + 1u);
    }
    hand_off();
}

void tearDown(void) { }

/* In a trial, slot 0 is TRIAL with the floor in force. Slot 1 is the block's
 * ota_state with no version and no measurement: this image has no store to
 * find a staged image in, whatever the block says. */
static void test_info_reports_the_trial_and_no_staged_image(void)
{
    static const uint8_t states[] = { TFW_BOOT_OTA_IDLE, TFW_BOOT_OTA_PENDING };
    const uint8_t        running = 0u, staged = 1u;
    uint8_t              want[INFO_LEN];
    uint8_t              i;

    for (i = 0u; i < sizeof states; i++) {
        put_block(TFW_BOOT_STATE_TRIAL, states[i]);
        memset(want, 0, sizeof want);
        want[0] = 2u;                     /* slots; want[1], the active one, is 0 */
        want[2] = FLAG_TRIAL;
        want[3] = FLOOR;                  /* least significant byte first */
        want[7] = TFW_BOOT_STATE_TRIAL;
        TEST_ASSERT_EQUAL(TFW_OK, cmd(TFW_CMD_OTA_INFO, &running, 1u));
        TEST_ASSERT_EQUAL_UINT8(INFO_LEN, out_n);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(want, out, INFO_LEN);

        want[7] = states[i];
        TEST_ASSERT_EQUAL(TFW_OK, cmd(TFW_CMD_OTA_INFO, &staged, 1u));
        TEST_ASSERT_EQUAL_UINT8(INFO_LEN, out_n);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(want, out, INFO_LEN);
    }
}

/* The request tfw-boot reads at the reset: the running image's measurement,
 * the signature OTA_AUTH held and a CRC over both. The platform block, which
 * tfw-boot alone writes, is as it was. */
static void test_a_confirm_in_trial_writes_the_signed_request(void)
{
    const uint8_t *ee  = tfw_mock_eeprom();
    const uint8_t *rec = ee + TFW_BOOT_CONFIRM_ADDR;
    uint8_t        before[TFW_BOOT_EE_BLOCK_LEN];
    uint16_t       crc;

    put_block(TFW_BOOT_STATE_TRIAL, TFW_BOOT_OTA_IDLE);
    memcpy(before, ee + TFW_BOOT_EE_BASE, sizeof before);

    TEST_ASSERT_EQUAL(TFW_OK, cmd(TFW_CMD_OTA_AUTH, sig, (uint8_t)sizeof sig));
    TEST_ASSERT_EQUAL(TFW_OK, cmd(TFW_CMD_OTA_CONFIRM, NULL, 0u));
    TEST_ASSERT_EQUAL_UINT8(0u, out_n);

    TEST_ASSERT_EQUAL_HEX8(TFW_BOOT_CONFIRM_MAGIC, rec[0]);
    TEST_ASSERT_EQUAL_MEMORY(meas, &rec[TFW_BOOT_CONFIRM_O_MEAS], TFW_BOOT_CONFIRM_MEAS_LEN);
    TEST_ASSERT_EQUAL_MEMORY(sig, &rec[TFW_BOOT_CONFIRM_O_SIG], TFW_BOOT_CONFIRM_SIG_LEN);
    crc = tfw_crc16(rec, TFW_BOOT_CONFIRM_O_CRC);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)crc, rec[TFW_BOOT_CONFIRM_O_CRC]);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(crc >> 8), rec[TFW_BOOT_CONFIRM_O_CRC + 1u]);
    TEST_ASSERT_EQUAL_MEMORY(before, ee + TFW_BOOT_EE_BASE, sizeof before);
}

/* No OTA_AUTH, and an OTA_AUTH that another command followed: both are
 * refused, and not a byte of the reserved EEPROM changes. */
static void test_a_confirm_without_an_authorization_writes_nothing(void)
{
    uint8_t before[TFW_BOOT_EE_LEN];

    put_block(TFW_BOOT_STATE_TRIAL, TFW_BOOT_OTA_IDLE);
    memcpy(before, tfw_mock_eeprom(), sizeof before);

    TEST_ASSERT_EQUAL(TFW_OK, cmd(TFW_CMD_PING, NULL, 0u));
    TEST_ASSERT_EQUAL(TFW_ERR_AUTH_REQUIRED, cmd(TFW_CMD_OTA_CONFIRM, NULL, 0u));
    TEST_ASSERT_EQUAL(TFW_OK, cmd(TFW_CMD_OTA_AUTH, sig, (uint8_t)sizeof sig));
    TEST_ASSERT_EQUAL(TFW_OK, cmd(TFW_CMD_PING, NULL, 0u));
    TEST_ASSERT_EQUAL(TFW_ERR_AUTH_REQUIRED, cmd(TFW_CMD_OTA_CONFIRM, NULL, 0u));
    TEST_ASSERT_EQUAL_MEMORY(before, tfw_mock_eeprom(), sizeof before);
}

/* Authorized, with no trial to confirm: refused, and nothing is written. */
static void test_a_confirm_outside_a_trial_is_bad_state(void)
{
    static const uint8_t states[] = { TFW_BOOT_STATE_GOOD, TFW_BOOT_STATE_CONFIRMED };
    uint8_t              before[TFW_BOOT_EE_LEN];
    uint8_t              i;

    for (i = 0u; i < sizeof states; i++) {
        put_block(states[i], TFW_BOOT_OTA_IDLE);
        memcpy(before, tfw_mock_eeprom(), sizeof before);
        TEST_ASSERT_EQUAL(TFW_OK, cmd(TFW_CMD_OTA_AUTH, sig, (uint8_t)sizeof sig));
        TEST_ASSERT_EQUAL(TFW_ERR_BAD_STATE, cmd(TFW_CMD_OTA_CONFIRM, NULL, 0u));
        TEST_ASSERT_EQUAL_MEMORY(before, tfw_mock_eeprom(), sizeof before);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_info_reports_the_trial_and_no_staged_image);
    RUN_TEST(test_a_confirm_in_trial_writes_the_signed_request);
    RUN_TEST(test_a_confirm_without_an_authorization_writes_nothing);
    RUN_TEST(test_a_confirm_outside_a_trial_is_bad_state);
    return UNITY_END();
}
