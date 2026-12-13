/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The MCXN947 ELS driver (els.h). Each command follows the SDK's start
 * sequence (Internal.h 133-141): wait until ELS is not busy, write the
 * operands, then ELS_CMDCFG0, then ELS_CTRL with the command, START, EN and
 * the byte order; then wait, bounded, for BUSY to clear and read ERR.
 * Operand buffers are handed to the ELS DMA by their bus address.
 */
#include <stddef.h>
#include <stdint.h>

#include "els.h"
#include "els_regs.h"

static uint32_t bus_addr(const void *p)
{
    return (uint32_t)(uintptr_t)p;
}

static void zero(uint8_t *p, size_t n)
{
    volatile uint8_t *v = p;
    size_t i;

    for (i = 0; i < n; i++) {
        v[i] = 0u;
    }
}

/* Waits for BUSY to clear, at most TFW_ELS_WAIT_POLLS reads. */
static tfw_status_t wait_idle(void)
{
    uint32_t n;

    for (n = 0; n < TFW_ELS_WAIT_POLLS; n++) {
        if ((TFW_ELS_STATUS & TFW_ELS_STATUS_BUSY) == 0u) {
            return TFW_OK;
        }
    }
    return TFW_ERR_TIMEOUT;
}

/* Waits for the command to end and reads its result; an error is cleared
 * (ELS_ERR_STATUS_CLR, as the SDK's error reset, Common.h 622) so the next
 * command starts clean. */
static tfw_status_t finish(void)
{
    tfw_status_t st = wait_idle();

    if (st != TFW_OK) {
        return st;
    }
    if ((TFW_ELS_STATUS & TFW_ELS_STATUS_ERR) != 0u) {
        (void)TFW_ELS_ERR_STATUS;
        TFW_ELS_ERR_STATUS_CLR = TFW_ELS_ERR_CLR;
        return TFW_ERR_CRYPTO;
    }
    return TFW_OK;
}

static void start(uint32_t cmd, uint32_t cmdcfg0)
{
    TFW_ELS_CMDCFG0 = cmdcfg0;
    TFW_ELS_CTRL = ((cmd << TFW_ELS_CTRL_CMD_SHIFT) & TFW_ELS_CTRL_CMD_MASK) |
                   TFW_ELS_CTRL_START | TFW_ELS_CTRL_EN | TFW_ELS_CTRL_BYTE_ORDER_BE;
}

tfw_status_t tfw_els_enable(void)
{
    TFW_ELS_REF_CLK_CTRL_SET = TFW_ELS_REF_CLK_GDET_EN | TFW_ELS_REF_CLK_TRNG_EN;
    TFW_MCXN_AHBCLKCTRLSET(TFW_ELS_AHBCLK_REG) = TFW_ELS_AHBCLK_CSS;
    /* mcuxClEls_Enable_Async (Common.h 450): EN alone, then the wait (581). */
    TFW_ELS_CTRL = TFW_ELS_CTRL_EN;
    return finish();
}

tfw_status_t tfw_els_delete(uint32_t slot)
{
    tfw_status_t st;

    if (slot >= TFW_ELS_SLOTS) {
        return TFW_ERR_RANGE;
    }
    st = wait_idle();
    if (st != TFW_OK) {
        return st;
    }
    TFW_ELS_KIDX0 = slot;                      /* KeyManagement.c 65 */
    start(TFW_ELS_CMD_KDELETE, TFW_ELS_CMDCFG0_KDELETE);
    return finish();
}

/* A failed command leaves no key: the slot it wrote or used is deleted. The
 * first failure is the one returned. The delete waits for a command that
 * timed out to end, so an output buffer is zeroed after it: zeroed before,
 * the late command's DMA would write it again. */
static tfw_status_t fail(tfw_status_t st, uint32_t slot)
{
    (void)tfw_els_delete(slot);
    return st;
}

tfw_status_t tfw_els_kdf(tfw_els_kdf_t kdf, uint32_t key, uint32_t dst,
                         uint32_t props, const uint8_t *data)
{
    tfw_status_t st;
    uint32_t cmd, cfg;

    if (key >= TFW_ELS_SLOTS || dst >= TFW_ELS_SLOTS || key == dst || data == NULL) {
        return TFW_ERR_RANGE;
    }
    if (kdf == TFW_ELS_KDF_CKDF) {
        cmd = TFW_ELS_CMD_CKDF;
        cfg = TFW_ELS_CMDCFG0_CKDF_SP800108;
    } else if (kdf == TFW_ELS_KDF_HKDF) {
        cmd = TFW_ELS_CMD_HKDF;
        cfg = TFW_ELS_CMDCFG0_HKDF_RFC5869;
    } else {
        return TFW_ERR_RANGE;
    }
    st = wait_idle();
    if (st != TFW_OK) {
        return fail(st, dst);
    }
    /* Kdf.c 47-50 (CKDF), 77-80 (HKDF); the data's length is fixed. */
    TFW_ELS_KIDX0 = key;
    TFW_ELS_KIDX1 = dst;
    TFW_ELS_KPROPIN = props;
    TFW_ELS_DMA_SRC0 = bus_addr(data);
    start(cmd, cfg);
    st = finish();
    return st == TFW_OK ? TFW_OK : fail(st, dst);
}

tfw_status_t tfw_els_keygen(uint32_t slot, uint32_t props,
                            uint8_t pub[TFW_ELS_P256_PUB_LEN])
{
    tfw_status_t st;

    if (slot >= TFW_ELS_SLOTS || pub == NULL) {
        return TFW_ERR_RANGE;
    }
    st = wait_idle();
    if (st == TFW_OK) {
        /* Ecc.c 58-62. KIDX1, the signing key, serves only the option that
         * signs the public key, which this driver leaves clear; it is set to
         * the slot itself so nothing stale is named. Deterministic
         * generation takes no random data, so SRC0 is not given one. */
        TFW_ELS_KIDX0 = slot;
        TFW_ELS_KIDX1 = slot;
        TFW_ELS_KPROPIN = props;
        TFW_ELS_DMA_RES0 = bus_addr(pub);
        start(TFW_ELS_CMD_KEYGEN, TFW_ELS_CMDCFG0_KEYGEN_DET);
        st = finish();
    }
    if (st != TFW_OK) {
        st = fail(st, slot);
        zero(pub, TFW_ELS_P256_PUB_LEN);
        return st;
    }
    return TFW_OK;
}

tfw_status_t tfw_els_sign(uint32_t slot, const uint8_t digest[TFW_ELS_DIGEST_LEN],
                          uint8_t sig[TFW_ELS_P256_SIG_LEN])
{
    tfw_status_t st;

    if (slot >= TFW_ELS_SLOTS || digest == NULL || sig == NULL) {
        return TFW_ERR_RANGE;
    }
    st = wait_idle();
    if (st == TFW_OK) {
        /* Ecc.c 165-167: the hashed input and its length, the signature out. */
        TFW_ELS_KIDX0 = slot;
        TFW_ELS_DMA_SRC0 = bus_addr(digest);
        TFW_ELS_DMA_SRC0_LEN = TFW_ELS_DIGEST_LEN;
        TFW_ELS_DMA_RES0 = bus_addr(sig);
        start(TFW_ELS_CMD_ECSIGN, TFW_ELS_CMDCFG0_ECSIGN_HASHED);
        st = finish();
    }
    if (st != TFW_OK) {
        st = fail(st, slot);
        zero(sig, TFW_ELS_P256_SIG_LEN);
        return st;
    }
    return TFW_OK;
}
