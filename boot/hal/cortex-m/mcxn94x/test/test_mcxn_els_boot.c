/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* boot/hal/cortex-m/mcxn94x/test/test_mcxn_els_boot.c -- tfw-boot's DICE
 * layer 0 on the MCXN947's ELS (boot_els.c, #426 slice 5) over the slice 3
 * register model of test/unit/test_mcxn94x_els.c: every ELS and clock
 * access lands in the model through test/model/cortex-m/mcxn94x/cm_regs.h,
 * and the model runs each command against its key slots.
 *
 * boot_main.c calls tfw_boot_cdi_init() before the verify and
 * tfw_boot_cdi_derive() only from tfw_boot_hand_over(), after the verify
 * accepted the image (test_boot_main_seq, test_boot_hand_over_*). Here:
 * the init issues no ELS access, so a refused image, which gets no
 * further than it, issues no ELS command; the derive's commands, their
 * order and their data; and a failed derive leaves no slot live and never
 * reaches the handover.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "boot_cdi.h"
#include "tfw/boot.h"
#include "els.h"
#include "els_regs.h"
#include "boot_els.h"
#include "mcxn_model.h"

#define A(off)        (TFW_ELS_BASE + (off))
#define A_REFCLK_SET  (TFW_MCXN_SYSCON_BASE + 0x964u)
#define A_AHBCLKSET2  (TFW_MCXN_SYSCON_BASE + 0x220u + 4u * 2u)
#define R(off)        els[(off) / 4u]
#define OPN_ERR       0x2u

#define DUK  TFW_BOOT_ELS_DUK_SLOT
#define L0   TFW_BOOT_ELS_L0_SLOT
#define CDI  TFW_BOOT_ELS_CDI_SLOT
#define KP_DUK (TFW_ELS_KP_SIZE_256 | TFW_ELS_KP_ACTIVE | TFW_ELS_KP_UDUK | \
                TFW_ELS_KP_UCKDF | TFW_ELS_KP_UHKDF)

/* ---- the model (slice 3's, the commands this tier issues) --------------- */

typedef struct {
    uint32_t ctrl, kidx0, kidx1, kpropin, src0;
} cmd_t;

static uint32_t els[0x200u / 4u];
static uint32_t refclk, ahbset2;
static size_t nlog;
static cmd_t cmds[16];
static size_t ncmd;
static int pending;
static uint32_t busy_left;
static uint32_t err_cmd;   /* 0: none (no command is 0 here) */

static uint32_t cmd_of(const cmd_t *c)
{
    return (c->ctrl & TFW_ELS_CTRL_CMD_MASK) >> TFW_ELS_CTRL_CMD_SHIFT;
}

static uint32_t *ks(uint32_t n)
{
    return &R(TFW_ELS_KS_OFF(n));
}

static int apply(const cmd_t *c)
{
    uint32_t cmd = cmd_of(c);

    switch (cmd) {
    case TFW_ELS_CMD_KDELETE:
        *ks(c->kidx0) = 0u;
        return 0;
    case TFW_ELS_CMD_CKDF:
    case TFW_ELS_CMD_HKDF:
        if ((*ks(c->kidx0) & TFW_ELS_KP_ACTIVE) == 0u ||
            (*ks(c->kidx0) & (cmd == TFW_ELS_CMD_CKDF ? TFW_ELS_KP_UCKDF : TFW_ELS_KP_UHKDF)) == 0u) {
            return 1;
        }
        *ks(c->kidx1) = c->kpropin;
        return 0;
    default:
        return 1;
    }
}

static void complete(void)
{
    const cmd_t *c = &cmds[ncmd - 1u];
    int err = apply(c);

    if (cmd_of(c) == err_cmd) {
        err = 1;
        err_cmd = 0;
    }
    R(TFW_ELS_STATUS_OFF) &= ~TFW_ELS_STATUS_BUSY;
    if (err) {
        R(TFW_ELS_STATUS_OFF) |= TFW_ELS_STATUS_ERR;
        R(TFW_ELS_ERR_STATUS_OFF) = OPN_ERR;
    }
    pending = 0;
}

