/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The operator session (issue #4) for an image that has none, linked instead
 * of auth_session.c. mk/firmware.mk picks it for:
 *   - the soft and none tiers, always;
 *   - the atecc608a, auto and optiga tiers, on a board whose profile turns
 *     AUTH_SESSION off (the ATmega328P's);
 *   - a tier the architecture provides (the ESP32's hmac-p256), unless the
 *     board's BOARD_FEATURES_ON names AUTH_SESSION.
 * Such an image does not compile AUTH_CHALLENGE and AUTH_RESPONSE in, so a
 * host has no way to open a session.
 *
 * tfw_auth_gate() therefore answers TFW_OK always: a gate that refused would
 * refuse every host for ever. What the session gates elsewhere is open here to
 * any peer on the link. docs/security/threat-model.md ("What it does not
 * defend against, today") states that accepted gap.
 */
#include "auth_session.h"

void tfw_auth_session_init(void) {}

tfw_status_t tfw_auth_gate(void)
{
    return TFW_OK;
}
