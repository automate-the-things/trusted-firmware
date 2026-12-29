/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The pin scheduler, including the millisecond wrap.
 *
 * Time is a variable the test sets, so the 49.7-day rollover -- which on real
 * hardware takes 49.7 days to reach and then misbehaves for a few milliseconds
 * twice a year -- is one assignment and a deterministic assertion.
 */

#include <string.h>
#include "unity.h"
#include "sched.h"
#include "gpio.h"
#include "dispatch.h"
#include "hal_mock.h"
#include "tfw/board.h"
#include "tfw/protocol.h"
#include "tfw/config.h"
#include "board_profile.h"

/* A pin with no other job: D2, PORTD bit 2. */
#define PIN     2u
#define PIN_PORT TFW_ADDR_PIND
#define PIN_BIT  2u

/* D9 (OC1A, PORTB bit 1) for PWM and D11 (OC2A, PORTB bit 3) for the tone. */
#define PWM_PIN  9u
#define PWM_BIT  1u
#define TONE_PIN 11u
#define TONE_BIT 3u

static uint8_t     inbuf[TFW_MAX_PAYLOAD];
static uint8_t     outbuf[TFW_MAX_PAYLOAD];
static tfw_reader_t r;
static tfw_writer_t w;

void setUp(void)
{
    tfw_mock_reset();
    tfw_sched_init();
}

static tfw_status_t run(uint8_t cmd, const uint8_t *p, uint8_t n)
{
    if (n) { memcpy(inbuf, p, n); }
    tfw_reader_init(&r, inbuf, n);
    tfw_writer_init(&w, outbuf, (uint8_t)sizeof outbuf);
    return tfw_dispatch(cmd, &r, &w);
}

static tfw_status_t timer_set(tfw_pin_t pin, uint8_t level, uint32_t ms)
{
    uint8_t p[6] = { pin, level,
                     (uint8_t)(ms), (uint8_t)(ms >> 8),
                     (uint8_t)(ms >> 16), (uint8_t)(ms >> 24) };
    return run(TFW_CMD_TIMER_SET, p, 6u);
}

/* The PWM and tone records in src/caps outlive tfw_mock_reset, so each case
 * stops both. The slots go first: an armed pin refuses PWM_WRITE. */
void tearDown(void)
{
    tfw_mock_reset();
    tfw_sched_init();
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_PWM_WRITE, (const uint8_t[]){ PWM_PIN, 0u }, 2u));
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_NO_TONE, NULL, 0u));
}

static uint8_t level_now(void) { return tfw_mock_pin_level(PIN_PORT, PIN_BIT); }

/* The headline behaviour: drive high, and be driven low again by the device
 * itself -- no host involvement, which is the point. */
static void test_a_timed_pin_reverts_without_the_host(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 5000u));
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());
    TEST_ASSERT_TRUE(tfw_mock_pin_is_output(PIN_PORT, PIN_BIT));

    tfw_mock_advance(4999u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());   /* one millisecond early */

    tfw_mock_advance(1u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());   /* and exactly on time */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());
}

/* The complement case: hold low, revert high. A scheduler that only knew how to
 * turn things off would be a one-way switch, not a primitive. */
static void test_a_timed_low_reverts_high(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 0u, 100u));
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());
    tfw_mock_advance(100u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());
}

/*
 * THE ROLLOVER.
 *
 * Time is set just below the wrap so the deadline lands on the other side of
 * it. With `now >= deadline` this fires immediately -- seven weeks after a
 * device is deployed, every armed timer would expire at once. The
 * signed-difference form is correct across the wrap, and this is the test that
 * says so.
 */
static void test_a_deadline_across_the_millisecond_wrap_is_honoured(void)
{
    tfw_mock_set_millis(0xFFFFFF00u);            /* 256 ms before the wrap */
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 1000u));  /* deadline wraps to 0x2E8 */

    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());   /* must NOT have fired */

    tfw_mock_advance(999u);                      /* now 0x2E7: still one short */
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());

    tfw_mock_advance(1u);                        /* now 0x2E8 */
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());
}

/* Re-arming extends rather than consuming a second slot. A host that re-issues
 * a command -- which a periodic controller does constantly -- would
 * otherwise exhaust the table and begin failing, having done nothing wrong. */
