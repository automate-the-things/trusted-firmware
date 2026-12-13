/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The p256 stage probe's budget covers a healthy run at every micro-ecc level
 * (Codex round 3 on #1599: one 120 s cap stopped the level-0 build inside its
 * first 264.4 s multiplication). Host-only: the harness itself needs simavr.
 */
#include "unity.h"
#include "p256_stages_budget.h"

/* Five multiplications at the slowest measured time for the level. */
#define RUN_CYCLES(s_per_mult) ((unsigned long long)(5.0 * (s_per_mult) * 16e6))

void setUp(void)    {}
void tearDown(void) {}

static void test_level_0_covers_both_mints_and_the_check(void)
{
    TEST_ASSERT_TRUE(p256_stages_cycle_budget(0u) >= RUN_CYCLES(265.1));
}

static void test_levels_1_and_2_cover_both_mints_and_the_check(void)
{
    TEST_ASSERT_TRUE(p256_stages_cycle_budget(1u) >= RUN_CYCLES(5.1));
    TEST_ASSERT_TRUE(p256_stages_cycle_budget(2u) >= RUN_CYCLES(5.1));
}

/* A fast build that hangs is still stopped well before the slow one's run. */
static void test_a_fast_level_keeps_a_short_cap(void)
{
    TEST_ASSERT_TRUE(p256_stages_cycle_budget(2u) <= 16000000ull * 120ull);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_level_0_covers_both_mints_and_the_check);
    RUN_TEST(test_levels_1_and_2_cover_both_mints_and_the_check);
    RUN_TEST(test_a_fast_level_keeps_a_short_cap);
    return UNITY_END();
}
