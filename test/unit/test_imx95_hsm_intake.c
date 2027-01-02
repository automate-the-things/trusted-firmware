/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The i.MX 95 port's signal intake (src/hal/cortex-m/imx95/hsm_intake.c; #50
 * slice 10) through the superloop's pass (src/core/hsm_loop.c): each event is
 * injected as the hardware would bring it, S1 as the System Manager's
 * notification header, S5 as the pin's interrupt, S2 as an event the model's
 * enclave answers hsm_get_event with, and the loop is seen raising its signal
 * on the engine. The engine is stubbed to record the signals.
 *
 * Every id and the event layout below are test values: the board's are zero
 * until IMX95SRM, IMX95RM and imx-secure-enclave name them (board_profile.h).
 * S2 by polling is architecture question 6 (a), unconfirmed until the slice 10
 * bench test.
 */

#include <string.h>

#include "unity.h"
#include "imx95_model.h"
#include "core/hsm.h"
#include "core/hsm_cmd.h"
#include "core/hsm_loop.h"
#include "core/hsm_port.h"
#include "tfw/hal.h"
#include "hsm_intake.h"
#include "scmi.h"

#define ELE      0x60200000u
#define ELE_MSGS 8u
#define EVT_CMD  0x9Au
#define S1_PROTO 0x80u
#define S1_MSG   0x05u
#define S2_EVENT 0x0000A5A5u

#define HDR(type, proto, msg) (((uint32_t)(proto) << 10) | ((uint32_t)(type) << 8) | (msg))

/* A two-word request; a six-word response, its count in word 2, events from
 * word 3, as test_imx95_ele_mu's evt6. */
static const struct tfw_ele_event_layout evt6 = { EVT_CMD, 2u, 6u, 1u, 2u, 3u };

static struct tfw_imx95_model           *m;
static struct tfw_ele_chan               ele;
static struct tfw_ele_event_layout       evt;
static struct tfw_imx95_hsm_intake_ids   ids;
static struct tfw_imx95_hsm_intake       in;

/* The engine, stubbed: the signals the loop raised. */
static tfw_hsm_t engine;
static uint8_t   raised[8];
static uint32_t  n_raised;

tfw_hsm_t *tfw_hsm_cmd_engine(uint32_t now)
{
    (void)now;
    return &engine;
}

void tfw_hsm_signal(tfw_hsm_t *h, uint8_t signal, uint32_t now)
{
    (void)now;
    TEST_ASSERT_EQUAL_PTR(&engine, h);
    if (n_raised < sizeof raised) {
        raised[n_raised] = signal;
    }
    n_raised++;
}

tfw_ms_t tfw_hal_millis(void)
{
    return 0u;
}

/* The port's sense on the test's state and ids, as hsm_port.c's on the
 * board's. */
uint8_t tfw_hsm_port_sense(void)
{
    return (uint8_t)(tfw_imx95_hsm_intake_sense(&in) |
                     tfw_imx95_hsm_poll(&in, &ele, &evt, &ids, 1u));
}

/* The enclave: SESSION_OPEN answered with a fresh handle, hsm_get_event with
 * `events`, `fail_status` in place of success to request `fail_at`, and to
 * request `late_at` all but the header 50 reads past the client's bound. */
static uint32_t ele_cmd[ELE_MSGS];
static uint32_t ele_w1[ELE_MSGS];
static uint32_t ele_n;
static uint32_t fail_at;
static uint32_t fail_status;
static uint32_t late_at;
static uint32_t events[2];
static uint32_t n_events;

static void enclave(struct tfw_imx95_model *mm)
{
    uint32_t cmd = (mm->ele.req[0] >> 16) & 0xFFu;
    uint32_t n   = cmd == TFW_ELE_SESSION_OPEN ? TFW_ELE_SESSION_OPEN_RSP_WORDS : 6u;

    if (ele_n < ELE_MSGS) {
        ele_cmd[ele_n] = cmd;
        ele_w1[ele_n]  = mm->ele.req[1];
    }
    ele_n++;
    mm->ele.req_len = 0u;
    mm->ele.rsp_pos = 0u;
    if (ele_n == late_at) {
        mm->ele.late_word  = 1u;
        mm->ele.late_reads = TFW_IMX95_ELE_POLLS + 50u;
    }
    mm->ele.rsp[0]  = 0xE1000006u | (cmd << 16) | (n << 8);
    mm->ele.rsp[1]  = (ele_n == fail_at) ? fail_status : 0xD6u;
    if (cmd == TFW_ELE_SESSION_OPEN) {
        mm->ele.rsp[2] = 0x100u + ele_n;   /* the session handle */
    } else {
        mm->ele.rsp[2] = n_events;
        mm->ele.rsp[3] = events[0];
        mm->ele.rsp[4] = events[1];
        mm->ele.rsp[5] = 0u;              /* the CRC word's place */
    }
    mm->ele.rsp_len = n;
}

