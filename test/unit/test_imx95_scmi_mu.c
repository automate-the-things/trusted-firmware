/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The SCMI shared memory channel over an MU doorbell
 * (src/hal/cortex-m/imx95/scmi_mu.c), against the register model's MU and
 * shared memory and a System Manager written here. The area's layout is
 * written out from Arm DEN0056E, section 5.1.2, Table 25, as word indexes:
 * 1 channel_status (bit 0 free, bit 1 error), 4 channel_flags, 5 length,
 * 6 message header, 7 on the payload. The MU's GCR is +0x114 (IMX95RM
 * Rev. 7, section 55.7.1.13; Linux imx-mailbox.c agrees). The wait's
 * bound is pinned as 100000 reads. No value is taken from the code under test.
 *
 * The bases are the test's: no document gives the M7 agent's MU or area
 * (docs/multi-arch/imx95-design.md question 21).
 */
#include <string.h>

#include "unity.h"
#include "imx95_model.h"
#include "scmi_mu.h"

#define MU   0x60000000u
#define SHM  0x60100000u

static struct tfw_imx95_model *m;
static struct tfw_scmi_chan chan;
static struct tfw_scmi_msg cmd, rsp;

/* What the System Manager below answers. */
static uint32_t reply_header_xor;   /* flips bits of the command's header */
static uint32_t reply_length;       /* the length word; 0 = 4 + the words */
static uint32_t reply_words[8];
static uint32_t reply_n;
static uint32_t reply_status;       /* channel_status when done */
static uint32_t seen[8];            /* the request's words 4 to 11 */

static void platform(struct tfw_imx95_model *mm)
{
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        seen[i] = mm->scmi.shm[4u + i];
    }
    mm->scmi.shm[6] ^= reply_header_xor;
    mm->scmi.shm[5] = reply_length != 0u ? reply_length : 4u + 4u * reply_n;
    for (i = 0u; i < reply_n; i++) {
        mm->scmi.shm[7u + i] = reply_words[i];
    }
    mm->scmi.shm[1] = reply_status;
}

void setUp(void)
{
    tfw_imx95_model_reset();
    m = tfw_imx95_model_get();
    m->scmi.mu_base   = MU;
    m->scmi.shm_base  = SHM;
    m->scmi.shm_words = 32u;      /* 128 bytes */
    m->scmi.shm[1]    = 0x1u;     /* free */
    m->scmi.shm[4]    = 0x1u;     /* a completion interrupt the agent must clear */
    m->scmi.platform  = platform;
    memset(&chan, 0, sizeof chan);
    chan.mu       = MU;
    chan.shm      = SHM;
    chan.shm_len  = 128u;
    chan.doorbell = 2u;
    reply_header_xor = 0u;
    reply_length     = 0u;
    reply_n          = 1u;
    reply_words[0]   = 0u;        /* SUCCESS */
    reply_status     = 0x1u;      /* free, no error */
    memset(seen, 0, sizeof seen);
    memset(&rsp, 0, sizeof rsp);
}

void tearDown(void) {}

static void test_a_command_is_laid_out_and_rung(void)
{
    tfw_scmi_clock_config_set(&cmd, 5u, 0x00030000u, 42u, 1u);
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, seen[0]);   /* flags: polled */
    TEST_ASSERT_EQUAL_HEX32(0x00000010u, seen[1]);   /* length: header + 12 */
    TEST_ASSERT_EQUAL_HEX32(0x00145007u, seen[2]);   /* header */
    TEST_ASSERT_EQUAL_HEX32(0x0000002Au, seen[3]);   /* clock_id */
    TEST_ASSERT_EQUAL_HEX32(0x00000001u, seen[4]);   /* attributes: enable */
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, seen[5]);   /* extended_config_val */
    TEST_ASSERT_EQUAL_UINT32(1u, m->scmi.rings);
    TEST_ASSERT_EQUAL_HEX32(0x4u, m->scmi.rung);     /* GCR bit 2 */
    TEST_ASSERT_EQUAL_HEX32(0x0u, m->scmi.gcr);      /* taken */
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);
}

/* The ring sets this channel's GCR bit and keeps the others, so a
 * doorbell another channel raised and the platform has not yet taken
 * is still pending after this channel rings. */
