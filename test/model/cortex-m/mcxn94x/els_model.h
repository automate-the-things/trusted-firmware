/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The reactive register model of the MCXN947 ELS block (row #426), shared by
 * the driver's suite (test/unit/test_mcxn94x_els.c, slice 3) and the DICE
 * provider's suites (test/unit/test_dice_crypto_els.c,
 * test/unit/dice_core_els_glue.c, slice 4). One suite includes it once: it
 * defines tfw_mcxn_model_reg, the function
 * test/model/cortex-m/mcxn94x/cm_regs.h sends TFW_CM_REG to, in place of
 * mcxn_model.c.
 *
 * On each access the model runs what the last access wrote. A write of
 * ELS_CTRL with START latches the command and its operands and sets BUSY;
 * the next ELS_STATUS read ends it (or, for a command told to hang, the read
 * after the driver's wait bound), applies it to the model's key slots and
 * DMA buffers and clears BUSY, setting ERR when the test asked for an error.
 *
 * Without hooks (els_hooks NULL) a command's outputs are fixed patterns: the
 * driver's suite checks register sequences, not crypto. A suite that needs
 * real keys sets els_hooks: the hooks then make the derived key, the public
 * key and the signature, and els_resolve finds DMA buffers the suite did not
 * map (the provider's own RAM).
 */
#ifndef TFW_MCXN_ELS_MODEL_H
#define TFW_MCXN_ELS_MODEL_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "els.h"
#include "els_regs.h"
#include "mcxn_model.h"

#define A(off)        (TFW_ELS_BASE + (off))
#define A_REFCLK_SET  (TFW_MCXN_SYSCON_BASE + 0x964u)
#define A_AHBCLKSET2  (TFW_MCXN_SYSCON_BASE + 0x220u + 4u * 2u)
#define CTRL_RUN(cmd) (((uint32_t)(cmd) << 3) | TFW_ELS_CTRL_START | TFW_ELS_CTRL_EN | \
                       TFW_ELS_CTRL_BYTE_ORDER_BE)
#define R(off)        els[(off) / 4u]
#define OPN_ERR       0x2u

typedef struct {
    uint32_t ctrl, cfg, kidx0, kidx1, kpropin, src0, src0_len, res0;
} cmd_t;

typedef struct {
    uint32_t bus;
    uint8_t *p;
    size_t n;
} dma_t;

/* What a suite with real keys puts in place of the fixed patterns. Each
 * returns nonzero for an ELS error. */
typedef struct {
    int (*kdf)(uint32_t src, uint32_t dst, int hkdf, const uint8_t *data);
    int (*keygen)(uint32_t slot, uint8_t pub[TFW_ELS_P256_PUB_LEN]);
    int (*sign)(uint32_t slot, const uint8_t digest[TFW_ELS_DIGEST_LEN],
                uint8_t sig[TFW_ELS_P256_SIG_LEN]);
    void (*kdelete)(uint32_t slot);
} els_hooks_t;

static uint32_t els[0x200u / 4u];
static uint32_t refclk, ahbset2;
static uintptr_t log_[1024];
static size_t nlog;
static cmd_t cmds[16];
static size_t ncmd;
static dma_t dma[8];
static size_t ndma;
static int pending;
static uint32_t busy_left;
static uint32_t err_cmd, hang_cmd;   /* 0: none (no command is 0 here) */
static const els_hooks_t *els_hooks;
static uint8_t *(*els_resolve)(uint32_t bus, size_t n);

/* static inline: a suite that maps nothing does not use it. */
static inline void map(void *p, size_t n)
{
    dma[ndma].bus = (uint32_t)(uintptr_t)p;
    dma[ndma].p = p;
    dma[ndma].n = n;
    ndma++;
}

static uint8_t *at(uint32_t bus, size_t n)
{
    size_t i;

    for (i = 0; i < ndma; i++) {
        if (dma[i].bus == bus && dma[i].n >= n) {
            return dma[i].p;
        }
    }
    if (els_resolve != NULL) {
        return els_resolve(bus, n);
    }
    TEST_FAIL_MESSAGE("ELS DMA to a buffer the test did not map");
    return NULL;
}

static uint32_t cmd_of(const cmd_t *c)
{
    return (c->ctrl & TFW_ELS_CTRL_CMD_MASK) >> TFW_ELS_CTRL_CMD_SHIFT;
}

static uint32_t *ks(uint32_t n)
{
    return &R(TFW_ELS_KS_OFF(n));
}

/* The command's effect on the slots and buffers; nonzero for an ELS error. */
static int apply(const cmd_t *c)
{
    uint32_t cmd = cmd_of(c);
    uint8_t *b, *d;
    size_t i;

    switch (cmd) {
    case TFW_ELS_CMD_KDELETE:
        *ks(c->kidx0) = 0u;
        if (els_hooks != NULL) {
            els_hooks->kdelete(c->kidx0);
        }
        return 0;
    case TFW_ELS_CMD_CKDF:
    case TFW_ELS_CMD_HKDF:
        if ((*ks(c->kidx0) & TFW_ELS_KP_ACTIVE) == 0u ||
            (*ks(c->kidx0) & (cmd == TFW_ELS_CMD_CKDF ? TFW_ELS_KP_UCKDF : TFW_ELS_KP_UHKDF)) == 0u) {
            return 1;
        }
        d = at(c->src0, cmd == TFW_ELS_CMD_CKDF ? TFW_ELS_CKDF_DATA_LEN : TFW_ELS_HKDF_DATA_LEN);
        if (els_hooks != NULL &&
            els_hooks->kdf(c->kidx0, c->kidx1, cmd == TFW_ELS_CMD_HKDF, d) != 0) {
            return 1;
        }
        *ks(c->kidx1) = c->kpropin;
        return 0;
    case TFW_ELS_CMD_KEYGEN:
        if ((*ks(c->kidx0) & TFW_ELS_KP_UKGSRC) == 0u) {
            return 1;
        }
        *ks(c->kidx0) = c->kpropin;
        b = at(c->res0, TFW_ELS_P256_PUB_LEN);
        if (els_hooks != NULL) {
            return els_hooks->keygen(c->kidx0, b);
        }
        for (i = 0; i < TFW_ELS_P256_PUB_LEN; i++) {
            b[i] = (uint8_t)(0xA0u + i);
        }
        return 0;
    case TFW_ELS_CMD_ECSIGN:
        if ((*ks(c->kidx0) & TFW_ELS_KP_UECSG) == 0u || c->src0_len != TFW_ELS_DIGEST_LEN) {
            return 1;
        }
        d = at(c->src0, TFW_ELS_DIGEST_LEN);
        b = at(c->res0, TFW_ELS_P256_SIG_LEN);
        if (els_hooks != NULL) {
            return els_hooks->sign(c->kidx0, d, b);
        }
        for (i = 0; i < TFW_ELS_P256_SIG_LEN; i++) {
            b[i] = (uint8_t)(d[i % TFW_ELS_DIGEST_LEN] ^ 0x5Au);
        }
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

/* Runs what the last access wrote. */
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
        c->cfg = R(TFW_ELS_CMDCFG0_OFF);
        c->kidx0 = R(TFW_ELS_KIDX0_OFF);
        c->kidx1 = R(TFW_ELS_KIDX1_OFF);
        c->kpropin = R(TFW_ELS_KPROPIN_OFF);
        c->src0 = R(TFW_ELS_DMA_SRC0_OFF);
        c->src0_len = R(TFW_ELS_DMA_SRC0_LEN_OFF);
        c->res0 = R(TFW_ELS_DMA_RES0_OFF);
        TEST_ASSERT_TRUE(c->kidx0 < TFW_ELS_SLOTS && c->kidx1 < TFW_ELS_SLOTS);
        R(TFW_ELS_CTRL_OFF) &= ~TFW_ELS_CTRL_START;
        R(TFW_ELS_STATUS_OFF) |= TFW_ELS_STATUS_BUSY;
        R(TFW_ELS_STATUS_OFF) &= ~TFW_ELS_STATUS_ERR;
        busy_left = 1u;
        if (cmd_of(c) == hang_cmd) {
            busy_left = TFW_ELS_WAIT_POLLS + 3u;
            hang_cmd = 0;
        }
        pending = 1;
    }
}

volatile uint32_t *tfw_mcxn_model_reg(uintptr_t addr)
{
    step();
    TEST_ASSERT_TRUE_MESSAGE(nlog < sizeof log_ / sizeof log_[0], "model log full");
    log_[nlog++] = addr;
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

#endif /* TFW_MCXN_ELS_MODEL_H */
