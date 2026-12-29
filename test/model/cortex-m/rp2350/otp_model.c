/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* The RP2350's OTP block on the host: see otp_model.h. Every section, table
 * and erratum named here is [RP-DS] release 8's. */
#include <stddef.h>
#include <string.h>

#include "rp_flash.h"
#include "otp_model.h"

/* ---- The array: 4096 rows of 24 bits, 64 to a page (§13.1, §13.5) */
#define ROWS      4096u
#define PAGES     64u
#define PAGE_ROWS 64u
#define ROW_MASK  0x00FFFFFFu

/* The lock words, two rows a page, fill pages 62 and 63 (§13.5.4, §13.10). */
#define LOCK_ROWS 0xF80u

/* ---- The address map (§13.1): the registers, then the data, where bit 14
 * selects raw and bit 15 guarded. An ECC row is 2 bytes, a raw row 4. */
#define SW_LOCK_BASE 0x40120000u /* SW_LOCK0, table 1452 */
#define DATA_BASE    0x40130000u
#define DATA_RAW     0x00004000u
#define DATA_GUARDED 0x00008000u
#define DATA_OFFSET  0x00003FFFu
#define DATA_END     0x40140000u

/* otp_access's flags (§5.4.8.21) */
#define ACCESS_ROW   0x0000FFFFu
#define ACCESS_WRITE 0x00010000u
#define ACCESS_ECC   0x00020000u
#define ACCESS_CODE  0x414Fu /* 'O','A' */

#define ALL_ONES 0xFFFFFFFFu

/* A page's lock state (§13.3.1), in the order it advances. */
enum { READ_WRITE, READ_ONLY, INACCESSIBLE };

static uint32_t       array[ROWS];
static uint8_t        sw_lock[PAGES];  /* SEC 1:0, NSEC 3:2 (table 1452) */
static uint8_t        key_lock[PAGES]; /* the key lock level (§13.5.2) */
static rp_otp_state_t running;
static uint32_t       faults;
static int            powered;
static uint32_t       bits_left; /* to the power cut; 0 is none */
static uint32_t       disturbed_row;
static uint32_t       disturbance;

/* The one access in flight. The hook hands out a pointer and cannot see the
 * load or the store, so the next call settles it. */
static volatile uint32_t cell;
static uint32_t          cell_was;
static enum { NONE, SW_LOCK, DATA } cell_is;
static uint32_t          cell_page;

static void settle(void)
{
    uint32_t written = cell;

    if (cell_is == SW_LOCK && powered) {
        /* Writes are OR'd with the current value, and SEC is read-only to
         * Non-secure code (table 1452). A load leaves the value as it is. */
        sw_lock[cell_page] |= (uint8_t)(written & (running == RP_OTP_SECURE ? 0xFu : 0xCu));
    } else if (cell_is == DATA && written != cell_was) {
        faults++; /* a write to a read alias is a bus fault (§13.1) */
    }
    cell_is = NONE;
}

/* ---- The error correction (§13.6) */

/* The six parity bits' masks (§13.6.2). The last covers the five before it. */
static const uint32_t parity_table[6] = {
    0x00AD5Bu, 0x00366Du, 0x00C78Eu, 0x0007F0u, 0x00F800u, 0x1FFFFFu,
};

static uint32_t even_parity(uint32_t v)
{
    uint32_t p = 0u;

    for (; v != 0u; v >>= 1) {
        p ^= v & 1u;
    }
    return p;
}

static uint32_t ecc_encode(uint16_t data)
{
    uint32_t i, row = data;

    for (i = 0u; i < 6u; i++) {
        row |= even_parity(row & parity_table[i]) << (16u + i);
    }
    return row;
}

/* The stored parity bits XORed with those of the row as read: 0 is no error. */
static uint32_t ecc_syndrome(uint32_t row)
{
    uint32_t i, s = 0u;

    for (i = 0u; i < 6u; i++) {
        s |= (even_parity(row & parity_table[i]) ^ ((row >> (16u + i)) & 1u)) << i;
    }
    return s;
}

/* Reads undo the polarity, then the code (§13.6.1). One flipped bit is found
 * by the flip that brings the syndrome to 0; two leave the syndrome's top bit
 * clear, which no one flip answers (§13.6.2). Returns 0 when the row cannot be
 * corrected, with the data as it is: the datasheet gives an unguarded read of
 * such a row no value. */
static int ecc_decode(uint32_t raw, uint16_t *data)
{
    uint32_t bit, row = (raw >> 22) == 3u ? raw ^ ROW_MASK : raw;

    *data = (uint16_t)row;
    if (ecc_syndrome(row) == 0u) {
        return 1;
    }
    for (bit = 0u; bit < 22u; bit++) {
        if (ecc_syndrome(row ^ (1u << bit)) == 0u) {
            *data = (uint16_t)(row ^ (1u << bit));
            return 1;
        }
    }
    return 0;
}

/* ---- The locks (§13.5) */

