/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* The host board with the store's chip select on A7, which has no digital port
 * on the atmega328p. For test_spi_nor_nocs: a profile sets the select outright,
 * so it cannot be named on the command line. */
#ifndef TFW_BOARD_PROFILE_NOCS_H
#define TFW_BOARD_PROFILE_NOCS_H

#include "board_profile.h"

#undef TFW_OTA_STORE_CS_PIN
#define TFW_OTA_STORE_CS_PIN 21u

#endif /* TFW_BOARD_PROFILE_NOCS_H */
