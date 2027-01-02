/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * THE OPERATOR-SIGNATURE AUTH SESSION -- issue #4.
 *
 * AUTH_CHALLENGE (0x61) asks the device for a fresh, single-use nonce.
 * AUTH_RESPONSE (0x62) carries a P-256 signature over
 * domain||device_serial||nonce, checked against the operator public key
 * tfwprov baked into the platform-reserved EEPROM block -- never a key held on
 * the device, and never the device's own DeviceID/CDI. A session established
 * this way opens what tfw_auth_gate() guards, EEPROM_READ below
 * TFW_EEPROM_RESERVED_END and RESET(1), which makes tfw-boot open an update
 * session (issue #28), among them; docs/security/threat-model.md has the list.
 * RESET(0) is never gated. The session lasts until the device resets or its
 * connection ends; there is no separate inactivity timeout.
 *
 * The tier and the board decide together whether an image has the session:
 * TFW_FEATURE_AUTH_SESSION in include/tfw/config.h says which do.
 * auth_session.c links in those, and auth_session_none.c in every other image,
 * where it answers every gate check permissively: a caller of tfw_auth_gate()
 * needs no #if.
 */
#ifndef TFW_CORE_AUTH_SESSION_H
#define TFW_CORE_AUTH_SESSION_H

#include "tfw/status.h"
#include "dispatch.h"

/* Clears any session state. Called once at startup (main.c) and, on the
 * ESP32, again from hal_uart.c's drop_peer() whenever the TCP peer changes.
 * RESET restarts the whole part, which re-runs this the same way. */
void tfw_auth_session_init(void);

/* TFW_OK if a command gated on the session may proceed, TFW_ERR_AUTH_REQUIRED
 * otherwise. The permissive stub (auth_session_none.c) always returns TFW_OK:
 * docs/security/threat-model.md states that gap of the images without a
 * session. */
tfw_status_t tfw_auth_gate(void);

/* AUTH_CHALLENGE and AUTH_RESPONSE, wired into commands.def only when
 * TFW_FEATURE_AUTH_SESSION is on (mk/firmware.mk's AUTH_DEFS). */
tfw_status_t tfw_auth_cmd_challenge(tfw_reader_t *r, tfw_writer_t *w);
tfw_status_t tfw_auth_cmd_response(tfw_reader_t *r, tfw_writer_t *w);

#endif /* TFW_CORE_AUTH_SESSION_H */
