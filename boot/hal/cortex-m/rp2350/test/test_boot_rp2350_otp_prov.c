/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The write of the RP2350's device secret into its OTP page
 * (boot/hal/cortex-m/rp2350/rp_otp_prov.c) and the generator it draws from
 * (rp_trng.c), over the models of the two blocks
 * (test/model/cortex-m/rp2350/otp_model.h, trng_model.h). What was written is
 * read back with tfw-boot's own code, rp_otp.c and boot_otp.c.
 *
 * test/mock/cdi_residue.c stands in for src/core/secure_zero.c, and
 * tfw_rp_rom_func is wrapped, so a test can fail one call of otp_access or
 * change what the calls after it read.
 *
 * Nothing here reaches a part: every register and row is the model's.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "boot_cdi.h"
#include "cdi_residue.h"
#include "otp_model.h"
#include "rp_otp.h"
#include "rp_otp_prov.h"
#include "soc_regs.h"
#include "tfw/boot.h"
#include "trng_model.h"

#define PAGE       60u
#define PAGE_FIRST 0xF00u
#define PAGE_ROWS  64u
#define COMPLEMENT 0xF20u
#define UDS_ROWS   16u
#define LOCK0      0xFF8u
#define LOCK1      0xFF9u

/* What one whole run programs: the lock word's 4 bits in 3 copies, each bit of
 * a row once in the row or in its complement, and the last lock bit's 3. */
#define BITS_CLOSED 12u
#define BITS_SECRET (UDS_ROWS * 24u)
#define BITS_ALL    (BITS_CLOSED + BITS_SECRET + 3u)

/* SW_LOCK60, and its Non-secure field closed (§13.9 table 1452). */
#define LIVE_LOCK      (0x40120000u + 4u * PAGE)
#define LIVE_NS_CLOSED 0xCu
#define IS_WRITE 0x10000u
#define IS_ECC   0x20000u

typedef int (*otp_access_fn)(uint8_t *buf, uint32_t buf_len, uint32_t row_and_flags);

/* ---- The boot ROM, with one call of otp_access the test can spoil */

static struct {
    int      missing;
    uint32_t calls;
    uint32_t fail_call;    /* from 1; answers an error and does nothing */
    uint32_t fail_more;    /* the calls after that one that fail too */
    uint32_t disturb_call; /* from 1; the reads after this call are disturbed */
    uint32_t disturb_row;
} rom;

uintptr_t __real_tfw_rp_rom_func(uint32_t code);
uintptr_t __wrap_tfw_rp_rom_func(uint32_t code);

/* Every call the sequence makes. Non-secure code may run beside it, so a write
 * to the page finds the live lock in place: the lock word is not loaded yet. */
static int otp_access(uint8_t *buf, uint32_t buf_len, uint32_t row_and_flags)
{
    otp_access_fn fn = (otp_access_fn)__real_tfw_rp_rom_func(0x414Fu);
    uint32_t      row = row_and_flags & 0xFFFFu;
    int           rc;

    rom.calls++;
    if ((row_and_flags & IS_WRITE) != 0u && row >= PAGE_FIRST && row < PAGE_FIRST + PAGE_ROWS) {
        volatile uint32_t *live = rp_otp_reg(LIVE_LOCK);

        TEST_ASSERT_NOT_NULL(live);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(LIVE_NS_CLOSED, *live & LIVE_NS_CLOSED,
                                        "the secret, on a page Non-secure code can read");
    }
    if (rom.fail_call != 0u && rom.calls >= rom.fail_call &&
        rom.calls <= rom.fail_call + rom.fail_more) {
        return RP_OTP_NOT_PERMITTED;
    }
    rc = fn(buf, buf_len, row_and_flags);
    if (rom.calls == rom.disturb_call) {
        rp_otp_disturb(rom.disturb_row, 1u);
    }
    return rc;
}

uintptr_t __wrap_tfw_rp_rom_func(uint32_t code)
{
    return rom.missing || code != 0x414Fu ? 0u : (uintptr_t)otp_access;
}

/* The calls of one whole run, in order. */
enum {
    CALL_PAGE_STATE = 1, CALL_READ_LOCKS, CALL_CLOSE, CALL_CLOSE_READ_BACK, CALL_WRITE_UDS,
    CALL_WRITE_COMPLEMENTS, CALL_READ_BACK, CALL_LAST_LOCK, CALL_LAST_LOCK_READ_BACK,
    CALLS_END
};