static void test_rearming_a_pin_extends_it_and_does_not_consume_a_slot(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 1000u));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_sched_active());

    tfw_mock_advance(900u);
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 1000u));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_sched_active());   /* still one */

    tfw_mock_advance(900u);       /* past the FIRST deadline */
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());         /* extended, not expired */

    tfw_mock_advance(200u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());
}

/* Beyond 2^31 ms the signed-difference comparison can no longer tell due from
 * not-yet. Refused at arm time, where it is a clean error, rather than
 * discovered at runtime as a pin that never reverts. */
static void test_a_duration_past_the_signed_bound_is_refused(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, timer_set(PIN, 1u, 0x80000000u));
    TEST_ASSERT_EQUAL(TFW_OK,        timer_set(PIN, 1u, 0x7FFFFFFFu));
}

static void test_a_reserved_pin_cannot_be_scheduled(void)
{
    /* Pin 1 is the UART transmitter. Driving it would cut the line the command
     * arrived on, and the host would never learn why the device went quiet. */
    TEST_ASSERT_EQUAL(TFW_ERR_RESERVED_PIN, timer_set(1u, 1u, 1000u));
}

static void test_cancel_can_leave_the_pin_or_apply_the_final_level(void)
{
    uint8_t p[2];

    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 5000u));
    p[0] = PIN; p[1] = 0u;                       /* leave it where it is */
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_TIMER_CANCEL, p, 2u));
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());

    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 5000u));
    p[1] = 1u;                                   /* apply the final level now */
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_TIMER_CANCEL, p, 2u));
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());
}

/* api.md gives apply_final as (0|1). A host that sends 2 believing it is
 * reserved must be told so, not have the pin driven: the timer stays armed. */
static void test_cancel_refuses_an_apply_final_above_one(void)
{
    uint8_t p[2];

    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 5000u));
    p[0] = PIN; p[1] = 2u;
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, run(TFW_CMD_TIMER_CANCEL, p, 2u));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_sched_active());
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());

    p[1] = 0xFFu;
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, run(TFW_CMD_TIMER_CANCEL, p, 2u));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_sched_active());
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());
}

static void test_query_reports_the_remaining_time(void)
{
    uint8_t p[1] = { PIN };
    uint32_t remaining;

    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 5000u));
    tfw_mock_advance(1500u);
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_TIMER_QUERY, p, 1u));

    TEST_ASSERT_EQUAL_UINT8(1u, outbuf[0]);      /* active */
    TEST_ASSERT_EQUAL_UINT8(1u, outbuf[1]);      /* held high */
    remaining = (uint32_t)outbuf[2] | ((uint32_t)outbuf[3] << 8)
              | ((uint32_t)outbuf[4] << 16) | ((uint32_t)outbuf[5] << 24);
    TEST_ASSERT_EQUAL_UINT32(3500u, remaining);
}

/* A deadline that has passed but not yet been swept must report zero remaining,
 * not the four billion milliseconds an unsigned underflow would produce. */
static void test_query_clamps_an_overdue_deadline_to_zero(void)
{
    uint8_t p[1] = { PIN };
    uint32_t remaining;

    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 100u));
    tfw_mock_advance(500u);                       /* overdue, not yet swept */
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_TIMER_QUERY, p, 1u));
    remaining = (uint32_t)outbuf[2] | ((uint32_t)outbuf[3] << 8)
              | ((uint32_t)outbuf[4] << 16) | ((uint32_t)outbuf[5] << 24);
    TEST_ASSERT_EQUAL_UINT32(0u, remaining);
}

/* Several pins, different deadlines, one sweep. Each must fire on its own
 * schedule -- a sweep that expired the whole table together would be much
 * harder to notice than one that expired none of it. */
static void test_independent_deadlines_fire_independently(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(2u, 1u, 100u));
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(3u, 1u, 300u));
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(4u, 1u, 200u));

    tfw_mock_advance(150u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_mock_pin_level(TFW_ADDR_PIND, 2u));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_mock_pin_level(TFW_ADDR_PIND, 3u));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_mock_pin_level(TFW_ADDR_PIND, 4u));

    tfw_mock_advance(60u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_mock_pin_level(TFW_ADDR_PIND, 4u));
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_mock_pin_level(TFW_ADDR_PIND, 3u));

    tfw_mock_advance(100u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_mock_pin_level(TFW_ADDR_PIND, 3u));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());
}