static void step(void)
{
    if (R(TFW_ELS_ERR_STATUS_CLR_OFF) & TFW_ELS_ERR_CLR) {
        R(TFW_ELS_ERR_STATUS_CLR_OFF) = 0u;
        R(TFW_ELS_ERR_STATUS_OFF) = 0u;
        R(TFW_ELS_STATUS_OFF) &= ~TFW_ELS_STATUS_ERR;
    }
    if (R(TFW_ELS_CTRL_OFF) & TFW_ELS_CTRL_START) {
        cmd_t *c;

        TEST_ASSERT_FALSE_MESSAGE(pending, "a command started while ELS was busy");
        TEST_ASSERT_TRUE(ncmd < sizeof cmds / sizeof cmds[0]);
        c = &cmds[ncmd++];
        c->ctrl = R(TFW_ELS_CTRL_OFF);
        c->kidx0 = R(TFW_ELS_KIDX0_OFF);
        c->kidx1 = R(TFW_ELS_KIDX1_OFF);
        c->kpropin = R(TFW_ELS_KPROPIN_OFF);
        c->src0 = R(TFW_ELS_DMA_SRC0_OFF);
        TEST_ASSERT_TRUE(c->kidx0 < TFW_ELS_SLOTS && c->kidx1 < TFW_ELS_SLOTS);
        R(TFW_ELS_CTRL_OFF) &= ~TFW_ELS_CTRL_START;
        R(TFW_ELS_STATUS_OFF) |= TFW_ELS_STATUS_BUSY;
        R(TFW_ELS_STATUS_OFF) &= ~TFW_ELS_STATUS_ERR;
        busy_left = 1u;
        pending = 1;
    }
}

volatile uint32_t *tfw_mcxn_model_reg(uintptr_t addr)
{
    step();
    nlog++;
    if (addr == A_REFCLK_SET) {
        return &refclk;
    }
    if (addr == A_AHBCLKSET2) {
        return &ahbset2;
    }
    TEST_ASSERT_TRUE_MESSAGE(addr >= TFW_ELS_BASE && addr < TFW_ELS_BASE + sizeof els &&
                             (addr & 3u) == 0u, "access outside ELS and its clocks");
    if (addr == A(TFW_ELS_STATUS_OFF) && pending && --busy_left == 0u) {
        complete();
    }
    return &els[(addr - TFW_ELS_BASE) / 4u];
}

/* ---- the tests ---------------------------------------------------------- */

static uint8_t measurement[TFW_BOOT_MEASURE_LEN];
static uint8_t cdi[TFW_BOOT_MEASURE_LEN];

void setUp(void)
{
    size_t i;

    memset(els, 0, sizeof els);
    refclk = ahbset2 = 0u;
    nlog = ncmd = 0u;
    pending = 0;
    busy_left = 0u;
    err_cmd = 0u;
    *ks(DUK) = KP_DUK;
    for (i = 0; i < sizeof measurement; i++) {
        measurement[i] = (uint8_t)(0x30u + i);
    }
    memset(cdi, 0xEE, sizeof cdi);
}

void tearDown(void) {}

static void assert_cmd(size_t i, uint32_t cmd, uint32_t k0)
{
    TEST_ASSERT_TRUE(i < ncmd);
    TEST_ASSERT_EQUAL_UINT32(cmd, cmd_of(&cmds[i]));
    TEST_ASSERT_EQUAL_UINT32(k0, cmds[i].kidx0);
}

static void assert_cdi_zero(void)
{
    static const uint8_t zero[TFW_BOOT_MEASURE_LEN];

    TEST_ASSERT_EQUAL_UINT8_ARRAY(zero, cdi, sizeof cdi);
}

/* The init runs before the verify: no ELS or clock access at all, so a
 * refused image, which stops after it, has issued no ELS command. */
static void test_init_before_verify_touches_no_register(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_init());
    TEST_ASSERT_EQUAL_size_t(0u, nlog);
    TEST_ASSERT_EQUAL_size_t(0u, ncmd);
    TEST_ASSERT_EQUAL_UINT32(KP_DUK, *ks(DUK));
    TEST_ASSERT_EQUAL_UINT32(0u, *ks(L0));
    TEST_ASSERT_EQUAL_UINT32(0u, *ks(CDI));
}

/* After a good verify: CKDF from the device key into the intermediate,
 * HKDF from the intermediate into the CDI slot over the measured hash,
 * the intermediate deleted, and the CDI kept in its slot, never in RAM. */
static void test_derive_after_verify(void)
{
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_derive(measurement, cdi));
    TEST_ASSERT_EQUAL_size_t(3u, ncmd);
    assert_cmd(0, TFW_ELS_CMD_CKDF, DUK);
    TEST_ASSERT_EQUAL_UINT32(L0, cmds[0].kidx1);
    TEST_ASSERT_EQUAL_UINT32(TFW_BOOT_ELS_L0_PROPS, cmds[0].kpropin);
    assert_cmd(1, TFW_ELS_CMD_HKDF, L0);
    TEST_ASSERT_EQUAL_UINT32(CDI, cmds[1].kidx1);
    TEST_ASSERT_EQUAL_UINT32(TFW_BOOT_ELS_CDI_PROPS, cmds[1].kpropin);
    assert_cmd(2, TFW_ELS_CMD_KDELETE, L0);
    TEST_ASSERT_NOT_EQUAL(0u, refclk);
    TEST_ASSERT_NOT_EQUAL(0u, ahbset2);
    TEST_ASSERT_EQUAL_UINT32(0u, *ks(L0));
    TEST_ASSERT_EQUAL_UINT32(TFW_BOOT_ELS_CDI_PROPS, *ks(CDI));
    TEST_ASSERT_EQUAL_UINT32(KP_DUK, *ks(DUK));
    assert_cdi_zero();
}

