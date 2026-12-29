/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The update record (src/tz/ota_fwu_record.c, #1692) over the fake of Internal
 * Trusted Storage. The oracle is the settle table of the row: the phase found,
 * the service's state and the running number at a start, and the phase left.
 * The stored bytes are composed here, so the encoding is held too.
 */
#include <string.h>

#include "unity.h"
#include "psa/update.h"
#include "psa_its_fake.h"
#include "../../src/tz/ota_fwu_record.h"

#define EARLIER   7u
#define INSTALLED 9u
#define OTHER     8u

/* [format:1][phase:1], then number and measurement of the installed image and
 * of the earlier one. */
#define LEN          74u
#define AT_INSTALLED 2u
#define AT_EARLIER   38u

static uint8_t             raw[LEN + 1u];
static tfw_fwu_record_t    rec;

static void put_image(uint8_t *p, uint32_t version, uint8_t fill)
{
    p[0] = (uint8_t)version;
    p[1] = (uint8_t)(version >> 8);
    p[2] = (uint8_t)(version >> 16);
    p[3] = (uint8_t)(version >> 24);
    memset(&p[4], fill, TFW_BOOT_MEASURE_LEN);
}

/* The object a record in phase is stored as. */
static void compose(uint8_t phase, uint32_t installed, uint32_t earlier)
{
    raw[0] = 1u;
    raw[1] = phase;
    put_image(&raw[AT_INSTALLED], installed, 0xA1u);
    put_image(&raw[AT_EARLIER], earlier, 0xB2u);
}

static void assert_stored(void)
{
    size_t         len;
    const uint8_t *p = psa_its_fake_object(&len);

    TEST_ASSERT_EQUAL_UINT(LEN, len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(raw, p, LEN);
}

static void assert_none_stored(void)
{
    size_t len;

    TEST_ASSERT_NULL(psa_its_fake_object(&len));
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_NONE, rec.phase);
    TEST_ASSERT_NULL(tfw_fwu_record_running(&rec));
}

static tfw_status_t settle(uint8_t state, uint32_t running)
{
    memset(&rec, 0x5A, sizeof rec);
    return tfw_fwu_record_settle(&rec, state, running);
}

void setUp(void)
{
    psa_its_fake_reset();
    memset(raw, 0, sizeof raw);
}
void tearDown(void) {}

/* A record in phase found, and what a start leaves of it. */
static void assert_settles(uint8_t found, uint8_t state, uint32_t running, uint8_t left)
{
    const tfw_fwu_image_t *image;
    uint8_t                want[TFW_BOOT_MEASURE_LEN];

    psa_its_fake_reset();
    compose(found, INSTALLED, EARLIER);
    psa_its_fake_put(raw, LEN);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, settle(state, running));
    if (left == TFW_FWU_NONE) {
        assert_none_stored();
        return;
    }
    TEST_ASSERT_EQUAL_UINT8(left, rec.phase);
    raw[1] = left;
    assert_stored();
    /* What has not changed is not written again. */
    TEST_ASSERT_EQUAL_UINT(left == found ? 0u : 1u, psa_its_fake_calls(PSA_ITS_FAKE_SET));
    image = tfw_fwu_record_running(&rec);
    TEST_ASSERT_NOT_NULL(image);
    TEST_ASSERT_EQUAL_UINT32(running, image->version);
    memset(want, running == INSTALLED ? 0xA1 : 0xB2, sizeof want);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, image->measurement, sizeof want);
}