static void test_a_ring_keeps_another_channels_pending_doorbell(void)
{
    m->scmi.gcr = 0x1u;              /* doorbell 0, not taken */
    tfw_scmi_clock_rate_get(&cmd, 1u, 42u);
    reply_n        = 3u;
    reply_words[1] = 0u;
    reply_words[2] = 0u;
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(1u, m->scmi.rings);
    TEST_ASSERT_EQUAL_HEX32(0x4u, m->scmi.rung);
    TEST_ASSERT_EQUAL_HEX32(0x1u, m->scmi.gcr);
}

static void test_the_agent_marks_the_channel_busy_before_ringing(void)
{
    m->scmi.platform = NULL;
    tfw_scmi_clock_rate_get(&cmd, 1u, 42u);
    (void)tfw_scmi_xfer(&chan, &cmd, &rsp);
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_HEX32(0x0u, m->scmi.shm[1]);
    TEST_ASSERT_EQUAL_HEX32(0x4u, m->scmi.gcr);
}

static void test_a_rate_comes_back(void)
{
    uint64_t hz = 0u;

    tfw_scmi_clock_rate_get(&cmd, 7u, 42u);
    reply_n        = 3u;
    reply_words[1] = 0x016E3600u;   /* 24 MHz */
    reply_words[2] = 0x00000000u;
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
    TEST_ASSERT_EQUAL_HEX32(0x001C5006u, rsp.header);
    TEST_ASSERT_EQUAL_UINT32(12u, rsp.len);
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_clock_rate(&rsp, &hz));
    TEST_ASSERT_TRUE(hz == 24000000u);
}

static void test_a_status_reaches_the_caller(void)
{
    tfw_scmi_power_state_set(&cmd, 3u, 7u, TFW_SCMI_POWER_ON);
    reply_words[0] = 0xFFFFFFFDu;   /* DENIED, -3 */
    TEST_ASSERT_EQUAL_INT32(-3, tfw_scmi_xfer(&chan, &cmd, &rsp));
}

/* SYSTEM_POWER_STATE_SET in the model's shared memory (DEN0056E section 4.4;
 * the area's layout section 5.1.2, Table 25). */
static void test_a_system_power_state_set_is_laid_out(void)
{
    tfw_scmi_system_power_state_set(&cmd, 6u, TFW_SCMI_SYSTEM_FORCEFUL, TFW_SCMI_SYSTEM_COLD_RESET);
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, seen[0]);   /* flags: polled */
    TEST_ASSERT_EQUAL_HEX32(0x0000000Cu, seen[1]);   /* length: header + 8 */
    TEST_ASSERT_EQUAL_HEX32(0x00184803u, seen[2]);   /* header: token 6, 0x12, 0x3 */
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, seen[3]);   /* flags: forceful */
    TEST_ASSERT_EQUAL_HEX32(0x00000001u, seen[4]);   /* system_state: cold reset */
    TEST_ASSERT_EQUAL_UINT32(1u, m->scmi.rings);
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);
}

/* Each status the platform may answer reaches the caller as this firmware's. */
static void test_a_system_power_status_reaches_the_caller(void)
{
    static const uint32_t words[5]    = { 0x00000000u, 0xFFFFFFFEu, 0xFFFFFFFFu, 0xFFFFFFFDu, 0xFFFFFFF4u };
    static const tfw_status_t want[5] = { TFW_OK, TFW_ERR_RANGE, TFW_ERR_UNSUPPORTED,
                                          TFW_ERR_PROTECTED_REGION, TFW_ERR_INTERNAL };
    uint32_t i;

    for (i = 0u; i < 5u; i++) {
        tfw_scmi_system_power_state_set(&cmd, i, TFW_SCMI_SYSTEM_GRACEFUL, TFW_SCMI_SYSTEM_SHUTDOWN);
        reply_words[0] = words[i];
        TEST_ASSERT_EQUAL_INT(want[i], tfw_scmi_system_power_status(tfw_scmi_xfer(&chan, &cmd, &rsp)));
    }
}

static void test_a_wrong_token_is_refused(void)
{
    tfw_scmi_reset(&cmd, 3u, 1u, TFW_SCMI_RESET_AUTONOMOUS, TFW_SCMI_RESET_COLD);
    reply_header_xor = 0x00040000u;   /* token 3 becomes 2 */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_HEADER, tfw_scmi_xfer(&chan, &cmd, &rsp));
}