/* The derivation data is the measured hash: the HKDF's DMA source is the
 * measurement boot_main.c passed in, unaltered. */
static void test_derivation_data_is_measurement(void)
{
    uint8_t copy[TFW_BOOT_MEASURE_LEN];

    memcpy(copy, measurement, sizeof copy);
    TEST_ASSERT_EQUAL(TFW_OK, tfw_boot_cdi_derive(measurement, cdi));
    assert_cmd(1, TFW_ELS_CMD_HKDF, L0);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(uintptr_t)measurement, cmds[1].src0);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(copy, measurement, sizeof copy);
}

static void assert_failed_derive(tfw_status_t st)
{
    TEST_ASSERT_NOT_EQUAL(TFW_OK, st);
    TEST_ASSERT_EQUAL_UINT32(0u, *ks(L0));
    TEST_ASSERT_EQUAL_UINT32(0u, *ks(CDI));
    assert_cdi_zero();
    /* The last two commands are the scrub; no command follows it. */
    TEST_ASSERT_TRUE(ncmd >= 2u);
    assert_cmd(ncmd - 2u, TFW_ELS_CMD_KDELETE, L0);
    assert_cmd(ncmd - 1u, TFW_ELS_CMD_KDELETE, CDI);
}

/* A failed CKDF: the intermediate never became live, and no HKDF runs. */
static void test_ckdf_failure_leaves_no_slot(void)
{
    err_cmd = TFW_ELS_CMD_CKDF;
    assert_failed_derive(tfw_boot_cdi_derive(measurement, cdi));
    assert_cmd(0, TFW_ELS_CMD_CKDF, DUK);
}

/* A failed HKDF after a good CKDF: the live intermediate is deleted. */
static void test_hkdf_failure_leaves_no_slot(void)
{
    err_cmd = TFW_ELS_CMD_HKDF;
    assert_failed_derive(tfw_boot_cdi_derive(measurement, cdi));
    assert_cmd(1, TFW_ELS_CMD_HKDF, L0);
}

/* A device key the ELS refuses (not live): nothing derived, nothing left. */
static void test_dead_device_key_leaves_no_slot(void)
{
    *ks(DUK) = 0u;
    assert_failed_derive(tfw_boot_cdi_derive(measurement, cdi));
}

/* A failed delete of the intermediate: the CDI is not handed over. */
static void test_lock_failure_leaves_no_slot(void)
{
    err_cmd = TFW_ELS_CMD_KDELETE;
    assert_failed_derive(tfw_boot_cdi_derive(measurement, cdi));
}

/* No seed in RAM: layer 1 derives its DeviceID key from the CDI slot. */
static void test_no_seed_no_floor(void)
{
    uint8_t seed[TFW_BOOT_SEED_LEN];
    uint32_t floor_v = 7u;

    memset(seed, 0xAA, sizeof seed);
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_boot_cdi_device_seed(seed));
    TEST_ASSERT_EACH_EQUAL_UINT8(0u, seed, sizeof seed);
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_boot_floor_read(&floor_v));
    TEST_ASSERT_EQUAL(TFW_ERR_UNSUPPORTED, tfw_boot_floor_write(1u));
    TEST_ASSERT_EQUAL_size_t(0u, nlog);
}

/* The handoff names tier 5, the only one provider_els.c accepts. */
static void test_the_handoff_names_the_enclave_tier(void)
{
    TEST_ASSERT_EQUAL_UINT8((uint8_t)TFW_CRYPTO_SOC_ENCLAVE, tfw_boot_cdi_tier());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_before_verify_touches_no_register);
    RUN_TEST(test_derive_after_verify);
    RUN_TEST(test_derivation_data_is_measurement);
    RUN_TEST(test_ckdf_failure_leaves_no_slot);
    RUN_TEST(test_hkdf_failure_leaves_no_slot);
    RUN_TEST(test_dead_device_key_leaves_no_slot);
    RUN_TEST(test_lock_failure_leaves_no_slot);
    RUN_TEST(test_no_seed_no_floor);
    RUN_TEST(test_the_handoff_names_the_enclave_tier);
    return UNITY_END();
}
