/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * A model of the RP2350's random number generator for the host tests, after
 * [RP-DS] release 8 (docs/reference/README.md) section 12.12, with the two
 * RESETS registers that hold it (§7.5.3). One suite includes it, so its state
 * is in the header. Its data is a fixed sequence: nothing here is random.
 *
 * Its constants are its own and not soc_regs.h's, so that a wrong one there
 * disagrees with the model instead of moving it.
 *
 * Time is counted in reads of RNG_ISR: a block of 192 bits ends some reads
 * after the source is enabled, as the test scripted it.
 *
 * Not modelled: the interrupt mask and RNG_ICR, TRNG_VALID, the statistics,
 * the self test, TRNG_SW_RESET, setting a check's bypass, and what the block
 * does after its result was read. The time a block takes and how often a check
 * fails depend on the part. rp_trng_reg answers NULL for a register it does
 * not hold.
 */
#ifndef RP_TRNG_MODEL_H
#define RP_TRNG_MODEL_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define RP_TRNG_WORDS 6u /* EHR_DATA0-5, 192 bits (table 1378) */

/* How a block ends. The three checks are RNG_ISR's (table 1374). */
typedef enum {
    RP_TRNG_GOOD,
    RP_TRNG_AUTOCORR,       /* the generator stops until it is reset */
    RP_TRNG_CRNGT,
    RP_TRNG_VON_NEUMANN,
    RP_TRNG_NEVER_ENDS,
    RP_TRNG_STAYS_IN_RESET  /* RESET_DONE never comes */
} rp_trng_end_t;

static struct {
    uint32_t      ehr[RP_TRNG_WORDS];
    uint32_t      isr, source, sample_count, config;
    uint32_t      ran_sample_count, ran_config; /* as the source was last enabled */
    int           in_reset;
    uint32_t      reset_reads; /* of RESET_DONE since the block was let go */
    uint32_t      isr_reads;   /* since the source was enabled */
    uint32_t      started;     /* resets let go since rp_trng_power_up */
    uint32_t      misused;
    uint32_t      failing;     /* the start that ends as `end` */
    rp_trng_end_t end;
    /* The one access in flight, settled by the next call: the hook hands out a
     * pointer and cannot see the store. */
    volatile uint32_t cell;
    uint32_t          cell_addr;
} rp_trng;

/* Word i of the block that start number n (from 0) gives. */
static inline uint32_t rp_trng_word(uint32_t n, uint32_t i)
{
    return (n * RP_TRNG_WORDS + i + 1u) * 0x9E3779B1u;
}

static inline void rp_trng_clear(void)
{
    memset(rp_trng.ehr, 0, sizeof rp_trng.ehr);
    rp_trng.isr = rp_trng.source = rp_trng.config = rp_trng.isr_reads = 0u;
    rp_trng.sample_count = 0xFFFFu; /* table 1380 */
}

/* The block as the boot ROM leaves it: running, its three checks bypassed and
 * a block of raw samples ready (§12.12.4.1). */
static inline void rp_trng_power_up(void)
{
    memset(&rp_trng, 0, sizeof rp_trng);
    rp_trng_clear();
    memset(rp_trng.ehr, 0x55, sizeof rp_trng.ehr);
    rp_trng.isr = 1u;
    rp_trng.source = 1u;
    rp_trng.failing = UINT32_MAX;
}

/* The start `ahead` starts from now ends this way; every other one is good. */
static inline void rp_trng_script(uint32_t ahead, rp_trng_end_t end)
{
    rp_trng.failing = rp_trng.started + ahead;
    rp_trng.end = end;
}

