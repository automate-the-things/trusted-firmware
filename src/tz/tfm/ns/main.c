/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * Our non-secure application on TF-M (#608 slice 3), in place of tf-m-extras'
 * example: it brings up the NS UART as the example does, prints its marker,
 * and writes the DICE report (dice_report.h) from the DICE partition through
 * src/tz/tz_s_client.c. The QEMU test (make tfm-qemu-test) waits for the
 * report's last line and checks it on the host.
 */
#include <stdio.h>

#include "tfm_ns_interface.h"
#include "uart_stdout.h"

#include "dice_report.h"

#define TFW_NS_MARKER "tfw-ns: up"

static void put_uart(const char *s, void *ctx)
{
    (void)ctx;
    printf("%s", s);
}

int main(void)
{
    stdio_init();
    printf(TFW_NS_MARKER "\r\n");
    (void)tfm_ns_interface_init();
    (void)tfw_ns_dice_report(put_uart, NULL);
    printf("tfw-ns: done\r\n");
    for (;;) {
    }
}