/*
 * A revert the HAL refused at the deadline must not drop the timer: the pin
 * is still held, and the next sweep is the only thing left to drive it back.
 */
static void test_a_revert_the_hal_refuses_keeps_the_timer_and_the_next_sweep_retries(void)
{
    uint32_t remaining;

    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 5000u));
    tfw_mock_advance(5000u);
    tfw_mock_gpio_io_fails(TFW_ERR_TIMEOUT);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_sched_active());

    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_TIMER_QUERY, (const uint8_t[]){ PIN }, 1u));
    TEST_ASSERT_EQUAL_UINT8(1u, outbuf[0]);      /* still active */
    TEST_ASSERT_EQUAL_UINT8(1u, outbuf[1]);      /* still held high */
    remaining = (uint32_t)outbuf[2] | ((uint32_t)outbuf[3] << 8)
              | ((uint32_t)outbuf[4] << 16) | ((uint32_t)outbuf[5] << 24);
    TEST_ASSERT_EQUAL_UINT32(0u, remaining);

    tfw_mock_gpio_io_fails(TFW_OK);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());
}

/*
 * A revert the HAL keeps refusing for longer than 2^31 ms must still be
 * retried: with the deadline left at its original value the signed
 * difference flips and the slot reads as not yet due.
 */
static void test_a_revert_refused_past_2_31_ms_is_still_retried(void)
{
    uint32_t remaining;

    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 5000u));
    tfw_mock_advance(5000u);
    tfw_mock_gpio_io_fails(TFW_ERR_TIMEOUT);
    tfw_sched_poll();
    tfw_mock_advance(0x40000000u);
    tfw_sched_poll();
    tfw_mock_advance(0x40000000u);
    tfw_sched_poll();
    tfw_mock_advance(1u);

    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_TIMER_QUERY, (const uint8_t[]){ PIN }, 1u));
    TEST_ASSERT_EQUAL_UINT8(1u, outbuf[0]);      /* still active */
    TEST_ASSERT_EQUAL_UINT8(1u, outbuf[1]);      /* still held high */
    remaining = (uint32_t)outbuf[2] | ((uint32_t)outbuf[3] << 8)
              | ((uint32_t)outbuf[4] << 16) | ((uint32_t)outbuf[5] << 24);
    TEST_ASSERT_EQUAL_UINT32(0u, remaining);

    tfw_mock_gpio_io_fails(TFW_OK);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());
}

/* api.md gives level as (0|1) and ms as [1, 0x7FFFFFFF]: level 2 would drive
 * the pin high and ms 0 would fire on the next sweep, a timer nobody asked
 * for. Kills sched.c's `level > 1u` and `ms == 0u ||` refusals. */
static void test_timer_set_refuses_a_level_above_one_and_a_zero_duration(void)
{
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, timer_set(PIN, 2u, 1000u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, timer_set(PIN, 0xFFu, 1000u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, timer_set(PIN, 1u, 0u));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());
}

/* api.md gives ms as [1, 0x7FFFFFFF]. One past the maximum is refused and arms
 * nothing; the maximum itself is armed, queried and reverted on time, on both
 * sides of a deadline that crosses the millisecond wrap. Kills sched.c's
 * `ms > TFW_SCHED_MAX_MS` refusal and a `>=` that would refuse the maximum. */
static void test_timer_set_accepts_the_maximum_duration_and_refuses_one_past_it(void)
{
    uint8_t p[1] = { PIN };
    uint32_t remaining;

    tfw_mock_set_millis(0xFFFFFF00u);            /* deadline crosses the wrap */
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, timer_set(PIN, 1u, 0x80000000u));
    TEST_ASSERT_EQUAL(TFW_ERR_RANGE, timer_set(PIN, 1u, 0xFFFFFFFFu));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());

    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, TFW_SCHED_MAX_MS));
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_sched_active());

    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_TIMER_QUERY, p, 1u));
    TEST_ASSERT_EQUAL_UINT8(1u, outbuf[0]);      /* active */
    TEST_ASSERT_EQUAL_UINT8(1u, outbuf[1]);      /* held high */
    remaining = (uint32_t)outbuf[2] | ((uint32_t)outbuf[3] << 8)
              | ((uint32_t)outbuf[4] << 16) | ((uint32_t)outbuf[5] << 24);
    TEST_ASSERT_EQUAL_UINT32(TFW_SCHED_MAX_MS, remaining);

    tfw_mock_advance(TFW_SCHED_MAX_MS - 1u);     /* one millisecond early */
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_sched_active());

    tfw_mock_advance(1u);                        /* exactly on time */
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());
}