static void test_a_wrong_protocol_is_refused(void)
{
    tfw_scmi_reset(&cmd, 3u, 1u, TFW_SCMI_RESET_AUTONOMOUS, TFW_SCMI_RESET_COLD);
    reply_header_xor = 0x00000400u;   /* protocol 0x16 becomes 0x17 */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_HEADER, tfw_scmi_xfer(&chan, &cmd, &rsp));
}

static void test_a_channel_busy_before_the_send_times_out_unrung(void)
{
    m->scmi.shm[1] = 0x0u;   /* never freed */
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_TIMEOUT, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(100000u, m->scmi.status_reads);
    TEST_ASSERT_EQUAL_UINT32(0u, m->scmi.rings);
    TEST_ASSERT_EQUAL_HEX32(0x0u, m->scmi.shm[6]);   /* nothing written */
}

static void test_a_channel_left_busy_after_the_send_times_out(void)
{
    m->scmi.platform = NULL;   /* the System Manager never answers */
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_TIMEOUT, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(1u + 100000u, m->scmi.status_reads);
    TEST_ASSERT_EQUAL_UINT32(1u, m->scmi.rings);
}

/* This channel's doorbell (GCR bit 2) is still raised from an earlier ring
 * the platform has not taken: the agent waits for it to drop and, when it
 * never does, gives up having written nothing and rung nothing. */
static void test_a_doorbell_still_pending_is_waited_out_unsent(void)
{
    m->scmi.gcr = 0x4u;              /* doorbell 2, not taken */
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_TIMEOUT, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(0u, m->scmi.rings);
    TEST_ASSERT_EQUAL_UINT32(1u, m->scmi.status_reads);   /* the one free check */
    TEST_ASSERT_EQUAL_HEX32(0x0u, m->scmi.shm[6]);        /* no header */
    TEST_ASSERT_EQUAL_HEX32(0x0u, m->scmi.shm[5]);        /* no length */
    TEST_ASSERT_EQUAL_HEX32(0x1u, m->scmi.shm[1]);        /* still free */
    TEST_ASSERT_EQUAL_HEX32(0x1u, m->scmi.shm[4]);        /* flags untouched */
    TEST_ASSERT_EQUAL_HEX32(0x4u, m->scmi.gcr);
    TEST_ASSERT_EQUAL_UINT32(100000u, m->scmi.gcr_reads); /* the bound, every poll */
}

static void test_a_doorbell_taken_after_several_polls_is_then_rung_once(void)
{
    m->scmi.gcr            = 0x4u;   /* doorbell 2, not yet taken */
    m->scmi.gcr_take_after = 5u;     /* the platform takes it on the fifth poll */
    tfw_scmi_clock_config_set(&cmd, 5u, 0x00030000u, 42u, 1u);
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    /* Before the take: nothing written, the channel still free. */
    TEST_ASSERT_EQUAL_UINT32(0u, m->scmi.taken_rings);
    TEST_ASSERT_EQUAL_HEX32(0x0u, m->scmi.taken_hdr);
    TEST_ASSERT_EQUAL_HEX32(0x0u, m->scmi.taken_len);
    TEST_ASSERT_EQUAL_HEX32(0x1u, m->scmi.taken_status);
    /* After it: one ring, of bit 2, with the command laid out. */
    TEST_ASSERT_EQUAL_UINT32(1u, m->scmi.rings);
    TEST_ASSERT_EQUAL_HEX32(0x4u, m->scmi.rung);
    TEST_ASSERT_EQUAL_UINT32(5u + 1u, m->scmi.gcr_reads); /* five polls, then the ring's read-modify-write */
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, seen[0]);   /* flags: polled */
    TEST_ASSERT_EQUAL_HEX32(0x00000010u, seen[1]);   /* length: header + 12 */
    TEST_ASSERT_EQUAL_HEX32(0x00145007u, seen[2]);   /* header */
    TEST_ASSERT_EQUAL_HEX32(0x0000002Au, seen[3]);   /* clock_id */
    TEST_ASSERT_EQUAL_HEX32(0x00000001u, seen[4]);   /* attributes: enable */
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, seen[5]);   /* extended_config_val */
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);
}