void setUp(void)
{
    tfw_ele_init();
    tfw_imx95_model_reset();
    m = tfw_imx95_model_get();
    m->ele.mu_base = ELE;
    m->ele.par     = 0x00000408u;   /* 8 transmit registers, 4 receive */
    m->ele.enclave = enclave;
    ele.mu = ELE;
    evt    = evt6;
    ids.s1_proto = S1_PROTO;
    ids.s1_msg   = S1_MSG;
    ids.s2_event = S2_EVENT;
    memset(&in, 0, sizeof in);
    memset(raised, 0, sizeof raised);
    n_raised = 0u;
    memset(ele_cmd, 0, sizeof ele_cmd);
    memset(ele_w1, 0, sizeof ele_w1);
    ele_n       = 0u;
    fail_at     = 0u;
    fail_status = 0u;
    late_at     = 0u;
    n_events    = 0u;
    events[0]   = 0u;
    events[1]   = 0u;
    tfw_hsm_loop_reset();
}

void tearDown(void)
{
}

/* S2 off, so only the interrupts' events are in play. */
static void no_s2(void)
{
    ids.s2_event = 0u;
}

static void test_s1_notification_raises_the_tamper_signal_once(void)
{
    no_s2();
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG));
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_TAMPER_PIN, raised[0]);
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);   /* one notification, one edge */
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG));
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_TAMPER_PIN, raised[1]);
}

static void test_s1_back_to_back_notifications_raise_two_signals(void)
{
    no_s2();
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG));
    tfw_hsm_loop_poll();
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG));
    tfw_hsm_loop_poll();   /* the second arrives while the first is high */
    tfw_hsm_loop_poll();
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_TAMPER_PIN, raised[0]);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_TAMPER_PIN, raised[1]);
}

static void test_s1_takes_only_its_own_notification(void)
{
    no_s2();
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_DELAYED_RESP, S1_PROTO, S1_MSG));
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO + 1u, S1_MSG));
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG + 1u));
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(0u, n_raised);
}

static void test_s1_takes_no_command_with_its_protocol_and_message(void)
{
    no_s2();
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_COMMAND, S1_PROTO, S1_MSG));
    tfw_imx95_hsm_notified(&in, &ids, HDR(1u, S1_PROTO, S1_MSG));
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(0u, n_raised);
    /* a notification with a token in the header is still the S1 one */
    tfw_imx95_hsm_notified(&in, &ids,
                           (0x2A5u << 18) | HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG));
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_TAMPER_PIN, raised[0]);
}

static void test_s1_with_its_protocol_unknown_takes_nothing(void)
{
    no_s2();
    ids.s1_proto = 0u;
    ids.s1_msg   = 0u;
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, 0u, 0u));
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(0u, n_raised);
}

/* A message id of 0 is unknown, as a protocol id of 0 is (hsm_intake.h,
 * board_profile.h): with S1's protocol known and its message not, a
 * notification of that protocol with message 0 is not S1. */
static void test_s1_with_its_message_unknown_takes_nothing(void)
{
    no_s2();
    ids.s1_msg = 0u;
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, 0u));
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(0u, n_raised);
    TEST_ASSERT_EQUAL_UINT32(0u, in.s1_seen);
}

/* The S1 and S5 counters are compared for a change, not an order: carried
 * from 0xFFFFFFFF to 0 each is still one tamper or hotplug edge. */
static void test_s1_and_s5_counters_raise_across_their_wrap(void)
{
    no_s2();
    in.s1_seen = 0xFFFFFFFFu;
    in.s1_last = 0xFFFFFFFFu;
    in.s5_seen = 0xFFFFFFFFu;
    in.s5_last = 0xFFFFFFFFu;
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG));
    tfw_imx95_hsm_pin(&in);
    TEST_ASSERT_EQUAL_HEX32(0u, in.s1_seen);   /* the wrap */
    TEST_ASSERT_EQUAL_HEX32(0u, in.s5_seen);
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_TAMPER_PIN, raised[0]);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_HOTPLUG, raised[1]);
    tfw_hsm_loop_poll();
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
}