/* Every slot held by another pin: a new pin is told NO_SLOT, while a pin that
 * already holds one still re-arms in place. Kills tfw_sched_cmd_set's NO_SLOT. */
static void test_a_full_table_refuses_a_new_pin_with_no_slot(void)
{
    uint8_t i;

    for (i = 0u; i < TFW_SCHED_SLOTS; i++) {
        TEST_ASSERT_EQUAL(TFW_OK, timer_set((tfw_pin_t)(2u + i), 1u, 1000u));
    }
    TEST_ASSERT_EQUAL_UINT8(TFW_SCHED_SLOTS, tfw_sched_active());

    TEST_ASSERT_EQUAL(TFW_ERR_NO_SLOT,
                      timer_set((tfw_pin_t)(2u + TFW_SCHED_SLOTS), 1u, 1000u));
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 1000u));   /* extends */
    TEST_ASSERT_EQUAL_UINT8(TFW_SCHED_SLOTS, tfw_sched_active());
}

/* A pin with no timer: CANCEL says NO_SLOT, QUERY answers inactive, low, zero
 * remaining. Kills tfw_sched_cmd_cancel's NO_SLOT and tfw_sched_cmd_query's
 * unarmed reply. */
static void test_cancel_and_query_of_an_unarmed_pin(void)
{
    uint8_t i;

    TEST_ASSERT_EQUAL(TFW_ERR_NO_SLOT,
                      run(TFW_CMD_TIMER_CANCEL, (const uint8_t[]){ PIN, 0u }, 2u));

    memset(outbuf, 0xAAu, sizeof outbuf);
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_TIMER_QUERY, (const uint8_t[]){ PIN }, 1u));
    for (i = 0u; i < 6u; i++) {
        TEST_ASSERT_EQUAL_UINT8(0u, outbuf[i]);
    }
}

static void test_rearming_with_the_other_level_flips_the_revert_level(void)
{
    uint8_t p[1] = { PIN };
    uint32_t remaining;

    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 0u, 1000u));
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_TIMER_QUERY, p, 1u));
    TEST_ASSERT_EQUAL_UINT8(0u, outbuf[1]);      /* held low */

    tfw_mock_advance(500u);
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 1000u));
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());
    TEST_ASSERT_EQUAL_UINT8(1u, tfw_sched_active());

    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_TIMER_QUERY, p, 1u));
    TEST_ASSERT_EQUAL_UINT8(1u, outbuf[0]);      /* active */
    TEST_ASSERT_EQUAL_UINT8(1u, outbuf[1]);      /* held high now */
    remaining = (uint32_t)outbuf[2] | ((uint32_t)outbuf[3] << 8)
              | ((uint32_t)outbuf[4] << 16) | ((uint32_t)outbuf[5] << 24);
    TEST_ASSERT_EQUAL_UINT32(1000u, remaining);

    tfw_mock_advance(999u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());

    tfw_mock_advance(1u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());    /* reverts low, not high */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());

    /* The mirror: armed high, re-armed low, reverts high. */
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 1000u));
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 0u, 1000u));
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());
    tfw_mock_advance(1000u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());
}

static void test_rearming_to_a_shorter_duration_shortens_the_deadline(void)
{
    uint8_t p[1] = { PIN };
    uint32_t remaining;

    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 5000u));
    tfw_mock_advance(100u);
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PIN, 1u, 200u));

    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_TIMER_QUERY, p, 1u));
    remaining = (uint32_t)outbuf[2] | ((uint32_t)outbuf[3] << 8)
              | ((uint32_t)outbuf[4] << 16) | ((uint32_t)outbuf[5] << 24);
    TEST_ASSERT_EQUAL_UINT32(200u, remaining);

    tfw_mock_advance(199u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(1u, level_now());

    tfw_mock_advance(1u);
    tfw_sched_poll();
    TEST_ASSERT_EQUAL_UINT8(0u, level_now());    /* the shorter deadline won */
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());
}

