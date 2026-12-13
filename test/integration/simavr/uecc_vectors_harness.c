/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Runs test/bench/uecc_avr_vectors.c, micro-ecc's AVR assembly against known
 * answers, on the 2560 under simavr (#55 slice 3; make uecc-avr-vectors-run).
 * The image writes each check's number to GPIOR0 before it runs and ends with
 * 0xFF (every check passed) or 0xFE (one failed). Exits non-zero unless the
 * end marker is 0xFF, naming the last check started.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <simavr/sim_avr.h>
#include <simavr/sim_elf.h>
#include <simavr/sim_io.h>

/* GPIOR0's data-space address on the ATmega640/1280/2560. */
#define GPIOR0_ADDR 0x3Eu

/* 60 s of the 2560's 16 MHz: the program takes a few seconds; past this it
 * is lost. */
#define CYCLE_CAP (16000000ull * 60ull)

static const char *const check_name[] = {
    "",
    "add: (2^256 - 1) + 1, carry out of the top byte",
    "sub: 0 - 1, borrow out of the top byte",
    "add: (2^255 - 1) twice, the result aliasing the right operand",
    "modAdd: (p - 1) + 1 mod p",
    "modSub: 0 - 1 mod p",
    "modAdd: (n - 1) + (n - 1) mod n",
    "rshift1 and add: n >> 1 doubled, plus one",
    "RFC 6979 A.2.5: the public point",
    "RFC 6979 A.2.5: the SHA-256 \"sample\" signature",
    "RFC 6979 A.2.5: the signature verifies",
};

static uint8_t check = 0u;
static uint8_t end = 0u;

static void on_marker(avr_t *avr, avr_io_addr_t addr, uint8_t v, void *param)
{
    (void)avr;
    (void)addr;
    (void)param;
    if (v >= 0xFEu) {
        end = v;
    } else {
        check = v;
    }
}

int main(int argc, char **argv)
{
    elf_firmware_t fw;
    avr_t *avr;
    int st = cpu_Running;

    if (argc != 2) {
        fprintf(stderr, "usage: %s uecc_avr_vectors.elf\n", argv[0]);
        return 2;
    }
    memset(&fw, 0, sizeof fw);
    if (elf_read_firmware(argv[1], &fw) != 0) {
        fprintf(stderr, "uecc-avr-vectors: cannot read %s\n", argv[1]);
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

    while (end == 0u && avr->cycle < CYCLE_CAP) {
        st = avr_run(avr);
        if (st == cpu_Done || st == cpu_Crashed) {
            break;
        }
    }
    if (end == 0xFFu) {
        printf("uecc-avr-vectors: %u checks passed (%.3f s at 16 MHz)\n", (unsigned)check,
               (double)avr->cycle / 16e6);
        return 0;
    }
    fprintf(stderr, "uecc-avr-vectors: %s at check %u (%s), state %d, cycle %llu\n",
            end == 0xFEu ? "FAILED" : "no end marker", (unsigned)check,
            check < sizeof check_name / sizeof check_name[0] ? check_name[check] : "?", st,
            (unsigned long long)avr->cycle);
    return 1;
}