static void test_a_doorbell_taken_on_the_last_allowed_poll_is_rung(void)
{
    m->scmi.gcr            = 0x4u;
    m->scmi.gcr_take_after = 100000u;   /* the last poll the bound allows */
    tfw_scmi_clock_config_set(&cmd, 5u, 0x00030000u, 42u, 1u);
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(1u, m->scmi.rings);
    TEST_ASSERT_EQUAL_HEX32(0x4u, m->scmi.rung);
    TEST_ASSERT_EQUAL_UINT32(100000u + 1u, m->scmi.gcr_reads); /* every poll, then the ring */
}

/* The MU has four general-purpose interrupts, GCR bits 0 to 3; the rest of
 * the GCR is reserved. A doorbell past them is refused before anything is
 * read, written or rung. */
static void test_a_doorbell_the_mu_lacks_is_not_used(void)
{
    static const uint32_t bells[2] = { 4u, 31u };
    uint32_t i;

    for (i = 0u; i < 2u; i++) {
        setUp();
        chan.doorbell = bells[i];
        tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
        TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_CHANNEL, tfw_scmi_xfer(&chan, &cmd, &rsp));
        m = tfw_imx95_model_get();
        TEST_ASSERT_EQUAL_UINT32(0u, m->scmi.rings);
        TEST_ASSERT_EQUAL_UINT32(0u, m->scmi.status_reads);
        TEST_ASSERT_EQUAL_HEX32(0x0u, m->scmi.shm[6]);
        TEST_ASSERT_EQUAL_HEX32(0x1u, m->scmi.shm[1]);
        TEST_ASSERT_EQUAL_HEX32(0x0u, m->scmi.gcr);
        TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);
    }
}

static void test_each_of_the_four_doorbells_rings_its_own_bit(void)
{
    uint32_t n;

    for (n = 0u; n < 4u; n++) {
        setUp();
        chan.doorbell = n;
        tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
        TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
        m = tfw_imx95_model_get();
        TEST_ASSERT_EQUAL_UINT32(1u, m->scmi.rings);
        TEST_ASSERT_EQUAL_HEX32(1u << n, m->scmi.rung);
        TEST_ASSERT_EQUAL_HEX32(0x0u, m->scmi.gcr);   /* taken */
    }
}

static void test_a_reply_longer_than_the_channel_is_refused(void)
{
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    reply_length = 4u + 100u + 4u;   /* the 128-byte area holds 100 */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_TOO_LONG, tfw_scmi_xfer(&chan, &cmd, &rsp));
}

static void test_a_reply_longer_than_the_buffer_is_refused(void)
{
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    reply_length = 4u + 36u;         /* fits the area, not 32 bytes */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_TOO_LONG, tfw_scmi_xfer(&chan, &cmd, &rsp));
}

static void test_a_command_longer_than_the_channel_is_not_sent(void)
{
    chan.shm_len = 0x20u;            /* room for one payload word */
    tfw_scmi_power_state_set(&cmd, 3u, 7u, TFW_SCMI_POWER_ON);
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_TOO_LONG, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(0u, m->scmi.rings);
}

static void test_a_command_longer_than_the_buffer_is_not_sent(void)
{
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    cmd.len = 36u;                   /* fits the 128-byte area, not 32 bytes */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_TOO_LONG, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(0u, m->scmi.rings);
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);
}

static void test_a_command_of_part_words_is_not_sent(void)
{
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    cmd.len = 6u;                    /* one word and a half */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_TOO_LONG, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(0u, m->scmi.rings);
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);
}

static void test_a_command_that_exactly_fits_is_sent(void)
{
    chan.shm_len = 0x1Cu + 12u;      /* room for the 12-byte payload, no more */
    tfw_scmi_clock_config_set(&cmd, 5u, 0x00030000u, 42u, 1u);
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(1u, m->scmi.rings);
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);
}

static void test_a_reply_that_exactly_fits_is_taken(void)
{
    chan.shm_len = 0x1Cu + 8u;       /* room for the 8-byte reply, no more */
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    reply_n        = 2u;
    reply_words[1] = 0x00020000u;    /* version 2.0 */
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
    TEST_ASSERT_EQUAL_UINT32(8u, rsp.len);
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(1u, m->scmi.rings);
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);
}

/* The command is copied word by word up to its length and no further: a
 * 12-byte payload that fills the channel's room leaves the word after it,
 * past the channel, as it was. */