volatile uint32_t *tfw_cm_model_reg(uint32_t addr)
{
    volatile uint32_t *reg = rp_trng_reg(addr);

    if (reg == NULL) {
        reg = rp_otp_reg(addr);
    }
    TEST_ASSERT_NOT_NULL_MESSAGE(reg, "a register neither model holds");
    return reg;
}

static void assert_generator_used_as_it_must_be(void)
{
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0u, rp_trng_misused(), "the generator, before it was ready");
}

/* A new part, or the same one with its power back. */
static void restart(void)
{
    /* The count is of the run that ends here. */
    assert_generator_used_as_it_must_be();
    rp_otp_reset();
    rp_trng_power_up();
    memset(&rom, 0, sizeof rom);
    tfw_residue_reset();
}

static void new_part(void)
{
    rp_otp_blank();
    restart();
}

void setUp(void)
{
    new_part();
}

void tearDown(void)
{
    assert_generator_used_as_it_must_be();
}

/* ---- What a run leaves */

static void write_raw(uint32_t row, uint32_t value)
{
    otp_access_fn fn = (otp_access_fn)__real_tfw_rp_rom_func(0x414Fu);

    TEST_ASSERT_EQUAL_INT(RP_OTP_OK, fn((uint8_t *)&value, sizeof value, row | IS_WRITE));
}

/* The secret a run draws from a generator fresh from rp_trng_power_up, after
 * `skipped` starts: the first 32 bytes of two blocks. */
static void drawn_after(uint32_t skipped, uint8_t uds[32])
{
    uint32_t i, word;

    for (i = 0u; i < 8u; i++) {
        word = rp_trng_word(skipped + i / RP_TRNG_WORDS, i % RP_TRNG_WORDS);
        memcpy(&uds[4u * i], &word, sizeof word);
    }
}

typedef struct {
    uint32_t row[PAGE_ROWS + 2u]; /* the page, LOCK0, LOCK1 */
} rows_t;

static rows_t rows_now(void)
{
    rows_t   now;
    uint32_t i;

    for (i = 0u; i < PAGE_ROWS; i++) {
        now.row[i] = rp_otp_row(PAGE_FIRST + i);
    }
    now.row[PAGE_ROWS] = rp_otp_row(LOCK0);
    now.row[PAGE_ROWS + 1u] = rp_otp_row(LOCK1);
    return now;
}

static void assert_rows(const rows_t *want)
{
    rows_t now = rows_now();

    TEST_ASSERT_EQUAL_HEX32_ARRAY(want->row, now.row, PAGE_ROWS + 2u);
}

/* Runs the sequence on a part where it must refuse: nothing drawn or written. */
static void assert_refused(tfw_status_t status)
{
    rows_t   before = rows_now();
    uint32_t started = rp_trng_started();

    TEST_ASSERT_EQUAL(status, rp_otp_provision());
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(started, rp_trng_started(), "nothing is drawn");
    assert_rows(&before);
}

/* The page reads back as this secret, and tfw-boot takes its identity from it. */
static void assert_provisioned(const uint8_t uds[32])
{
    uint8_t  read[TFW_RP_OTP_UDS_LEN], seed[TFW_BOOT_SEED_LEN];
    uint32_t before = rp_otp_faults();

    TEST_ASSERT_EQUAL(TFW_OK, rp_otp_read_uds(PAGE, read));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(uds, read, sizeof read);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_init());
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_device_seed(seed));
    TEST_ASSERT_EQUAL_UINT32(before, rp_otp_faults());
}

static uint32_t voted(uint32_t row)
{
    return ((row & (row >> 8)) | (row & (row >> 16)) | ((row >> 8) & (row >> 16))) & 0xFFu;
}

static void assert_nonsecure_code_reads_nothing(void)
{
    uint32_t i, before = rp_otp_faults();

    rp_otp_run_as(RP_OTP_NONSECURE);
    for (i = 0u; i < PAGE_ROWS; i++) {
        (void)TFW_RP_OTP_RAW_GUARDED(PAGE_FIRST + i);
    }
    TEST_ASSERT_EQUAL_UINT32(before + PAGE_ROWS, rp_otp_faults());
    rp_otp_run_as(RP_OTP_SECURE);
}