static tfw_status_t pwm_write(uint8_t pin, uint8_t duty)
{
    return run(TFW_CMD_PWM_WRITE, (const uint8_t[]){ pin, duty }, 2u);
}

static tfw_status_t tone(uint16_t hz)
{
    return run(TFW_CMD_TONE, (const uint8_t[]){ TONE_PIN, (uint8_t)hz, (uint8_t)(hz >> 8) }, 3u);
}

static uint8_t pwm_connected(void)
{
    return tfw_mock_pwm_connected(TFW_ADDR_TCCR1A, COM1A1_BIT);
}

/* The compare unit's level is set to the complement of the one expected, so a
 * pin the unit still drives reads wrong at every check. */
static void check_portb_level(uint8_t bit, uint8_t level)
{
    tfw_mock_compare_level(TFW_ADDR_PINB, bit, (uint8_t)!level);
    TEST_ASSERT_EQUAL_UINT8(level, tfw_mock_pin_level(TFW_ADDR_PINB, bit));
}

/* The hold of 1000 ms armed at time 0 on a PORTB pin: held to the last
 * millisecond, then reverted. */
static void check_hold_reverts_on_time(uint8_t bit, uint8_t level)
{
    check_portb_level(bit, level);
    tfw_mock_set_millis(999u);
    tfw_sched_poll();
    check_portb_level(bit, level);
    tfw_mock_set_millis(1000u);
    tfw_sched_poll();
    check_portb_level(bit, (uint8_t)!level);
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());
}

static void test_a_hold_on_a_pin_under_pwm_disconnects_it_and_reverts_on_time(void)
{
    uint8_t level;

    tfw_mock_pwm_pin(TFW_ADDR_TCCR1A, COM1A1_BIT, TFW_ADDR_PINB, PWM_BIT);
    for (level = 0u; level <= 1u; level++) {
        tfw_mock_set_millis(0u);
        TEST_ASSERT_EQUAL(TFW_OK, pwm_write(PWM_PIN, 128u));
        TEST_ASSERT_TRUE(pwm_connected());
        TEST_ASSERT_EQUAL(TFW_OK, timer_set(PWM_PIN, level, 1000u));
        TEST_ASSERT_FALSE(pwm_connected());
        check_hold_reverts_on_time(PWM_BIT, level);
    }
}

/* Refused before any HAL call: no compare unit is written or stopped, and a mode
 * write the HAL would refuse is armed and still pending afterwards. */
static void test_pwm_write_on_an_armed_pin_is_busy_and_the_pin_reverts_on_time(void)
{
    tfw_mock_pwm_pin(TFW_ADDR_TCCR1A, COM1A1_BIT, TFW_ADDR_PINB, PWM_BIT);
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PWM_PIN, 1u, 1000u));
    tfw_mock_gpio_mode_fails_once(TFW_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(TFW_ERR_BUSY, pwm_write(PWM_PIN, 128u));
    TEST_ASSERT_EQUAL(TFW_ERR_BUSY, pwm_write(PWM_PIN, 0u));
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_mock_pwm_calls());
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT,
                      run(TFW_CMD_PIN_MODE, (const uint8_t[]){ PIN, 1u }, 2u));
    TEST_ASSERT_FALSE(pwm_connected());
    check_hold_reverts_on_time(PWM_BIT, 1u);
}

static void test_a_hold_on_the_tone_pin_stops_the_tone_and_reverts_on_time(void)
{
    uint8_t level;

    for (level = 0u; level <= 1u; level++) {
        tfw_mock_set_millis(0u);
        TEST_ASSERT_EQUAL(TFW_OK, tone(1000u));
        TEST_ASSERT_EQUAL(TFW_OK, timer_set(TONE_PIN, level, 1000u));
        TEST_ASSERT_EQUAL_UINT16(0u, tfw_mock_tone_hz());
        check_hold_reverts_on_time(TONE_BIT, level);
    }
}

static void test_tone_on_an_armed_pin_is_busy_and_the_pin_reverts_on_time(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(TONE_PIN, 1u, 1000u));
    TEST_ASSERT_EQUAL(TFW_ERR_BUSY, tone(1000u));
    TEST_ASSERT_EQUAL(TFW_ERR_BUSY, tone(1u));
    TEST_ASSERT_EQUAL(TFW_ERR_BUSY, tone(0u));
    TEST_ASSERT_EQUAL_UINT16(0u, tfw_mock_tone_hz());
    check_hold_reverts_on_time(TONE_BIT, 1u);
}