/* Three copies of a byte in a raw row, by majority vote (§13.5.1). */
static uint32_t voted(uint32_t row)
{
    uint32_t a = array[row], b = a >> 8, c = a >> 16;

    return ((a & b) | (a & c) | (b & c)) & 0xFFu;
}

static uint32_t higher(uint32_t a, uint32_t b)
{
    return a > b ? a : b;
}

/* A page's lock register as a level; 2 is reserved and closes the page
 * (§13.10, PAGEn_LOCK1). */
static uint32_t page_level(uint32_t page)
{
    uint32_t field = (running == RP_OTP_SECURE ? sw_lock[page] : (uint32_t)sw_lock[page] >> 2) & 3u;

    return field > READ_ONLY ? (uint32_t)INACCESSIBLE : field;
}

/* The level a read of this row meets: the page's own or its key's, whichever
 * is higher (§13.5.2). A lock word is readable whatever its page's lock says
 * (§13.5.4), but the key level goes by row / 64 even there, so PAGE62_LOCK0
 * holds lock words 0 to 31 and PAGE63_LOCK0 32 to 63 (E28). */
static uint32_t read_level(uint32_t row)
{
    uint32_t key = key_lock[row / PAGE_ROWS];

    return row >= LOCK_ROWS ? key : higher(key, page_level(row / PAGE_ROWS));
}

/* The level a write meets. A lock word is written under the lock of the page
 * it locks (§13.5.4). The A2 boot ROM's otp_access also holds it to
 * PAGE62_LOCK1 or PAGE63_LOCK1, the page it lies on (E15); later ROMs do not,
 * and the model keeps the stricter. */
static uint32_t write_level(uint32_t row)
{
    uint32_t level = higher(key_lock[row / PAGE_ROWS], page_level(row / PAGE_ROWS));

    return row >= LOCK_ROWS ? higher(level, page_level((row - LOCK_ROWS) / 2u)) : level;
}

/* ---- Reads through the aliases */

/* What the sense amplifiers give: a dip of USB_OTP_VDD can change it (E16). */
static uint32_t sensed(uint32_t row)
{
    return row == disturbed_row ? array[row] ^ disturbance : array[row];
}

static uint32_t alias_read(uint32_t offset)
{
    int      guarded = (offset & DATA_GUARDED) != 0u;
    uint32_t row;
    uint16_t low, high;
    int      sound;

    if (!powered) {
        return ALL_ONES;
    }
    row = (offset & DATA_RAW) != 0u ? (offset & DATA_OFFSET) / 4u : (offset & DATA_OFFSET) / 2u;
    if (read_level(row) == INACCESSIBLE) {
        faults += guarded ? 1u : 0u; /* unguarded, all ones and no fault (§13.1.1) */
        return ALL_ONES;
    }
    if ((offset & DATA_RAW) != 0u) {
        return sensed(row);
    }
    /* Two neighbouring rows (§13.1). A guarded read faults when either cannot
     * be corrected (§13.1.1, E17). */
    sound = ecc_decode(sensed(row), &low);
    sound &= ecc_decode(sensed(row + 1u), &high);
    if (guarded && !sound) {
        faults++;
        return ALL_ONES;
    }
    return ((uint32_t)high << 16) | low;
}

volatile uint32_t *rp_otp_reg(uint32_t addr)
{
    settle();
    if ((addr & 3u) != 0u) {
        return NULL;
    }
    if (addr >= SW_LOCK_BASE && addr < SW_LOCK_BASE + 4u * PAGES) {
        cell_is = SW_LOCK;
        cell_page = (addr - SW_LOCK_BASE) / 4u;
        cell = sw_lock[cell_page];
    } else if (addr >= DATA_BASE && addr < DATA_END &&
               ((addr & DATA_RAW) != 0u || (addr & DATA_OFFSET) < 2u * ROWS)) {
        cell_is = DATA;
        cell = alias_read(addr - DATA_BASE);
    } else {
        return NULL;
    }
    cell_was = cell;
    return &cell;
}

/* ---- The boot ROM's otp_access (§5.4.8.21) */

/* Sets the bits of value the row lacks, from bit 0 up, one at a time: the
 * power may go after any of them. The datasheet gives no order. */
static void program(uint32_t row, uint32_t value)
{
    uint32_t bit;

    for (bit = 0u; bit < 24u; bit++) {
        if (powered && (value & ~array[row] & (1u << bit)) != 0u) {
            array[row] |= 1u << bit;
            if (bits_left != 0u && --bits_left == 0u) {
                powered = 0;
            }
        }
    }
}

/* The row's target value: the code, then the polarity. A row that holds one
 * set bit the target lacks takes the target inverted, 23:22 set (§13.6.1). */
static uint32_t ecc_target(uint32_t row, uint16_t data)
{
    uint32_t held = array[row], target = ecc_encode(data);

    if ((held & (held - 1u)) == 0u && (held & ~target) != 0u) {
        target ^= ROW_MASK;
    }
    return target;
}