static inline void rp_trng_settle(void)
{
    uint32_t written = rp_trng.cell;

    switch (rp_trng.cell_addr) {
    case 0x40022000u: /* RESETS.RESET, the set alias (§2.1.3); TRNG is bit 25 */
        rp_trng.misused += (written & ~(1u << 25)) != 0u ? 1u : 0u;
        if (written != 0u) {
            rp_trng.in_reset = 1;
            rp_trng_clear();
        }
        break;
    case 0x40023000u: /* the clear alias */
        rp_trng.misused += (written & ~(1u << 25)) != 0u ? 1u : 0u;
        if (written != 0u && rp_trng.in_reset) {
            rp_trng.in_reset = 0;
            rp_trng.reset_reads = 0u;
            rp_trng.started++;
        }
        break;
    case 0x400F010Cu: rp_trng.config = written; break;       /* TRNG_CONFIG */
    case 0x400F0130u: rp_trng.sample_count = written; break; /* SAMPLE_CNT1 */
    case 0x400F012Cu:                                        /* RND_SOURCE_ENABLE */
        rp_trng.source = written & 1u;
        rp_trng.ran_sample_count = rp_trng.sample_count;
        rp_trng.ran_config = rp_trng.config;
        break;
    default: break;
    }
    rp_trng.cell_addr = 0u;
}

static inline rp_trng_end_t rp_trng_this_end(void)
{
    return rp_trng.started == rp_trng.failing + 1u ? rp_trng.end : RP_TRNG_GOOD;
}

static inline int rp_trng_ready(void)
{
    return !rp_trng.in_reset && rp_trng_this_end() != RP_TRNG_STAYS_IN_RESET &&
           (rp_trng.started == 0u || rp_trng.reset_reads >= 3u);
}

/* A read of RNG_ISR: the source runs until a block or a failed check
 * (§12.12.3). A failed check gives no data. */
static inline uint32_t rp_trng_read_isr(void)
{
    uint32_t i;

    if (rp_trng.isr == 0u && rp_trng.source != 0u && ++rp_trng.isr_reads > 5u) {
        switch (rp_trng_this_end()) {
        case RP_TRNG_AUTOCORR:    rp_trng.isr = 1u << 1; break;
        case RP_TRNG_CRNGT:       rp_trng.isr = 1u << 2; break;
        case RP_TRNG_VON_NEUMANN: rp_trng.isr = 1u << 3; break;
        case RP_TRNG_GOOD:
            rp_trng.isr = 1u;
            for (i = 0u; i < RP_TRNG_WORDS; i++) {
                rp_trng.ehr[i] = rp_trng_word(rp_trng.started - 1u, i);
            }
            break;
        default: break;
        }
    }
    return rp_trng.isr;
}

/* The register at addr, for the test's tfw_cm_model_reg. A register of a block
 * still in reset is a misuse; the datasheet gives the access no answer. */
static inline volatile uint32_t *rp_trng_reg(uint32_t addr)
{
    uint32_t i;

    rp_trng_settle();
    rp_trng.cell = 0u;
    if (addr == 0x40020008u) { /* RESET_DONE */
        rp_trng.reset_reads++;
        rp_trng.cell = rp_trng_ready() ? 1u << 25 : 0u;
        return &rp_trng.cell;
    }
    if (addr != 0x40022000u && addr != 0x40023000u) {
        switch (addr) {
        case 0x400F0104u: rp_trng.cell = rp_trng_read_isr(); break;
        case 0x400F010Cu: rp_trng.cell = rp_trng.config; break;
        case 0x400F0130u: rp_trng.cell = rp_trng.sample_count; break;
        case 0x400F012Cu: rp_trng.cell = rp_trng.source; break;
        default:
            i = (addr - 0x400F0114u) / 4u; /* EHR_DATA0-5 */
            if (addr % 4u != 0u || addr < 0x400F0114u || i >= RP_TRNG_WORDS) {
                return NULL;
            }
            rp_trng.cell = rp_trng.ehr[i];
            if (i == RP_TRNG_WORDS - 1u) {
                memset(rp_trng.ehr, 0, sizeof rp_trng.ehr); /* §12.12.3 */
            }
            break;
        }
        rp_trng.misused += rp_trng_ready() ? 0u : 1u;
    }
    rp_trng.cell_addr = addr;
    return &rp_trng.cell;
}

/* The starts since rp_trng_power_up: 0 is a generator nobody touched. */
static inline uint32_t rp_trng_started(void)
{
    rp_trng_settle();
    return rp_trng.started;
}

/* Whether the block is held in reset: source off and no result left in it. */
static inline int rp_trng_is_off(void)
{
    rp_trng_settle();
    return rp_trng.in_reset;
}

static inline uint32_t rp_trng_misused(void)
{
    rp_trng_settle();
    return rp_trng.misused;
}

#endif /* RP_TRNG_MODEL_H */