/* On the HALs other than AVR's a stop drives the pin low, under the hold. */
static void test_no_tone_on_an_armed_tone_pin_is_ok_and_reaches_no_hal(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, tone(1000u));
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(TONE_PIN, 1u, 1000u));
    tfw_mock_tone_stop_fails(TFW_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(TFW_OK, run(TFW_CMD_NO_TONE, NULL, 0u));
    check_hold_reverts_on_time(TONE_BIT, 1u);
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, run(TFW_CMD_NO_TONE, NULL, 0u));
}

static void test_a_hold_whose_disconnect_the_hal_refuses_arms_nothing(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, pwm_write(PWM_PIN, 128u));
    tfw_mock_pwm_fails(TFW_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, timer_set(PWM_PIN, 1u, 1000u));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_writer_len(&w));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());
    TEST_ASSERT_TRUE(pwm_connected());

    TEST_ASSERT_EQUAL(TFW_OK, tone(1000u));
    tfw_mock_tone_stop_fails(TFW_ERR_INTERNAL);
    TEST_ASSERT_EQUAL(TFW_ERR_INTERNAL, timer_set(TONE_PIN, 1u, 1000u));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_writer_len(&w));
    TEST_ASSERT_EQUAL_UINT8(0u, tfw_sched_active());
    TEST_ASSERT_EQUAL_UINT16(1000u, tfw_mock_tone_hz());

    /* Both pins are still recorded as taken: once the HAL answers, so does
     * the hold, through the same two stops. */
    tfw_mock_pwm_fails(TFW_OK);
    tfw_mock_tone_stop_fails(TFW_OK);
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PWM_PIN, 1u, 1000u));
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(TONE_PIN, 1u, 1000u));
    TEST_ASSERT_FALSE(pwm_connected());
    TEST_ASSERT_EQUAL_UINT16(0u, tfw_mock_tone_hz());
}

static void test_a_hold_on_a_pin_never_under_pwm_calls_no_stop(void)
{
    tfw_mock_pwm_fails(TFW_ERR_TIMEOUT);
    tfw_mock_tone_stop_fails(TFW_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PWM_PIN, 1u, 1000u));
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PWM_PIN, 1u, 1000u));
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(TONE_PIN, 1u, 1000u));
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(TONE_PIN, 1u, 1000u));

    /* Nor does a re-arm of a hold that took its pin from PWM. */
    tfw_mock_pwm_fails(TFW_OK);
    tfw_sched_init();
    TEST_ASSERT_EQUAL(TFW_OK, pwm_write(PWM_PIN, 128u));
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PWM_PIN, 1u, 1000u));
    tfw_mock_pwm_fails(TFW_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PWM_PIN, 1u, 1000u));
}

/* PWM_WRITE connects the unit before the mode write, and disconnects it when
 * that write fails: the pin is free again, so the hold calls no stop. */
static void test_a_hold_after_a_pwm_write_whose_mode_write_failed_calls_no_stop(void)
{
    uint32_t calls;

    tfw_mock_gpio_mode_fails_once(TFW_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, pwm_write(PWM_PIN, 128u));
    TEST_ASSERT_FALSE(pwm_connected());
    calls = tfw_mock_pwm_calls();
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PWM_PIN, 1u, 1000u));
    TEST_ASSERT_EQUAL_UINT32(calls, tfw_mock_pwm_calls());
}

/* A PWM_WRITE of 0 the HAL refuses leaves the unit driving the pin, so the hold
 * still has a unit to stop. */
static void test_a_hold_after_a_pwm_stop_that_failed_stops_the_unit(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, pwm_write(PWM_PIN, 128u));
    tfw_mock_pwm_fails(TFW_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL(TFW_ERR_TIMEOUT, pwm_write(PWM_PIN, 0u));
    TEST_ASSERT_TRUE(pwm_connected());
    tfw_mock_pwm_fails(TFW_OK);
    TEST_ASSERT_EQUAL(TFW_OK, timer_set(PWM_PIN, 1u, 1000u));
    TEST_ASSERT_FALSE(pwm_connected());
}