/* The S1 counter is taken in whole: two notifications that pile up before a
 * pass are one tamper edge, and no later pass raises another for the second. */
static void test_s1_notifications_taken_on_one_pass_are_one_edge(void)
{
    no_s2();
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG));
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG));
    tfw_hsm_loop_poll();
    tfw_hsm_loop_poll();
    tfw_hsm_loop_poll();
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_TAMPER_PIN, raised[0]);
}

/* The S5 counter is taken in whole too: two pins that arrive while HOTPLUG is
 * high are one more edge on the deferred pass, not one per pin. */
static void test_s5_pins_taken_while_high_are_one_more_edge(void)
{
    no_s2();
    tfw_imx95_hsm_pin(&in);
    tfw_hsm_loop_poll();
    tfw_imx95_hsm_pin(&in);
    tfw_imx95_hsm_pin(&in);
    tfw_hsm_loop_poll();   /* the deferred pass: HOTPLUG was high */
    tfw_hsm_loop_poll();
    tfw_hsm_loop_poll();
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_HOTPLUG, raised[0]);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_HOTPLUG, raised[1]);
}

static void test_s5_pin_raises_the_hotplug_signal_once(void)
{
    no_s2();
    tfw_imx95_hsm_pin(&in);
    tfw_imx95_hsm_pin(&in);   /* two before the pass are one edge */
    tfw_hsm_loop_poll();
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_HOTPLUG, raised[0]);
}

static void test_s5_back_to_back_pins_raise_two_signals(void)
{
    no_s2();
    tfw_imx95_hsm_pin(&in);
    tfw_hsm_loop_poll();
    tfw_imx95_hsm_pin(&in);
    tfw_hsm_loop_poll();   /* the second arrives while the first is high */
    tfw_hsm_loop_poll();
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_HOTPLUG, raised[0]);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_HOTPLUG, raised[1]);
}

static void test_s1_and_s5_in_one_pass_raise_both(void)
{
    no_s2();
    tfw_imx95_hsm_pin(&in);
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG));
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_TAMPER_PIN, raised[0]);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_HOTPLUG, raised[1]);
}

/* Each signal defers only on its own bit: an S5 pin that arrives while S1 is
 * high (and an S1 while S5 is high) is raised on the very pass it arrives,
 * not one pass later. */
static void test_one_signal_held_high_does_not_delay_the_other(void)
{
    no_s2();
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG));
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_TAMPER_PIN, raised[0]);
    tfw_imx95_hsm_pin(&in);
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_HOTPLUG, raised[1]);

    setUp();
    no_s2();
    tfw_imx95_hsm_pin(&in);
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_HOTPLUG, raised[0]);
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG));
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_TAMPER_PIN, raised[1]);
}

static void test_one_s1_and_one_s5_stay_one_edge_each_over_later_passes(void)
{
    no_s2();
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG));
    tfw_imx95_hsm_pin(&in);
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    tfw_hsm_loop_poll();
    tfw_hsm_loop_poll();
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);   /* counters taken in: no re-raise */
}

static void test_s2_event_raises_the_ahab_signal_on_one_session(void)
{
    events[0] = 0x11u;
    events[1] = S2_EVENT;
    n_events  = 2u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_AHAB_FAILURE, raised[0]);
    TEST_ASSERT_EQUAL_UINT32(2u, ele_n);
    TEST_ASSERT_EQUAL_HEX32(TFW_ELE_SESSION_OPEN, ele_cmd[0]);
    TEST_ASSERT_EQUAL_HEX32(EVT_CMD, ele_cmd[1]);
    TEST_ASSERT_EQUAL_HEX32(0x101u, ele_w1[1]);   /* the session opened */
    n_events = 0u;
    tfw_hsm_loop_poll();                          /* the event drained */
    events[0] = S2_EVENT;
    n_events  = 1u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT32(4u, ele_n);          /* no second SESSION_OPEN */
    TEST_ASSERT_EQUAL_HEX32(0x101u, ele_w1[3]);
}

/* Pins the header's "late, but never lost" for S2: an AHAB event fetched
 * on the pass right after another is one more edge, raised one pass late,
 * not folded into the first (hsm_get_event has drained it already). */
