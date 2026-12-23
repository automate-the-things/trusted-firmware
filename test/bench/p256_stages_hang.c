/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * A mint that never ends, for the cycle probe's own test (make
 * p256-stages-hang-test, #55): it reaches stage 2 and loops without writing the
 * end marker, so test/integration/simavr/p256_stages_harness.c must stop it at
 * its cycle cap and name stage 2, never run forever. Test-only.
 */

#include <stdint.h>

#define BENCH_MARK (*(volatile uint8_t *)(TFW_BENCH_MARK_ADDR))

int main(void)
{
    BENCH_MARK = 1u;
    BENCH_MARK = 2u;
    for (;;) {
    }
}