/* After a reset: closed to Non-secure code, and to the bootloader by the lock
 * word the reset loaded. The model has no bootloader state, so its bits (5:4)
 * are read from the row. */
static void assert_only_secure_code_reads_the_page(void)
{
    TEST_ASSERT_EQUAL_HEX32(0x3Cu, voted(rp_otp_row(LOCK1)) & 0x3Cu);
    assert_nonsecure_code_reads_nothing();
}

/* Zeroes more of the stack than tfw_residue_snapshot() copies, so what a test
 * itself read back in an earlier round is not taken for the run's. */
static __attribute__((noinline)) void wipe_stack(void)
{
    volatile uint8_t window[24576];
    size_t           i;

    for (i = 0u; i < sizeof window; i++) {
        window[i] = 0u;
    }
}

/* One run, with the stack below it copied before anything writes over it. */
static tfw_status_t provision(void)
{
    tfw_status_t st;

    wipe_stack();
    st = rp_otp_provision();

    tfw_residue_snapshot();
    return st;
}

/* The page's rows and their complements, of this secret. */
static void rows_of(const uint8_t uds[32], uint32_t rows[UDS_ROWS], uint32_t complements[UDS_ROWS])
{
    uint32_t i;

    for (i = 0u; i < UDS_ROWS; i++) {
        rows[i] = tfw_rp_otp_ecc((uint16_t)(uds[2u * i] | uds[2u * i + 1u] << 8));
        complements[i] = rows[i] ^ 0xFFFFFFu;
    }
}

/* No copy of the secret, of its rows or of their complements outlived the run
 * provision() made, however far it came, and the generator keeps no result.
 * They are derived from what was drawn: a failed run leaves no whole page. */
static void assert_scrubbed(const uint8_t uds[32])
{
    uint32_t rows[UDS_ROWS], complements[UDS_ROWS];

    rows_of(uds, rows, complements);
    TEST_ASSERT_TRUE(tfw_residue_cleared(uds, 32u));
    TEST_ASSERT_FALSE(tfw_residue_on_stack(uds, 32u));
    TEST_ASSERT_EQUAL(rom.calls >= CALL_WRITE_UDS,
                      tfw_residue_cleared(complements, sizeof complements) != 0);
    TEST_ASSERT_FALSE(tfw_residue_on_stack(complements, sizeof complements));
    TEST_ASSERT_FALSE(tfw_residue_on_stack(rows, sizeof rows));
    TEST_ASSERT_TRUE(rp_trng_is_off());
}

/* ---- The write */

static void test_a_blank_page_is_written_verified_and_locked(void)
{
    uint8_t  uds[32];
    uint32_t rows[UDS_ROWS], complements[UDS_ROWS], i;

    drawn_after(0u, uds);
    TEST_ASSERT_EQUAL(TFW_OK, provision());
    assert_scrubbed(uds);
    TEST_ASSERT_EQUAL_UINT32(CALLS_END - 1u, rom.calls);
    TEST_ASSERT_EQUAL_UINT32(2u, rp_trng_started());

    TEST_ASSERT_EQUAL_HEX32(0x000000u, rp_otp_row(LOCK0));
    TEST_ASSERT_EQUAL_HEX32(0x3D3D3Du, rp_otp_row(LOCK1));
    rows_of(uds, rows, complements);
    for (i = 0u; i < UDS_ROWS; i++) {
        TEST_ASSERT_EQUAL_HEX32(rows[i], rp_otp_row(PAGE_FIRST + i));
        TEST_ASSERT_EQUAL_HEX32(complements[i], rp_otp_row(COMPLEMENT + i));
        TEST_ASSERT_EQUAL_HEX32(0u, rp_otp_row(PAGE_FIRST + UDS_ROWS + i));
        TEST_ASSERT_EQUAL_HEX32(0u, rp_otp_row(COMPLEMENT + UDS_ROWS + i));
    }
    /* The lock word works from the next reset; Non-secure code is out now. */
    assert_nonsecure_code_reads_nothing();

    restart();
    assert_only_secure_code_reads_the_page();
    assert_provisioned(uds);
}

/* The shortest chain and 100 cycles a sample (§12.12.2). That the checks are
 * not bypassed is in the data: a block the boot ROM left is not the sequence's
 * (rp_trng_power_up). */