static void test_s2_back_to_back_events_raise_two_signals(void)
{
    events[0] = S2_EVENT;
    n_events  = 1u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    tfw_hsm_loop_poll();                          /* a second event: deferred */
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    n_events = 0u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_AHAB_FAILURE, raised[1]);
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT32(5u, ele_n);          /* one SESSION_OPEN, four get_events */
}

/* Pins that a deferred S2 event is still raised on a pass whose get_event
 * the enclave refuses: the event was fetched already, the refusal is not
 * a reason to drop it, and a refusal other than a lost session keeps it. */
static void test_s2_a_deferred_event_survives_a_refused_fetch(void)
{
    events[0] = S2_EVENT;
    n_events  = 1u;
    tfw_hsm_loop_poll();
    tfw_hsm_loop_poll();                          /* a second event: deferred */
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    fail_at     = 4u;                             /* pass 3's get_event */
    fail_status = 0x00000029u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_AHAB_FAILURE, raised[1]);
    TEST_ASSERT_EQUAL_HEX32(0x101u, in.session);
}

/* Pins that an S2 event deferred one pass is raised when the get_event that
 * follows loses the session, and that the refused re-open after it clears
 * the edge: the next S2 event, fetched on the session opened after that, is
 * raised on its own pass and not deferred again. */
static void test_s2_a_deferred_event_survives_a_lost_session_and_a_refused_reopen(void)
{
    events[0] = S2_EVENT;
    n_events  = 1u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    tfw_hsm_loop_poll();                          /* a second event: deferred */
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    fail_at     = 4u;                             /* pass 3's get_event */
    fail_status = 0x00000729u;                    /* failure, unknown handle */
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_AHAB_FAILURE, raised[1]);
    TEST_ASSERT_EQUAL_HEX32(0u, in.session);
    fail_at     = 5u;                             /* pass 4's SESSION_OPEN */
    fail_status = 0x00000029u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT32(5u, ele_n);
    TEST_ASSERT_EQUAL_HEX32(0u, in.session);
    tfw_hsm_loop_poll();                          /* opened, the event fetched */
    TEST_ASSERT_EQUAL_UINT32(3u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_AHAB_FAILURE, raised[2]);
    TEST_ASSERT_EQUAL_UINT32(7u, ele_n);
    TEST_ASSERT_EQUAL_HEX32(TFW_ELE_SESSION_OPEN, ele_cmd[5]);
    TEST_ASSERT_EQUAL_HEX32(0x106u, in.session);
}

/* Pins hsm_intake.h's "several in one batch are one edge": two S2 events in
 * one get_event batch raise the AHAB signal once, with nothing deferred. */
static void test_s2_two_events_in_one_batch_are_one_edge(void)
{
    events[0] = S2_EVENT;
    events[1] = S2_EVENT;
    n_events  = 2u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    n_events = 0u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
}

/* Pins that s2_high is kept apart from the S1/S5 edge state: an S1 arriving
 * on the pass an S2 event is deferred is raised on that pass, and the
 * deferred S2 follows on the next. */
static void test_a_deferred_s2_does_not_delay_s1(void)
{
    events[0] = S2_EVENT;
    n_events  = 1u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_AHAB_FAILURE, raised[0]);
    tfw_imx95_hsm_notified(&in, &ids, HDR(TFW_SCMI_TYPE_NOTIFICATION, S1_PROTO, S1_MSG));
    tfw_hsm_loop_poll();                          /* S2 deferred, S1 not */
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_TAMPER_PIN, raised[1]);
    n_events = 0u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(3u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_AHAB_FAILURE, raised[2]);
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(3u, n_raised);
}

static void test_s2_other_events_raise_nothing(void)
{
    events[0] = 0x11u;
    events[1] = 0x22u;
    n_events  = 2u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(0u, n_raised);
    TEST_ASSERT_EQUAL_UINT32(2u, ele_n);
}

static void test_s2_event_ahead_of_another_in_one_batch_raises_the_ahab_signal(void)
{
    events[0] = S2_EVENT;
    events[1] = 0x11u;
    n_events  = 2u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_AHAB_FAILURE, raised[0]);
    TEST_ASSERT_EQUAL_UINT32(2u, ele_n);          /* one SESSION_OPEN, one get-event */
    n_events = 0u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);       /* one event, one edge */
}

