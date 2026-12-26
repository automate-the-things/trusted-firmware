/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The console's clock and pads, asked of the System Manager (console_pins.h).
 */
#include <stdint.h>

#include "console_pins.h"
#include "scmi.h"
#include "tfw/config.h"

static int32_t pin_set(struct tfw_scmi_chan *c, uint32_t pin, uint32_t mux, uint32_t pad_cfg)
{
    struct tfw_scmi_msg cmd, rsp;
    const uint32_t types[2]  = { TFW_SCMI_PINCTRL_TYPE_MUX, TFW_SCMI_PINCTRL_TYPE_CONFIG };
    const uint32_t values[2] = { mux, pad_cfg };
    int32_t  rc;

    rc = tfw_scmi_pinctrl_settings_configure(&cmd, tfw_scmi_token(c), pin, types, values,
                                             pad_cfg != 0u ? 2u : 1u);
    if (rc != 0) {
        return rc;
    }
    return tfw_scmi_xfer(c, &cmd, &rsp);
}

int32_t tfw_imx95_console_pins_set(struct tfw_scmi_chan *c,
                                   const struct tfw_imx95_console_pins *p)
{
    int32_t rc;

    if (c->mu == 0u || c->shm == 0u) {
        return TFW_SCMI_E_CHANNEL;
    }
    rc = pin_set(c, p->tx_pin, p->mux, p->pad_cfg);
    if (rc != 0) {
        return rc;
    }
    return pin_set(c, p->rx_pin, p->mux, p->pad_cfg);
}

static struct tfw_scmi_chan g_chan = {
    TFW_IMX95_SCMI_MU_BASE, TFW_IMX95_SCMI_SHM_BASE, TFW_IMX95_SCMI_SHM_LEN,
    TFW_IMX95_SCMI_DOORBELL, 0u, TFW_IMX95_SCMI_CRC
};

static const struct tfw_imx95_console_pins g_pins = {
    TFW_IMX95_CONSOLE_TX_PAD, TFW_IMX95_CONSOLE_RX_PAD, TFW_IMX95_CONSOLE_PAD_MUX,
    TFW_IMX95_CONSOLE_PAD_CFG
};

int32_t tfw_imx95_console_clock(void)
{
    struct tfw_scmi_msg cmd, rsp;
    uint32_t version;
    int32_t  rc;

    if (g_chan.mu == 0u || g_chan.shm == 0u) {
        return TFW_SCMI_E_CHANNEL;
    }
    tfw_scmi_protocol_version(&cmd, TFW_SCMI_PROTO_CLOCK, tfw_scmi_token(&g_chan));
    rc = tfw_scmi_xfer(&g_chan, &cmd, &rsp);
    if (rc != 0) {
        return rc;
    }
    rc = tfw_scmi_word(&rsp, 1u, &version);
    if (rc != 0) {
        return rc;
    }
    tfw_scmi_clock_config_set(&cmd, tfw_scmi_token(&g_chan), version,
                              TFW_IMX95_SCMI_LPUART7_CLOCK, 1u);
    return tfw_scmi_xfer(&g_chan, &cmd, &rsp);
}

int32_t tfw_imx95_console_route(void)
{
    return tfw_imx95_console_pins_set(&g_chan, &g_pins);
}
