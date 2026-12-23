/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The cycle probe of the soft root's ATTEST_CERT mint (#55 slice 3; make
 * p256-stages-run): runs test/bench/p256_stages.c under simavr and prints the
 * cycles and the 16 MHz seconds each stage took, from the GPIOR0 marker writes.
 * Exits non-zero when a call failed, or when the run does not reach its end
 * marker: the image stopped, or it ran past CYCLE_CAP simulated cycles, the
 * budget of its micro-ecc level (p256_stages_budget.h; a loop that never
 * writes the marker), reported with the last stage it reached. A
 * second argument lowers the cap, for the target's own hang test only.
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

#include "p256_stages_budget.h"

/* The budget of the level the image was built at (mk/boot.mk passes it). */
#ifndef P256_STAGES_UECC_OPT
#error "P256_STAGES_UECC_OPT: the micro-ecc level of the probed image"
#endif
#define CYCLE_CAP p256_stages_cycle_budget(P256_STAGES_UECC_OPT)

static const char *const stage_name[] = {
    "",
    "first mint: pubkey (derive: one multiplication)",
    "first mint: TBS digest (claims, 416-byte template)",
    "first mint: sign: the scalar (compares, hashes)",
    "first mint: sign: RFC 6979 + ECDSA (one mult.)",
    "later mint: pubkey (the kept point)",
    "later mint: TBS digest (claims, 416-byte template)",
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
    unsigned long long cap;
    double hz;
    double total;
    unsigned i;
    int ok;
    int st;

    if (argc < 2) {
        fprintf(stderr, "usage: %s p256_stages.elf [cycle_cap]\n", argv[0]);
        return 2;
    }
    cap = argc > 2 ? strtoull(argv[2], NULL, 10) : 0ull;
    if (cap == 0ull || cap > CYCLE_CAP) {
        cap = CYCLE_CAP;
    }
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

    st = cpu_Running;
    while (!done) {
        ring_pc[ring_at % RING] = avr->pc;
        ring_sp[ring_at % RING] = (uint16_t)(avr->data[0x5D] | (avr->data[0x5E] << 8));
        ring_at++;
        st = avr_run(avr);
        if (st == cpu_Done || st == cpu_Crashed) {
            break;
        }
        if (avr->cycle >= cap) {
            fprintf(stderr, "p256-stages: no end marker within %llu cycles (%.1f s at 16 MHz), "
                            "last stage %u\n",
                    cap, (double)cap / 16e6, last);
            return 1;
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
    return 0;
}
