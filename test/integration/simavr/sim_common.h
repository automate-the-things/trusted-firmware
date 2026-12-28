/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Running a test/bench image on the 2560 under simavr until it writes its end
 * marker to GPIOR0: what p256_stages_harness.c and uecc_vectors_harness.c share.
 */
#ifndef TFW_TEST_SIM_COMMON_H
#define TFW_TEST_SIM_COMMON_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <simavr/sim_avr.h>
#include <simavr/sim_elf.h>
#include <simavr/sim_io.h>

/* GPIOR0's data-space address on the ATmega640/1280/2560. */
#define SIM_GPIOR0_ADDR 0x3Eu

#define SIM_F_CPU_HZ 16000000u

/* The ELF image at path on a reset 2560, on_marker called for every GPIOR0
 * write; NULL when the image cannot be read, reported under the name tool, or
 * simavr has no 2560. */
static inline avr_t *sim_load(const char *tool, const char *path, avr_io_write_t on_marker)
{
    elf_firmware_t fw;
    avr_t *avr;

    memset(&fw, 0, sizeof fw);
    if (elf_read_firmware(path, &fw) != 0) {
        fprintf(stderr, "%s: cannot read %s\n", tool, path);
        return NULL;
    }
    fw.frequency = SIM_F_CPU_HZ;
    avr = avr_make_mcu_by_name("atmega2560");
    if (avr == NULL) {
        return NULL;
    }
    avr_init(avr);
    avr_load_firmware(avr, &fw);
    avr_register_io_write(avr, SIM_GPIOR0_ADDR, on_marker, NULL);
    return avr;
}

/* Runs until *end, which the marker callback sets, is not 0, the image stops,
 * or avr->cycle reaches cap; returns simavr's last state. before_step, unless
 * NULL, is called ahead of each instruction. */
static inline int sim_run(avr_t *avr, const uint8_t *end, unsigned long long cap,
                          void (*before_step)(const avr_t *avr))
{
    int st = cpu_Running;

    while (*end == 0u && avr->cycle < cap) {
        if (before_step != NULL) {
            before_step(avr);
        }
        st = avr_run(avr);
        if (st == cpu_Done || st == cpu_Crashed) {
            break;
        }
    }
    return st;
}

#endif
