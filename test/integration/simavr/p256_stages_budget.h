/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The cycle budget of the p256 stage probe (test/integration/simavr/
 * p256_stages_harness.c), by the micro-ecc level the image was built at
 * (FW_UECC_OPT). The run makes five point multiplications: the first mint's
 * public key and signature, the later mint's signature (its public key is the
 * kept point) and the check's two. docs/ethernet-transport/test-matrix.md
 * records one at 264.4 to 265.1 s of the 2560's 16 MHz at level 0 and under
 * 5.1 s at levels 1 and 2: about 1 325 s and 26 s for the whole run. The
 * budget leaves headroom over both; past it the image is lost.
 */
#ifndef P256_STAGES_BUDGET_H
#define P256_STAGES_BUDGET_H

#define P256_STAGES_HZ 16000000ull

static inline unsigned long long p256_stages_cycle_budget(unsigned level)
{
    return P256_STAGES_HZ * (level == 0u ? 2400ull : 120ull);
}

#endif