static void test_s2_session_the_enclave_lost_is_opened_again(void)
{
    fail_at     = 2u;            /* the first hsm_get_event */
    fail_status = 0x00000729u;   /* failure, unknown handle */
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(0u, n_raised);
    TEST_ASSERT_EQUAL_UINT32(0u, in.session);
    events[0] = S2_EVENT;
    n_events  = 1u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(4u, ele_n);
    TEST_ASSERT_EQUAL_HEX32(TFW_ELE_SESSION_OPEN, ele_cmd[2]);
    TEST_ASSERT_EQUAL_HEX32(0x103u, ele_w1[3]);
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_AHAB_FAILURE, raised[0]);
}

static void test_s2_refused_session_is_retried_and_nothing_polled(void)
{
    fail_at     = 1u;
    fail_status = 0x00000029u;
    events[0]   = S2_EVENT;
    n_events    = 1u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(0u, n_raised);
    TEST_ASSERT_EQUAL_UINT32(1u, ele_n);
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_HEX32(TFW_ELE_SESSION_OPEN, ele_cmd[1]);
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
}

static void test_s2_other_refusal_keeps_the_session(void)
{
    fail_at     = 2u;
    fail_status = 0x00000029u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_HEX32(0x101u, in.session);
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(3u, ele_n);
    TEST_ASSERT_EQUAL_HEX32(EVT_CMD, ele_cmd[2]);
}

/* Pins that a refused hsm_get_event ends the AHAB edge even with nothing
 * pending: after an S2 raised on pass 1 and a refused fetch on pass 2 (the
 * session kept), the S2 fetched on pass 3 is raised on that pass, not
 * deferred as if the bit were still high. */
static void test_s2_a_refused_fetch_lowers_the_ahab_signal_for_the_next_event(void)
{
    events[0] = S2_EVENT;
    n_events  = 1u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    fail_at     = 3u;                             /* pass 2's get_event */
    fail_status = 0x00000029u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    TEST_ASSERT_EQUAL_HEX32(0x101u, in.session);  /* kept */
    tfw_hsm_loop_poll();                          /* the next S2: its own pass */
    TEST_ASSERT_EQUAL_UINT32(2u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_AHAB_FAILURE, raised[1]);
    TEST_ASSERT_EQUAL_UINT32(4u, ele_n);          /* one SESSION_OPEN, three get_events */
}

/* The late answer is dropped, not read as the next hsm_get_event's: one signal,
 * from the second. */
static void test_s2_a_late_get_event_raises_nothing_and_keeps_the_session(void)
{
    events[0] = S2_EVENT;
    n_events  = 1u;
    late_at   = 2u;                               /* the first hsm_get_event */
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(0u, n_raised);
    TEST_ASSERT_EQUAL_HEX32(0x101u, in.session);  /* a timeout keeps it */
    TEST_ASSERT_EQUAL_UINT32(2u, ele_n);
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(3u, ele_n);
    TEST_ASSERT_EQUAL_HEX32(EVT_CMD, ele_cmd[2]); /* no second SESSION_OPEN */
    TEST_ASSERT_EQUAL_HEX32(0x101u, ele_w1[2]);
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
    TEST_ASSERT_EQUAL_UINT8(TFW_HSM_SIG_AHAB_FAILURE, raised[0]);
}

static void test_s2_a_late_session_open_is_opened_again_and_nothing_polled(void)
{
    events[0] = S2_EVENT;
    n_events  = 1u;
    late_at   = 1u;                               /* the first SESSION_OPEN */
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(1u, ele_n);
    TEST_ASSERT_EQUAL_HEX32(0u, in.session);
    TEST_ASSERT_EQUAL_UINT32(0u, n_raised);
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_HEX32(TFW_ELE_SESSION_OPEN, ele_cmd[1]);
    TEST_ASSERT_EQUAL_HEX32(EVT_CMD, ele_cmd[2]);
    TEST_ASSERT_EQUAL_HEX32(0x102u, ele_w1[2]);
    TEST_ASSERT_EQUAL_UINT32(1u, n_raised);
}

static void test_s2_with_anything_unknown_sends_nothing(void)
{
    events[0] = S2_EVENT;
    n_events  = 1u;
    ele.mu = 0u;
    tfw_hsm_loop_poll();
    ele.mu      = ELE;
    evt.command = 0u;
    tfw_hsm_loop_poll();
    evt          = evt6;
    ids.s2_event = 0u;
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_UINT32(0u, ele_n);
    TEST_ASSERT_EQUAL_UINT32(0u, n_raised);
}