static void test_pwm_and_tone_are_accepted_again_after_the_revert(void)
{
    uint8_t cancel;

    for (cancel = 0u; cancel <= 1u; cancel++) {
        TEST_ASSERT_EQUAL(TFW_OK, timer_set(PWM_PIN, 1u, 1000u));
        TEST_ASSERT_EQUAL(TFW_OK, timer_set(TONE_PIN, 1u, 1000u));
        TEST_ASSERT_EQUAL(TFW_ERR_BUSY, pwm_write(PWM_PIN, 128u));
        TEST_ASSERT_EQUAL(TFW_ERR_BUSY, tone(1000u));
        if (cancel) {
            TEST_ASSERT_EQUAL(TFW_OK,
                run(TFW_CMD_TIMER_CANCEL, (const uint8_t[]){ PWM_PIN, 0u }, 2u));
            TEST_ASSERT_EQUAL(TFW_OK,
                run(TFW_CMD_TIMER_CANCEL, (const uint8_t[]){ TONE_PIN, 0u }, 2u));
        } else {
            tfw_mock_advance(1000u);
            tfw_sched_poll();
        }
        TEST_ASSERT_EQUAL(TFW_OK, pwm_write(PWM_PIN, 128u));
        TEST_ASSERT_TRUE(pwm_connected());
        TEST_ASSERT_EQUAL(TFW_OK, tone(1000u));
        TEST_ASSERT_EQUAL_UINT16(1000u, tfw_mock_tone_hz());
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_timed_pin_reverts_without_the_host);
    RUN_TEST(test_a_timed_low_reverts_high);
    RUN_TEST(test_a_deadline_across_the_millisecond_wrap_is_honoured);
    RUN_TEST(test_rearming_a_pin_extends_it_and_does_not_consume_a_slot);
    RUN_TEST(test_a_duration_past_the_signed_bound_is_refused);
    RUN_TEST(test_a_reserved_pin_cannot_be_scheduled);
    RUN_TEST(test_cancel_can_leave_the_pin_or_apply_the_final_level);
    RUN_TEST(test_cancel_refuses_an_apply_final_above_one);
    RUN_TEST(test_query_reports_the_remaining_time);
    RUN_TEST(test_query_clamps_an_overdue_deadline_to_zero);
    RUN_TEST(test_independent_deadlines_fire_independently);
    RUN_TEST(test_a_revert_the_hal_refuses_keeps_the_timer_and_the_next_sweep_retries);
    RUN_TEST(test_a_revert_refused_past_2_31_ms_is_still_retried);
    RUN_TEST(test_timer_set_refuses_a_level_above_one_and_a_zero_duration);
    RUN_TEST(test_timer_set_accepts_the_maximum_duration_and_refuses_one_past_it);
    RUN_TEST(test_a_full_table_refuses_a_new_pin_with_no_slot);
    RUN_TEST(test_cancel_and_query_of_an_unarmed_pin);
    RUN_TEST(test_rearming_with_the_other_level_flips_the_revert_level);
    RUN_TEST(test_rearming_to_a_shorter_duration_shortens_the_deadline);
    RUN_TEST(test_a_hold_on_a_pin_under_pwm_disconnects_it_and_reverts_on_time);
    RUN_TEST(test_pwm_write_on_an_armed_pin_is_busy_and_the_pin_reverts_on_time);
    RUN_TEST(test_a_hold_on_the_tone_pin_stops_the_tone_and_reverts_on_time);
    RUN_TEST(test_tone_on_an_armed_pin_is_busy_and_the_pin_reverts_on_time);
    RUN_TEST(test_no_tone_on_an_armed_tone_pin_is_ok_and_reaches_no_hal);
    RUN_TEST(test_a_hold_whose_disconnect_the_hal_refuses_arms_nothing);
    RUN_TEST(test_a_hold_on_a_pin_never_under_pwm_calls_no_stop);
    RUN_TEST(test_a_hold_after_a_pwm_write_whose_mode_write_failed_calls_no_stop);
    RUN_TEST(test_a_hold_after_a_pwm_stop_that_failed_stops_the_unit);
    RUN_TEST(test_pwm_and_tone_are_accepted_again_after_the_revert);
    return UNITY_END();
}