static void test_a_command_that_exactly_fits_writes_nothing_past_it(void)
{
    chan.shm_len     = 0x1Cu + 12u;  /* room for the 12-byte payload, no more */
    m->scmi.shm[10]  = 0xA5A5A5A5u;  /* the word after the payload (7, 8, 9) */
    tfw_scmi_clock_config_set(&cmd, 5u, 0x00030000u, 42u, 1u);
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_HEX32(0xA5A5A5A5u, seen[6]);          /* as rung */
    TEST_ASSERT_EQUAL_HEX32(0xA5A5A5A5u, m->scmi.shm[10]);  /* and after */
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);
}

/* The reply is copied byte by byte up to its length and no further: an
 * 8-byte reply leaves rsp.payload[8] alone though the area's next word
 * holds data. */
static void test_a_reply_fills_the_buffer_only_to_its_length(void)
{
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    reply_n          = 2u;
    reply_words[1]   = 0x00020000u;  /* version 2.0 */
    m->scmi.shm[9]   = 0x77777777u;  /* the word after the reply (7, 8) */
    rsp.payload[8]   = 0xEEu;
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
    TEST_ASSERT_EQUAL_UINT32(8u, rsp.len);
    TEST_ASSERT_EQUAL_HEX8(0xEEu, rsp.payload[8]);
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);
}

static void test_a_channel_shorter_than_its_header_is_not_used(void)
{
    int32_t rc;

    m->scmi.shm_words = 4u;          /* 16 bytes: status, not flags or header */
    chan.shm_len      = 0x10u;
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    rc = tfw_scmi_xfer(&chan, &cmd, &rsp);
    m  = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);   /* nothing past 0x10 */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_TOO_LONG, rc);
    TEST_ASSERT_EQUAL_UINT32(0u, m->scmi.rings);
}

static void test_a_reply_into_a_part_word_of_room_is_refused(void)
{
    int32_t rc;

    m->scmi.shm_words = 8u;          /* 32 bytes: the payload's first word */
    chan.shm_len      = 0x21u;       /* 5 bytes of room, one of a second word */
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    reply_length = 4u + 5u;
    rc = tfw_scmi_xfer(&chan, &cmd, &rsp);
    m  = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(0u, m->unmodelled);   /* nothing past 0x21 */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_TOO_LONG, rc);
}

static void test_a_reply_without_a_header_is_short(void)
{
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    reply_length = 3u;
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_SHORT, tfw_scmi_xfer(&chan, &cmd, &rsp));
}

static void test_a_channel_error_is_reported(void)
{
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_BASE, 0u);
    reply_status = 0x3u;             /* free, error */
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_CHANNEL, tfw_scmi_xfer(&chan, &cmd, &rsp));
}

static void test_the_token_counts_and_wraps_at_ten_bits(void)
{
    chan.token = 1022u;
    TEST_ASSERT_EQUAL_UINT32(1022u, tfw_scmi_token(&chan));
    TEST_ASSERT_EQUAL_UINT32(1023u, tfw_scmi_token(&chan));
    TEST_ASSERT_EQUAL_UINT32(0u, tfw_scmi_token(&chan));
}

/* A clock id of four different bytes: each must land in its own lane. */
static void test_each_command_byte_lands_in_its_own_lane(void)
{
    tfw_scmi_clock_rate_get(&cmd, 1u, 0x04030201u);
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
    TEST_ASSERT_EQUAL_HEX32(0x00000008u, seen[1]);   /* length: header + 4 */
    TEST_ASSERT_EQUAL_HEX32(0x00045006u, seen[2]);   /* header: token 1, 0x14, 0x6 */
    TEST_ASSERT_EQUAL_HEX32(0x04030201u, seen[3]);   /* clock_id */
}

/* The CRC values were worked out outside the code under test: zlib CRC-32
 * over the little-endian bytes. The command, 06 50 04 00 01 02 03 04, gives
 * 0x8C71599E; the reply, the same header and one zero word, would need
 * 0x1B097D4F. The System Manager here leaves word 3 as the agent wrote it. */
