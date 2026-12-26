/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * What the i.MX 95 M7's console asks of the System Manager before it starts
 * (hal_uart.c), over the board's one SCMI channel: LPUART7's clock (scmi.h,
 * CLOCK_CONFIG_SET), then its pads (PINCTRL_SETTINGS_CONFIGURE). The System
 * Manager owns both the clocks and the IOMUX.
 */
#ifndef TFW_CM_IMX95_CONSOLE_PINS_H
#define TFW_CM_IMX95_CONSOLE_PINS_H

#include <stdint.h>

#include "scmi_mu.h"

struct tfw_imx95_console_pins {
    uint32_t tx_pin;    /* the SM's pin ids */
    uint32_t rx_pin;
    uint32_t mux;       /* the pads' LPUART alternate */
    uint32_t pad_cfg;   /* the pad register's value; 0: not sent */
};

/* PINCTRL_SETTINGS_CONFIGURE on TX, then RX: the mux, and the pad
 * configuration when not 0. 0 when both are accepted; TFW_SCMI_E_* or the
 * platform's status of the first refused, and RX is then not asked.
 * TFW_SCMI_E_CHANNEL with no channel (a zero MU or shared memory base). */
int32_t tfw_imx95_console_pins_set(struct tfw_scmi_chan *c,
                                   const struct tfw_imx95_console_pins *p);

/* Enable the console's clock (board_profile.h, TFW_IMX95_SCMI_LPUART7_CLOCK) on
 * the board's channel: PROTOCOL_VERSION of the clock protocol, then
 * CLOCK_CONFIG_SET in that version's layout. 0 when enabled; TFW_SCMI_E_* or
 * the platform's status of the first that failed, and nothing is asked after
 * it. TFW_SCMI_E_CHANNEL with no channel. */
int32_t tfw_imx95_console_clock(void);

/* The board's channel and pins (board_profile.h). hal_uart.c calls it before
 * the console starts; the console starts only when both pads were granted (0).
 * Any other result is returned as a TFW_ERR_* and the LPUART's TE, RE and
 * interrupt are turned off: a refusal does not establish that the pads were
 * routed already. */
int32_t tfw_imx95_console_route(void);

#endif /* TFW_CM_IMX95_CONSOLE_PINS_H */