static int rom_otp_access(uint8_t *buf, uint32_t buf_len, uint32_t row_and_flags)
{
    uint32_t row = row_and_flags & ACCESS_ROW;
    int      ecc = (row_and_flags & ACCESS_ECC) != 0u;
    int      write = (row_and_flags & ACCESS_WRITE) != 0u;
    uint32_t size = ecc ? 2u : 4u, word;
    uint16_t half;

    settle();
    if ((uintptr_t)buf % size != 0u) {
        return RP_OTP_BAD_ALIGNMENT;
    }
    /* The datasheet names no answer for a part of a row or a row past the
     * array: the model refuses both before it touches one. */
    if (buf_len % size != 0u || row > ROWS || buf_len / size > ROWS - row) {
        return RP_OTP_INVALID_ARG;
    }
    for (; buf_len != 0u; buf_len -= size, buf += size, row++) {
        if (!powered || (write ? write_level(row) != READ_WRITE : read_level(row) == INACCESSIBLE)) {
            return RP_OTP_NOT_PERMITTED;
        }
        if (!write) {
            word = sensed(row);
            if (ecc) {
                /* A row the ECC cannot correct: a guarded read takes a bus
                 * fault (§13.1.1), and the ROM's own section names no answer
                 * (§5.4.8.21). The model takes the fault and never answers
                 * OK; the status is its choice, so no caller may rest on it. */
                if (!ecc_decode(word, &half)) {
                    faults++;
                    memset(buf, 0xFF, sizeof half);
                    return RP_OTP_NOT_PERMITTED;
                }
                memcpy(buf, &half, sizeof half);
            } else {
                memcpy(buf, &word, sizeof word);
            }
            continue;
        }
        if (ecc) {
            memcpy(&half, buf, sizeof half);
            word = ecc_target(row, half);
        } else {
            memcpy(&word, buf, sizeof word);
            word &= ROW_MASK;
        }
        if ((array[row] & ~word) != 0u) {
            return RP_OTP_UNSUPPORTED_MODIFICATION;
        }
        program(row, word);
    }
    return RP_OTP_OK;
}

uintptr_t tfw_rp_rom_func(uint32_t code)
{
    return code == ACCESS_CODE ? (uintptr_t)rom_otp_access : 0u;
}

/* ---- The part */

void rp_otp_reset(void)
{
    uint32_t page, keys;

    settle();
    powered = 1;
    bits_left = 0u;
    running = RP_OTP_SECURE;
    /* The power-up state machine loads the lock registers from the lock pages
     * (§13.3.4): LOCK1's S and NS bits lie as SW_LOCK's do (§13.5.3). A lock
     * programmed since has no effect before this. */
    for (page = 0u; page < PAGES; page++) {
        sw_lock[page] = (uint8_t)(voted(LOCK_ROWS + 2u * page + 1u) & 0xFu);
        /* With a key registered and none entered, bit 6 gives the level of
         * reads and writes alike (§13.5.2). The section makes no difference
         * between a read key (bits 5:3) and a write key (2:0) here, so a page
         * with only a write key can be closed to reads. */
        keys = voted(LOCK_ROWS + 2u * page);
        key_lock[page] = (uint8_t)((keys & 0x3Fu) == 0u ? READ_WRITE :
                                   (keys & 0x40u) != 0u ? INACCESSIBLE : READ_ONLY);
    }
}

void rp_otp_blank(void)
{
    cell_is = NONE;
    memset(array, 0, sizeof array);
    faults = 0u;
    disturbance = 0u;
    /* The locks the factory programs (§13.5.5): page 0 read-only to all;
     * pages 1, 2 and 62 read-only to Non-secure code; page 63 to the
     * bootloader too. The section goes on to call lock words 2 to 61
     * unprogrammed, against its own list for page 2. The list is followed: a
     * Non-secure read-only page reads the same, and no Non-secure code
     * programs (§13.3.1). */
    array[LOCK_ROWS + 2u * 0u + 1u] = 0x151515u;
    array[LOCK_ROWS + 2u * 1u + 1u] = 0x040404u;
    array[LOCK_ROWS + 2u * 2u + 1u] = 0x040404u;
    array[LOCK_ROWS + 2u * 62u + 1u] = 0x040404u;
    array[LOCK_ROWS + 2u * 63u + 1u] = 0x141414u;
    rp_otp_reset();
}

void rp_otp_run_as(rp_otp_state_t state)
{
    settle();
    running = state;
}

uint32_t rp_otp_faults(void)
{
    settle();
    return faults;
}

uint32_t rp_otp_row(uint32_t row)
{
    return array[row % ROWS];
}

void rp_otp_disturb(uint32_t row, uint32_t mask)
{
    settle();
    disturbed_row = row;
    disturbance = mask & ROW_MASK;
}

void rp_otp_cut_after(uint32_t n)
{
    settle();
    bits_left = n;
}

int rp_otp_powered(void)
{
    return powered;
}