static void test_the_generator_runs_with_the_slower_sampling(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, rp_otp_provision());
    TEST_ASSERT_EQUAL_UINT32(100u, rp_trng.ran_sample_count);
    TEST_ASSERT_EQUAL_UINT32(0u, rp_trng.ran_config);
}

/* ---- Power loss */

static void test_a_power_loss_at_every_step_leaves_blank_provisioned_or_refused(void)
{
    uint32_t            cut, seen[3] = { 0u, 0u, 0u };
    uint8_t             uds[32];
    rp_otp_page_state_t state;

    drawn_after(0u, uds);
    for (cut = 1u; cut <= BITS_ALL; cut++) {
        new_part();
        rp_otp_cut_after(cut);
        TEST_ASSERT_NOT_EQUAL(TFW_OK, provision());
        TEST_ASSERT_FALSE(rp_otp_powered());
        assert_scrubbed(uds);

        restart();
        state = rp_otp_page_state(PAGE);
        seen[state]++;
        if (state != RP_OTP_PAGE_BLANK) {
            assert_only_secure_code_reads_the_page();
        }
        switch (state) {
        case RP_OTP_PAGE_BLANK:
            TEST_ASSERT_EQUAL(TFW_OK, rp_otp_provision());
            TEST_ASSERT_EQUAL_HEX32(0x3D3D3Du, rp_otp_row(LOCK1));
            restart();
            assert_provisioned(uds);
            break;
        case RP_OTP_PAGE_PROVISIONED:
            assert_provisioned(uds);
            break;
        default:
            assert_refused(TFW_ERR_BAD_STATE);
            break;
        }
    }
    TEST_ASSERT_EQUAL_UINT32(BITS_CLOSED, seen[RP_OTP_PAGE_BLANK]);
    TEST_ASSERT_EQUAL_UINT32(BITS_SECRET - 1u, seen[RP_OTP_PAGE_REFUSED]);
    TEST_ASSERT_EQUAL_UINT32(4u, seen[RP_OTP_PAGE_PROVISIONED]);

    /* One bit more than a run programs is never reached. */
    new_part();
    rp_otp_cut_after(BITS_ALL + 1u);
    TEST_ASSERT_EQUAL(TFW_OK, rp_otp_provision());
}

static void test_a_power_loss_between_the_write_and_the_last_lock_is_finished_by_the_next_run(void)
{
    uint32_t copies;
    uint8_t  uds[32];

    drawn_after(0u, uds);
    for (copies = 0u; copies <= 3u; copies++) {
        new_part();
        rp_otp_cut_after(BITS_CLOSED + BITS_SECRET + copies);
        TEST_ASSERT_NOT_EQUAL(TFW_OK, rp_otp_provision());
        restart();
        if (copies < 2u) {
            TEST_ASSERT_EQUAL_HEX32(copies == 0u ? 0x3C3C3Cu : 0x3C3C3Du, rp_otp_row(LOCK1));
            TEST_ASSERT_EQUAL(TFW_OK, rp_otp_provision());
            TEST_ASSERT_EQUAL_UINT32_MESSAGE(0u, rp_trng_started(), "nothing is drawn");
            TEST_ASSERT_EQUAL_HEX32(0x3D3D3Du, rp_otp_row(LOCK1));
            restart();
        }
        /* Two copies of three are the lock: the part takes no write of the
         * third, and the page is finished. */
        TEST_ASSERT_EQUAL_HEX32(0x3Du, voted(rp_otp_row(LOCK1)));
        assert_refused(TFW_ERR_PROTECTED_REGION);
        assert_only_secure_code_reads_the_page();
        assert_provisioned(uds);
    }
}

/* ---- The pages that are not written */

static void test_a_second_write_is_refused_before_anything_is_drawn(void)
{
    uint8_t uds[32];

    drawn_after(0u, uds);
    TEST_ASSERT_EQUAL(TFW_OK, rp_otp_provision());
    assert_refused(TFW_ERR_PROTECTED_REGION); /* before the reset that loads the lock */
    restart();
    assert_refused(TFW_ERR_PROTECTED_REGION);
    assert_provisioned(uds);
}