static void test_each_row_of_the_settle_table(void)
{
    static const struct {
        uint8_t  found;
        uint8_t  state;
        uint32_t running;
        uint8_t  left;
    } row[] = {
        { TFW_FWU_INSTALLED,  PSA_FWU_TRIAL, INSTALLED, TFW_FWU_TRIAL },
        { TFW_FWU_INSTALLED,  PSA_FWU_READY, EARLIER,   TFW_FWU_REFUSED },
        { TFW_FWU_TRIAL,      PSA_FWU_READY, EARLIER,   TFW_FWU_FELL_BACK },
        { TFW_FWU_TRIAL,      PSA_FWU_TRIAL, INSTALLED, TFW_FWU_TRIAL },
        { TFW_FWU_CONFIRMING, PSA_FWU_READY, INSTALLED, TFW_FWU_CONFIRMED },
        { TFW_FWU_CONFIRMING, PSA_FWU_READY, EARLIER,   TFW_FWU_FELL_BACK },
        { TFW_FWU_CONFIRMED,  PSA_FWU_READY, INSTALLED, TFW_FWU_CONFIRMED },
        { TFW_FWU_FELL_BACK,  PSA_FWU_READY, EARLIER,   TFW_FWU_FELL_BACK },
        { TFW_FWU_REFUSED,    PSA_FWU_READY, EARLIER,   TFW_FWU_REFUSED },
    };
    static const uint8_t  states[]  = { PSA_FWU_READY, PSA_FWU_TRIAL, PSA_FWU_STAGED };
    static const uint32_t numbers[] = { INSTALLED, EARLIER, OTHER };
    unsigned              listed = 0u;

    /* Every combination: the table's, and the record removed for any other. */
    for (uint8_t found = TFW_FWU_INSTALLED; found <= TFW_FWU_REFUSED; found++) {
        for (size_t s = 0u; s < sizeof states; s++) {
            for (size_t n = 0u; n < sizeof numbers / sizeof numbers[0]; n++) {
                uint8_t left = TFW_FWU_NONE;

                for (size_t i = 0u; i < sizeof row / sizeof row[0]; i++) {
                    if (row[i].found == found && row[i].state == states[s] &&
                        row[i].running == numbers[n]) {
                        left = row[i].left;
                        listed++;
                    }
                }
                assert_settles(found, states[s], numbers[n], left);
            }
        }
    }
    TEST_ASSERT_EQUAL_UINT(sizeof row / sizeof row[0], listed);

    /* None: nothing is written, whatever the state. */
    psa_its_fake_reset();
    for (size_t s = 0u; s < sizeof states; s++) {
        TEST_ASSERT_EQUAL_HEX8(TFW_OK, settle(states[s], EARLIER));
        assert_none_stored();
    }
    TEST_ASSERT_EQUAL_UINT(0u, psa_its_fake_calls(PSA_ITS_FAKE_SET));
    TEST_ASSERT_EQUAL_UINT(0u, psa_its_fake_calls(PSA_ITS_FAKE_REMOVE));
}

static void test_a_record_of_another_length_or_format_is_removed(void)
{
    static const size_t len[] = { 0u, 1u, LEN - 1u, LEN + 1u };

    for (size_t i = 0u; i < sizeof len / sizeof len[0]; i++) {
        compose(TFW_FWU_CONFIRMED, INSTALLED, EARLIER);
        psa_its_fake_put(raw, len[i]);
        TEST_ASSERT_EQUAL_HEX8(TFW_OK, settle(PSA_FWU_READY, INSTALLED));
        assert_none_stored();
    }
    compose(TFW_FWU_CONFIRMED, INSTALLED, EARLIER);
    raw[0]++;
    psa_its_fake_put(raw, LEN);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, settle(PSA_FWU_READY, INSTALLED));
    assert_none_stored();

    /* A phase the format does not have. */
    compose(TFW_FWU_NONE, INSTALLED, EARLIER);
    psa_its_fake_put(raw, LEN);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, settle(PSA_FWU_READY, INSTALLED));
    assert_none_stored();
    compose(TFW_FWU_REFUSED + 1u, INSTALLED, EARLIER);
    psa_its_fake_put(raw, LEN);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, settle(PSA_FWU_READY, INSTALLED));
    assert_none_stored();
}

/* A start of an update to an image with the earlier one's number. */
static void settle_equal(uint8_t found, uint8_t state)
{
    compose(found, EARLIER, EARLIER);
    psa_its_fake_put(raw, LEN);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, settle(state, EARLIER));
}

