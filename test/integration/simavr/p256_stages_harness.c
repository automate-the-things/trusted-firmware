/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The cycle probe of the soft root's ATTEST_CERT mint (#55 slice 3; make
 * p256-stages-run): runs test/bench/p256_stages.c under simavr and prints the
 * cycles and the 16 MHz seconds each stage took, from the GPIOR0 marker writes.
 * Exits non-zero when the run does not reach its end marker, a call failed,
 * or the first mint passes the limit given as the second
 * argument in milliseconds (0: no limit).
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <simavr/sim_avr.h>
#include <simavr/sim_elf.h>
#include <simavr/sim_io.h>

/* GPIOR0's data-space address on the ATmega640/1280/2560. */
#define GPIOR0_ADDR 0x3Eu

static const char *const stage_name[] = {
    "",
    "first mint: pubkey (derive: one multiplication)",
    "first mint: TBS SHA-256 (505 bytes)",
    "first mint: sign: the scalar (compares, hashes)",
    "first mint: sign: RFC 6979 + ECDSA (one mult.)",
    "later mint: pubkey (the kept point)",
    "later mint: TBS SHA-256 (505 bytes)",
    "later mint: sign: the scalar (compares, hashes)",
    "later mint: sign: RFC 6979 + ECDSA (one mult.)",
};

static avr_cycle_count_t stamp[256];
static uint8_t last = 0u;
static int done = 0;

/* The last RING instructions' word addresses and stack pointers, printed when
 * the image crashes. */
#define RING 48u
static uint32_t ring_pc[RING];
static uint16_t ring_sp[RING];
static unsigned ring_at;

static void on_marker(avr_t *avr, avr_io_addr_t addr, uint8_t v, void *param)
{
    (void)addr;
    (void)param;
    stamp[v] = avr->cycle;
    last = v;
    if (v >= 0xFEu) {
        stamp[0xFF] = avr->cycle;
        done = 1;
    }
}

int main(int argc, char **argv)
{
    elf_firmware_t fw;
    avr_t *avr;
    unsigned long limit_ms;
    double hz;
    double total;
    unsigned i;
    int ok;
    int st;
    uint16_t watch;
    uint8_t watched;

    if (argc < 2) {
        fprintf(stderr, "usage: %s p256_stages.elf [limit_ms]\n", argv[0]);
        return 2;
    }
    limit_ms = argc > 2 ? strtoul(argv[2], NULL, 10) : 0ul;
    memset(&fw, 0, sizeof fw);
    if (elf_read_firmware(argv[1], &fw) != 0) {
        fprintf(stderr, "p256-stages: cannot read %s\n", argv[1]);
        return 2;
    }
    fw.frequency = 16000000u;
    avr = avr_make_mcu_by_name("atmega2560");
    if (avr == NULL) {
        return 2;
    }
    avr_init(avr);
    avr_load_firmware(avr, &fw);
    avr_register_io_write(avr, GPIOR0_ADDR, on_marker, NULL);

    /* P256_STAGES_WATCH=<data address>: report every change of that byte and
     * the instruction that made it (finding what overwrote a stack slot). */
    watch = getenv("P256_STAGES_WATCH") != NULL
                ? (uint16_t)strtoul(getenv("P256_STAGES_WATCH"), NULL, 0) : 0u;
    watched = watch != 0u ? avr->data[watch] : 0u;
    st = cpu_Running;
    while (!done) {
        ring_pc[ring_at % RING] = avr->pc;
        ring_sp[ring_at % RING] = (uint16_t)(avr->data[0x5D] | (avr->data[0x5E] << 8));
        ring_at++;
        st = avr_run(avr);
        if (watch != 0u && avr->data[watch] != watched) {
            fprintf(stderr, "p256-stages: watch 0x%04X: 0x%02X -> 0x%02X at pc 0x%05X (cycle %llu)\n",
                    watch, watched, avr->data[watch], (unsigned)ring_pc[(ring_at - 1u) % RING],
                    (unsigned long long)avr->cycle);
            watched = avr->data[watch];
        }
        if (st == cpu_Done || st == cpu_Crashed) {
            break;
        }
    }
    if (!done) {
        fprintf(stderr, "p256-stages: the image stopped (state %d, pc 0x%05X, cycle %llu) after stage %u\n",
                st, (unsigned)avr->pc, (unsigned long long)avr->cycle, last);
        for (i = 0u; i < RING; i++) {
            unsigned k = (ring_at + i) % RING;
            fprintf(stderr, "p256-stages:   pc 0x%05X sp 0x%04X\n", (unsigned)ring_pc[k], ring_sp[k]);
        }
        return 1;
    }
    ok = last == 0xFFu;

    hz = (double)fw.frequency;
    for (i = 1u; i <= 8u; i++) {
        avr_cycle_count_t end = stamp[i + 1u];
        avr_cycle_count_t n = end - stamp[i];
        printf("p256-stages: %-48s %12llu cycles %9.3f s\n", stage_name[i],
               (unsigned long long)n, (double)n / hz);
    }
    /* The limit bounds the first mint, the slower. */
    total = (double)(stamp[5] - stamp[1]) / hz;   /* stage 9, the check, is not timed */
    printf("p256-stages: %-48s %12llu cycles %9.3f s\n", "the first mint",
           (unsigned long long)(stamp[5] - stamp[1]), total);
    printf("p256-stages: %-48s %12llu cycles %9.3f s\n", "a later mint",
           (unsigned long long)(stamp[9] - stamp[5]),
           (double)(stamp[9] - stamp[5]) / hz);
    if (!ok) {
        fprintf(stderr, "p256-stages: a call in the mint failed (end marker 0x%02X)\n", last);
        return 1;
    }
    if (limit_ms != 0ul && total * 1000.0 > (double)limit_ms) {
        fprintf(stderr, "p256-stages: the first mint took %.3f s, over %lu ms\n", total, limit_ms);
        return 1;
    }
    return 0;
}