static void test_a_torn_page_is_refused(void)
{
    uint32_t i;

    for (i = 0u; i < PAGE_ROWS; i++) {
        new_part();
        write_raw(PAGE_FIRST + i, 1u);
        assert_refused(TFW_ERR_BAD_STATE);
    }
    /* A page tfw-boot has closed cannot be told from a torn one. */
    new_part();
    rp_otp_lock_page(PAGE);
    assert_refused(TFW_ERR_BAD_STATE);
}

static void test_a_lock_word_of_another_use_is_refused(void)
{
    rows_t   whole;
    uint32_t i;

    /* On a blank page: an access key (LOCK0), or a bit of LOCK1 the sequence
     * does not set, in one copy. */
    write_raw(LOCK0, 0x010101u);
    restart();
    assert_refused(TFW_ERR_BAD_STATE);
    new_part();
    write_raw(LOCK1, 0x010000u);
    restart();
    assert_refused(TFW_ERR_BAD_STATE);

    /* A whole secret the bootloader state could read is not finished. */
    new_part();
    TEST_ASSERT_EQUAL(TFW_OK, rp_otp_provision());
    whole = rows_now();
    new_part();
    for (i = 0u; i < PAGE_ROWS; i++) {
        write_raw(PAGE_FIRST + i, whole.row[i]);
    }
    TEST_ASSERT_EQUAL(RP_OTP_PAGE_PROVISIONED, rp_otp_page_state(PAGE));
    assert_refused(TFW_ERR_BAD_STATE);
    write_raw(LOCK1, 0x0C0C0Cu);
    restart();
    assert_refused(TFW_ERR_BAD_STATE);
}

/* The lock word's Secure lock works from the next reset. Until then the live
 * one holds: Secure code reads the page and programs no spare row of it. */
static void assert_secure_code_only_reads(const uint8_t uds[32])
{
    otp_access_fn fn = (otp_access_fn)__real_tfw_rp_rom_func(0x414Fu);
    uint32_t      spare = PAGE_FIRST + UDS_ROWS, bit = 1u, before = rp_otp_faults();
    uint8_t       read[TFW_RP_OTP_UDS_LEN];

    TEST_ASSERT_EQUAL(TFW_OK, rp_otp_read_uds(PAGE, read));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(uds, read, sizeof read);
    TEST_ASSERT_EQUAL_UINT32(before, rp_otp_faults());
    TEST_ASSERT_EQUAL_INT(RP_OTP_NOT_PERMITTED,
                          fn((uint8_t *)&bit, sizeof bit, spare | IS_WRITE));
    TEST_ASSERT_EQUAL_HEX32(0u, rp_otp_row(spare));
}

static void test_the_page_is_read_only_before_the_restart(void)
{
    uint8_t uds[32];

    drawn_after(0u, uds);
    TEST_ASSERT_EQUAL(TFW_OK, rp_otp_provision());
    assert_secure_code_only_reads(uds);
    assert_nonsecure_code_reads_nothing();

    /* The same where a run only finishes the lock. */
    new_part();
    rp_otp_cut_after(BITS_CLOSED + BITS_SECRET);
    TEST_ASSERT_NOT_EQUAL(TFW_OK, rp_otp_provision());
    restart();
    TEST_ASSERT_EQUAL(TFW_OK, rp_otp_provision());
    TEST_ASSERT_EQUAL_UINT32(0u, rp_trng_started());
    assert_secure_code_only_reads(uds);
    assert_nonsecure_code_reads_nothing();
}

/* A new part with a whole secret on the page and these two lock rows. */
static void part_with_locks(const rows_t *whole, uint32_t lock0, uint32_t lock1)
{
    uint32_t i;

    new_part();
    for (i = 0u; i < PAGE_ROWS; i++) {
        write_raw(PAGE_FIRST + i, whole->row[i]);
    }
    write_raw(LOCK0, lock0);
    write_raw(LOCK1, lock1);
    restart();
}

/* One copy of three loses the vote, and is still a bit nobody here wrote. */
static void test_a_key_bit_in_one_copy_is_refused(void)
{
    uint32_t bit;
    rows_t   whole;

    TEST_ASSERT_EQUAL(TFW_OK, rp_otp_provision());
    whole = rows_now();
    for (bit = 0u; bit < 24u; bit++) {
        new_part();
        write_raw(LOCK0, 1uL << bit);
        restart();
        assert_refused(TFW_ERR_BAD_STATE);

        part_with_locks(&whole, 1uL << bit, 0x3C3C3Cu);
        assert_refused(TFW_ERR_BAD_STATE);
    }
}