static void assert_running_measures(uint8_t fill)
{
    uint8_t want[TFW_BOOT_MEASURE_LEN];

    memset(want, fill, sizeof want);
    TEST_ASSERT_NOT_NULL(tfw_fwu_record_running(&rec));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, tfw_fwu_record_running(&rec)->measurement, sizeof want);
}

static void test_equal_numbers_are_told_apart_by_the_phase(void)
{
    settle_equal(TFW_FWU_INSTALLED, PSA_FWU_TRIAL);
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_TRIAL, rec.phase);
    assert_running_measures(0xA1u);
    settle_equal(TFW_FWU_INSTALLED, PSA_FWU_READY);
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_REFUSED, rec.phase);
    assert_running_measures(0xB2u);
    settle_equal(TFW_FWU_TRIAL, PSA_FWU_READY);
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_FELL_BACK, rec.phase);
    assert_running_measures(0xB2u);
    settle_equal(TFW_FWU_CONFIRMED, PSA_FWU_READY);
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_CONFIRMED, rec.phase);
    assert_running_measures(0xA1u);

    /* Either image may run: the confirm is not proven, and the measurement is
     * not known, at this start or a later one. */
    settle_equal(TFW_FWU_CONFIRMING, PSA_FWU_READY);
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_FELL_BACK, rec.phase);
    assert_running_measures(0u);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, settle(PSA_FWU_READY, EARLIER));
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_FELL_BACK, rec.phase);
    assert_running_measures(0u);
}

static void test_a_storage_error_is_an_error(void)
{
    /* The read; the record stays as it is stored. */
    compose(TFW_FWU_TRIAL, INSTALLED, EARLIER);
    psa_its_fake_put(raw, LEN);
    psa_its_fake_fail(PSA_ITS_FAKE_GET, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, settle(PSA_FWU_READY, EARLIER));
    assert_stored();
    /* The write of a phase, and the removal. */
    psa_its_fake_fail(PSA_ITS_FAKE_SET, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, settle(PSA_FWU_READY, EARLIER));
    assert_stored();
    psa_its_fake_fail(PSA_ITS_FAKE_REMOVE, PSA_ERROR_STORAGE_FAILURE);
    TEST_ASSERT_EQUAL_HEX8(TFW_ERR_INTERNAL, settle(PSA_FWU_READY, OTHER));
    assert_stored();
    /* The next start settles it. */
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, settle(PSA_FWU_READY, EARLIER));
    TEST_ASSERT_EQUAL_UINT8(TFW_FWU_FELL_BACK, rec.phase);
}

static void test_store_replaces_the_object_and_none_removes_it(void)
{
    compose(TFW_FWU_INSTALLED, 0x01020304u, EARLIER);
    memset(&rec, 0, sizeof rec);
    rec.phase             = TFW_FWU_INSTALLED;
    rec.installed.version = 0x01020304u;
    rec.earlier.version   = EARLIER;
    memset(rec.installed.measurement, 0xA1, TFW_BOOT_MEASURE_LEN);
    memset(rec.earlier.measurement, 0xB2, TFW_BOOT_MEASURE_LEN);
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, tfw_fwu_record_store(&rec));
    assert_stored();

    rec.phase = TFW_FWU_NONE;
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, tfw_fwu_record_store(&rec));
    assert_none_stored();
    /* There is none to remove. */
    TEST_ASSERT_EQUAL_HEX8(TFW_OK, tfw_fwu_record_store(&rec));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_each_row_of_the_settle_table);
    RUN_TEST(test_a_record_of_another_length_or_format_is_removed);
    RUN_TEST(test_equal_numbers_are_told_apart_by_the_phase);
    RUN_TEST(test_a_storage_error_is_an_error);
    RUN_TEST(test_store_replaces_the_object_and_none_removes_it);
    return UNITY_END();
}
