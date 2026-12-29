/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The flat RP2350 register model behind test/model/cortex-m/rp2350/cm_regs.h.
 * See rp2350_model.h. The cells are the register file's
 * (test/model/cortex-m/regfile_model.c), linked beside this file.
 */
#include "../cm_regs.h"
#include "../regfile_model.h"
#include "rp2350_model.h"

volatile uint32_t *tfw_rp_model_reg(uintptr_t addr)
{
    return tfw_cm_model_reg(addr);
}

void tfw_rp_model_reset(void)
{
    regfile_model_reset();
}

/* A peek takes a cell for an address nothing has touched, as a read does. */
uint32_t tfw_rp_model_peek(uintptr_t addr)
{
    return *tfw_rp_model_reg(addr);
}

void tfw_rp_model_poke(uintptr_t addr, uint32_t value)
{
    *tfw_rp_model_reg(addr) = value;
}