/* With the MU's base unknown (zero) the poll returns before the enclave
 * client: no register is read or written, not even at address zero, and no
 * session is taken, even with an S2 event waiting. */
static void test_s2_with_no_mu_touches_no_register(void)
{
    events[0] = S2_EVENT;
    n_events  = 1u;
    ele.mu    = 0u;
    TEST_ASSERT_EQUAL_HEX8(0x00u, tfw_imx95_hsm_poll(&in, &ele, &evt, &ids, 1u));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);
    TEST_ASSERT_EQUAL_UINT32(0u, ele_n);
    TEST_ASSERT_EQUAL_HEX32(0u, in.session);
}

/* S2's session is opened on the MU interrupt index its caller names, carried
 * in SESSION_OPEN's word 1 bits 15:8, not taken as a flag. */
static void test_s2_session_is_opened_on_the_interrupt_index_it_is_given(void)
{
    events[0] = S2_EVENT;
    n_events  = 1u;
    TEST_ASSERT_EQUAL_HEX8(0x02u, tfw_imx95_hsm_poll(&in, &ele, &evt, &ids, 3u));
    TEST_ASSERT_EQUAL_UINT32(2u, ele_n);
    TEST_ASSERT_EQUAL_HEX32(TFW_ELE_SESSION_OPEN, ele_cmd[0]);
    TEST_ASSERT_EQUAL_HEX32(0x00000300u, ele_w1[0]);   /* interrupt_idx 3 */
    TEST_ASSERT_EQUAL_HEX32(0x101u, ele_w1[1]);        /* get_event on it */
    setUp();
    tfw_hsm_loop_poll();
    TEST_ASSERT_EQUAL_HEX32(0x00000100u, ele_w1[0]);   /* the port's own 1 */
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_s1_notification_raises_the_tamper_signal_once);
    RUN_TEST(test_s1_back_to_back_notifications_raise_two_signals);
    RUN_TEST(test_s1_takes_only_its_own_notification);
    RUN_TEST(test_s1_takes_no_command_with_its_protocol_and_message);
    RUN_TEST(test_s1_with_its_protocol_unknown_takes_nothing);
    RUN_TEST(test_s1_with_its_message_unknown_takes_nothing);
    RUN_TEST(test_s1_notifications_taken_on_one_pass_are_one_edge);
    RUN_TEST(test_s1_and_s5_counters_raise_across_their_wrap);
    RUN_TEST(test_s5_pins_taken_while_high_are_one_more_edge);
    RUN_TEST(test_s5_pin_raises_the_hotplug_signal_once);
    RUN_TEST(test_s5_back_to_back_pins_raise_two_signals);
    RUN_TEST(test_s1_and_s5_in_one_pass_raise_both);
    RUN_TEST(test_one_signal_held_high_does_not_delay_the_other);
    RUN_TEST(test_one_s1_and_one_s5_stay_one_edge_each_over_later_passes);
    RUN_TEST(test_s2_event_raises_the_ahab_signal_on_one_session);
    RUN_TEST(test_s2_back_to_back_events_raise_two_signals);
    RUN_TEST(test_s2_a_deferred_event_survives_a_refused_fetch);
    RUN_TEST(test_s2_a_deferred_event_survives_a_lost_session_and_a_refused_reopen);
    RUN_TEST(test_s2_two_events_in_one_batch_are_one_edge);
    RUN_TEST(test_a_deferred_s2_does_not_delay_s1);
    RUN_TEST(test_s2_other_events_raise_nothing);
    RUN_TEST(test_s2_event_ahead_of_another_in_one_batch_raises_the_ahab_signal);
    RUN_TEST(test_s2_session_the_enclave_lost_is_opened_again);
    RUN_TEST(test_s2_refused_session_is_retried_and_nothing_polled);
    RUN_TEST(test_s2_other_refusal_keeps_the_session);
    RUN_TEST(test_s2_a_refused_fetch_lowers_the_ahab_signal_for_the_next_event);
    RUN_TEST(test_s2_a_late_get_event_raises_nothing_and_keeps_the_session);
    RUN_TEST(test_s2_a_late_session_open_is_opened_again_and_nothing_polled);
    RUN_TEST(test_s2_with_anything_unknown_sends_nothing);
    RUN_TEST(test_s2_with_no_mu_touches_no_register);
    RUN_TEST(test_s2_session_is_opened_on_the_interrupt_index_it_is_given);
    return UNITY_END();
}