/* The secret was written only after the first lock read back in all three
 * copies, so a whole page that differs from it in one is not the sequence's.
 * Only the last lock's bit, 0 of each copy, can be missing. */
static void test_a_whole_page_with_one_wrong_lock_copy_is_refused(void)
{
    uint32_t bit;
    rows_t   whole;

    TEST_ASSERT_EQUAL(TFW_OK, rp_otp_provision());
    whole = rows_now();
    for (bit = 0u; bit < 24u; bit++) {
        if (bit % 8u != 0u) {
            part_with_locks(&whole, 0u, 0x3C3C3Cu ^ (1uL << bit));
            assert_refused(TFW_ERR_BAD_STATE);
            part_with_locks(&whole, 0u, 0x3D3D3Du ^ (1uL << bit));
            assert_refused(TFW_ERR_BAD_STATE);
        }
    }
}

/* ---- Failures with the power on */

static void test_a_failed_read_back_is_reported_and_locked(void)
{
    uint32_t i;
    uint8_t  uds[32];

    drawn_after(0u, uds);
    for (i = 0u; i < PAGE_ROWS; i++) {
        uint32_t before;

        new_part();
        rom.disturb_row = PAGE_FIRST + i;
        rom.disturb_call = CALL_WRITE_COMPLEMENTS;
        TEST_ASSERT_EQUAL(TFW_ERR_INTERNAL, provision());
        assert_scrubbed(uds);

        /* Closed to both states now, and by the lock word from the next
         * reset. */
        before = rp_otp_faults();
        (void)TFW_RP_OTP_RAW_GUARDED(PAGE_FIRST);
        TEST_ASSERT_EQUAL_UINT32(before + 1u, rp_otp_faults());
        assert_nonsecure_code_reads_nothing();
        TEST_ASSERT_EQUAL_HEX32(0x3D3D3Du, rp_otp_row(LOCK1));

        restart();
        assert_only_secure_code_reads_the_page();
        assert_refused(TFW_ERR_BAD_STATE);
    }
}

static void test_every_call_of_the_rom_that_fails_is_reported(void)
{
    uint32_t call;
    uint8_t  uds[32];

    drawn_after(0u, uds);
    for (call = CALL_PAGE_STATE; call < CALLS_END; call++) {
        new_part();
        rom.fail_call = call;
        TEST_ASSERT_EQUAL(call <= CALL_READ_LOCKS ? TFW_ERR_BAD_STATE : TFW_ERR_INTERNAL,
                          provision());
        if (call < CALL_CLOSE) {
            TEST_ASSERT_EQUAL_UINT32(0u, rp_trng_started());
        } else {
            assert_scrubbed(uds);
        }
        restart();
        if (call <= CALL_WRITE_UDS) {
            /* No bit of the secret is on the page: the next run has it whole. */
            TEST_ASSERT_EQUAL(RP_OTP_PAGE_BLANK, rp_otp_page_state(PAGE));
            TEST_ASSERT_EQUAL(TFW_OK, rp_otp_provision());
            restart();
            assert_provisioned(uds);
        } else {
            assert_only_secure_code_reads_the_page();
            if (call <= CALL_WRITE_COMPLEMENTS) {
                TEST_ASSERT_EQUAL_HEX32(0x3D3D3Du, rp_otp_row(LOCK1));
                assert_refused(TFW_ERR_BAD_STATE);
            } else {
                assert_provisioned(uds);
            }
        }
    }

    new_part();
    rom.missing = 1;
    assert_refused(TFW_ERR_UNSUPPORTED);
}

/* A failed write leaves the page for the next run only when a read shows it
 * blank. A page that cannot be read then is locked, like a torn one. */