static void test_a_crc_channel_signs_its_command_and_refuses_an_unmatched_reply(void)
{
    chan.crc = 1u;
    tfw_scmi_clock_rate_get(&cmd, 1u, 0x04030201u);
    TEST_ASSERT_EQUAL_INT32(TFW_SCMI_E_CRC, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_HEX32(0x8C71599Eu, m->scmi.shm[3]);
    TEST_ASSERT_EQUAL_UINT32(1u, m->scmi.rings);
}

/* The System Manager above, signing its reply with the CRC worked out
 * above: zlib CRC-32 over 06 50 04 00 00 00 00 00 is 0x1B097D4F. */
static void platform_signed(struct tfw_imx95_model *mm)
{
    platform(mm);
    mm->scmi.shm[3] = 0x1B097D4Fu;
}

static void test_a_crc_channel_takes_a_reply_whose_crc_matches(void)
{
    chan.crc = 1u;
    m->scmi.platform = platform_signed;
    tfw_scmi_clock_rate_get(&cmd, 1u, 0x04030201u);
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
    TEST_ASSERT_EQUAL_HEX32(0x00045006u, rsp.header);
    TEST_ASSERT_EQUAL_UINT32(4u, rsp.len);
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_UINT32(1u, m->scmi.rings);
}

/* Without CRC, word 3 is imx-sm's reserved word: the agent neither writes
 * nor checks it. */
static void test_a_channel_without_crc_leaves_word_three_alone(void)
{
    m->scmi.shm[3] = 0xDEADBEEFu;
    tfw_scmi_clock_rate_get(&cmd, 1u, 0x04030201u);
    TEST_ASSERT_EQUAL_INT32(0, tfw_scmi_xfer(&chan, &cmd, &rsp));
    m = tfw_imx95_model_get();
    TEST_ASSERT_EQUAL_HEX32(0xDEADBEEFu, m->scmi.shm[3]);
    TEST_ASSERT_EQUAL_UINT32(1u, m->scmi.rings);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_command_is_laid_out_and_rung);
    RUN_TEST(test_a_ring_keeps_another_channels_pending_doorbell);
    RUN_TEST(test_the_agent_marks_the_channel_busy_before_ringing);
    RUN_TEST(test_a_rate_comes_back);
    RUN_TEST(test_a_status_reaches_the_caller);
    RUN_TEST(test_a_system_power_state_set_is_laid_out);
    RUN_TEST(test_a_system_power_status_reaches_the_caller);
    RUN_TEST(test_a_wrong_token_is_refused);
    RUN_TEST(test_a_wrong_protocol_is_refused);
    RUN_TEST(test_a_channel_busy_before_the_send_times_out_unrung);
    RUN_TEST(test_a_channel_left_busy_after_the_send_times_out);
    RUN_TEST(test_a_doorbell_still_pending_is_waited_out_unsent);
    RUN_TEST(test_a_doorbell_taken_after_several_polls_is_then_rung_once);
    RUN_TEST(test_a_doorbell_taken_on_the_last_allowed_poll_is_rung);
    RUN_TEST(test_a_doorbell_the_mu_lacks_is_not_used);
    RUN_TEST(test_each_of_the_four_doorbells_rings_its_own_bit);
    RUN_TEST(test_a_reply_longer_than_the_channel_is_refused);
    RUN_TEST(test_a_reply_longer_than_the_buffer_is_refused);
    RUN_TEST(test_a_command_longer_than_the_channel_is_not_sent);
    RUN_TEST(test_a_command_longer_than_the_buffer_is_not_sent);
    RUN_TEST(test_a_command_of_part_words_is_not_sent);
    RUN_TEST(test_a_command_that_exactly_fits_is_sent);
    RUN_TEST(test_a_reply_that_exactly_fits_is_taken);
    RUN_TEST(test_a_command_that_exactly_fits_writes_nothing_past_it);
    RUN_TEST(test_a_reply_fills_the_buffer_only_to_its_length);
    RUN_TEST(test_a_channel_shorter_than_its_header_is_not_used);
    RUN_TEST(test_a_reply_into_a_part_word_of_room_is_refused);
    RUN_TEST(test_a_reply_without_a_header_is_short);
    RUN_TEST(test_a_channel_error_is_reported);
    RUN_TEST(test_the_token_counts_and_wraps_at_ten_bits);
    RUN_TEST(test_each_command_byte_lands_in_its_own_lane);
    RUN_TEST(test_a_crc_channel_signs_its_command_and_refuses_an_unmatched_reply);
    RUN_TEST(test_a_crc_channel_takes_a_reply_whose_crc_matches);
    RUN_TEST(test_a_channel_without_crc_leaves_word_three_alone);
    return UNITY_END();
}
