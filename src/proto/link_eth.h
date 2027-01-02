/*
 * What every network link shares (link_eth.c's W5x00 socket, the STM32H5's TCP
 * connection in hal_eth_wire.c): how long a peer may leave a reply untaken,
 * and the Ethernet allow-list, the commands a network peer may send. Device
 * control and provisioning stay on serial (docs/SPEC.md). test_link_eth pins
 * the list, id by id, against literals: a command added here is a decision
 * about what the network may ask for.
 */
#ifndef TFW_LINK_ETH_H
#define TFW_LINK_ETH_H

#include <stdint.h>

#include "tfw/hal.h"
#include "tfw/protocol.h"
#include "tfw/types.h"

/* A reply a connected peer takes none of for this long is dropped and the link
 * closed, so no peer holds serial. */
#define TFW_LINK_ETH_TX_STALL_MS 2000u

/* The peer refused a send at now: 1 once it has refused every one for
 * TFW_LINK_ETH_TX_STALL_MS. The first refusal sets *stalled and stores its
 * time in *since; the link clears *stalled when a send is taken and when the
 * connection ends. */
static inline uint8_t tfw_link_eth_stalled_out(uint8_t *stalled, tfw_ms_t *since,
                                               tfw_ms_t now)
{
    if (!*stalled) {
        *stalled = 1u;
        *since   = now;
        return 0u;
    }
    return (uint8_t)((tfw_ms_t)(now - *since) >= TFW_LINK_ETH_TX_STALL_MS);
}

/* tfw_link_tx_idle() for a network link; owed is 1 while a reply to its peer
 * has not left. *since is the time of the first call that found one owed, or 0
 * before it; the link clears it when a connection opens and never in between,
 * so a peer that takes a byte now and then does not restart the clock. */
static inline uint8_t tfw_link_eth_tx_idle(uint8_t owed, tfw_ms_t *since)
{
    tfw_ms_t now = tfw_hal_millis();

    if (owed) {
        if (*since == 0u) {
            *since = (now != 0u) ? now : (tfw_ms_t)-1;  /* 0 is taken: 1 ms early */
        }
        if ((tfw_ms_t)(now - *since) < TFW_LINK_ETH_TX_STALL_MS) {
            return 0u;
        }
    }
    return tfw_hal_uart_tx_idle();
}

/* The OTA commands stage a signed image into the external store and act on it.
 * An image without the stager answers UNKNOWN_CMD to the four staging commands
 * and OTA_ACTIVATE. OTA_CONFIRM (src/core/ota_ctl.c) is in every image built
 * with BOOT_AB=1, stager or not, and in one whose architecture brings its own
 * stager. OTA_AUTH (src/core/ota_auth.c) is in an image with either
 * OTA_ACTIVATE or OTA_CONFIRM. OTA_AUTH lets an update
 * run without a serial step, and its authorization belongs to its connection
 * (tfw_link_new_conn, transport.c). */
static inline uint8_t tfw_link_eth_allows(uint8_t cmd)
{
    switch (cmd) {
    case TFW_CMD_CAPS:          /* enrolment: what the part can hold */
    case TFW_CMD_APP_INFO:      /* enrolment: the device profile it runs under */
    case TFW_CMD_ATTEST:        /* UCCS evidence over the verifier's nonce */
    case TFW_CMD_ATTEST_CERT:   /* the alias certificate over the nonce */
    case TFW_CMD_ATTEST_CSR:    /* the templated CSR for ACME finalize */
    case TFW_CMD_OTA_BEGIN:
    case TFW_CMD_OTA_DATA:
    case TFW_CMD_OTA_END:
    case TFW_CMD_OTA_STATUS:
    case TFW_CMD_OTA_AUTH:
    case TFW_CMD_OTA_ACTIVATE:
    case TFW_CMD_OTA_CONFIRM:
        return 1u;
    default:
        return 0u;
    }
}

#endif /* TFW_LINK_ETH_H */