static void test_a_page_not_shown_blank_after_a_failed_write_is_locked(void)
{
    uint32_t before;
    uint8_t  uds[32];

    rom.fail_call = CALL_WRITE_UDS;
    rom.fail_more = 1u;
    TEST_ASSERT_EQUAL(TFW_ERR_INTERNAL, provision());
    drawn_after(0u, uds);
    assert_scrubbed(uds);
    TEST_ASSERT_EQUAL_HEX32(0x3D3D3Du, rp_otp_row(LOCK1));
    before = rp_otp_faults();
    (void)TFW_RP_OTP_RAW_GUARDED(PAGE_FIRST);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(before + 1u, rp_otp_faults(), "closed until the reset");
    assert_refused(TFW_ERR_BAD_STATE);

    restart();
    assert_only_secure_code_reads_the_page();
    assert_refused(TFW_ERR_BAD_STATE);
}

/* Without the first lock proven, the secret is not written. */
static void test_a_lock_that_does_not_read_back_stops_the_write(void)
{
    rom.disturb_row = LOCK1;
    rom.disturb_call = CALL_CLOSE;
    TEST_ASSERT_EQUAL(TFW_ERR_INTERNAL, rp_otp_provision());
    TEST_ASSERT_EQUAL_UINT32(CALL_CLOSE_READ_BACK, rom.calls);
    rp_otp_disturb(0u, 0u);
    TEST_ASSERT_EQUAL(RP_OTP_PAGE_BLANK, rp_otp_page_state(PAGE));

    new_part();
    rom.disturb_row = LOCK1;
    rom.disturb_call = CALL_LAST_LOCK;
    TEST_ASSERT_EQUAL(TFW_ERR_INTERNAL, rp_otp_provision());
}

/* ---- The generator */

static void test_a_generator_that_fails_its_check_writes_nothing(void)
{
    static const struct {
        rp_trng_end_t end;
        tfw_status_t  status;
    } k[] = {
        { RP_TRNG_AUTOCORR, TFW_ERR_CRYPTO },
        { RP_TRNG_CRNGT, TFW_ERR_CRYPTO },
        { RP_TRNG_VON_NEUMANN, TFW_ERR_CRYPTO },
        { RP_TRNG_NEVER_ENDS, TFW_ERR_TIMEOUT },
        { RP_TRNG_STAYS_IN_RESET, TFW_ERR_TIMEOUT },
    };
    uint32_t i, block;
    uint8_t  uds[32];
    rows_t   blank = rows_now();

    for (i = 0u; i < sizeof k / sizeof k[0]; i++) {
        for (block = 0u; block < 2u; block++) {
            new_part();
            rp_trng_script(block, k[i].end);
            TEST_ASSERT_EQUAL(k[i].status, provision());
            TEST_ASSERT_EQUAL_UINT32(block + 1u, rp_trng_started());
            assert_rows(&blank);
            TEST_ASSERT_TRUE(rp_trng_is_off());
            /* The first block, when only the second failed. */
            drawn_after(0u, uds);
            TEST_ASSERT_EQUAL(block == 1u, tfw_residue_cleared(uds, 16u));
            TEST_ASSERT_FALSE(tfw_residue_on_stack(uds, 16u));

            /* The part is as it was: the next run needs no reset. */
            TEST_ASSERT_EQUAL(TFW_OK, rp_otp_provision());
            drawn_after(block + 1u, uds);
            restart();
            assert_provisioned(uds);
        }
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_blank_page_is_written_verified_and_locked);
    RUN_TEST(test_the_generator_runs_with_the_slower_sampling);
    RUN_TEST(test_a_power_loss_at_every_step_leaves_blank_provisioned_or_refused);
    RUN_TEST(test_a_power_loss_between_the_write_and_the_last_lock_is_finished_by_the_next_run);
    RUN_TEST(test_the_page_is_read_only_before_the_restart);
    RUN_TEST(test_a_second_write_is_refused_before_anything_is_drawn);
    RUN_TEST(test_a_torn_page_is_refused);
    RUN_TEST(test_a_lock_word_of_another_use_is_refused);
    RUN_TEST(test_a_key_bit_in_one_copy_is_refused);
    RUN_TEST(test_a_whole_page_with_one_wrong_lock_copy_is_refused);
    RUN_TEST(test_a_failed_read_back_is_reported_and_locked);
    RUN_TEST(test_every_call_of_the_rom_that_fails_is_reported);
    RUN_TEST(test_a_page_not_shown_blank_after_a_failed_write_is_locked);
    RUN_TEST(test_a_lock_that_does_not_read_back_stops_the_write);
    RUN_TEST(test_a_generator_that_fails_its_check_writes_nothing);
    return UNITY_END();
}
