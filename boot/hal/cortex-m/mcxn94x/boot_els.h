/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/* boot/hal/cortex-m/mcxn94x/boot_els.h -- tfw-boot DICE layer 0 on the
 * MCXN947 EdgeLock Secure Subsystem (ELS), BOOT_TIER=enclave.
 *
 * boot_els.c implements the tier interface of boot/boot_cdi.h on the ELS
 * driver in src/hal/cortex-m/mcxn94x/els.c (shared, not copied). After a
 * good P-256 verify, tfw_boot_cdi_derive() enables ELS, derives a layer 0
 * intermediate from the device key (CKDF), derives the CDI from that
 * intermediate into its own slot (HKDF, the measured image hash as the
 * derivation data), deletes the intermediate and then hands over. The CDI
 * stays in its ELS slot: it is never exported to RAM (plan 426, Q2, the
 * owner's open question). A refused image never reaches the derivation, so
 * it issues no ELS command; tfw_boot_cdi_init() touches no register.
 *
 * Slot numbers: the SDK names none of them. Every slot below is a named
 * constant marked "not confirmed" (plan 426, Q1) until the reference
 * manual is read.
 */
#ifndef TFW_BOOT_ELS_H
#define TFW_BOOT_ELS_H

#include <stdint.h>

#include "els.h"

/* Device unique key slot after reset. Not confirmed (Q1): the SDK names no
 * slot and whether the ROM loads it from the PUF needs the manual. */
#ifndef TFW_BOOT_ELS_DUK_SLOT
#define TFW_BOOT_ELS_DUK_SLOT 0u
#endif

/* Layer 0 intermediate derived from the device key, deleted before
 * handover. Not confirmed: the SDK names no slot. */
#ifndef TFW_BOOT_ELS_L0_SLOT
#define TFW_BOOT_ELS_L0_SLOT 2u
#endif

/* The CDI slot handed to layer 1. Not confirmed: the SDK names no slot. */
#ifndef TFW_BOOT_ELS_CDI_SLOT
#define TFW_BOOT_ELS_CDI_SLOT 4u
#endif

/* Properties of the intermediate: 256-bit, usable only as an HKDF source. */
#define TFW_BOOT_ELS_L0_PROPS                                                  \
    (TFW_ELS_KP_SIZE_256 | TFW_ELS_KP_ACTIVE | TFW_ELS_KP_UHKDF)

/* Properties of the CDI: 256-bit, usable as a CKDF/HKDF source for the
 * layer 1 keys. No export usage bit: the CDI never leaves ELS (Q2). */
#define TFW_BOOT_ELS_CDI_PROPS                                                 \
    (TFW_ELS_KP_SIZE_256 | TFW_ELS_KP_ACTIVE | TFW_ELS_KP_UCKDF |              \
     TFW_ELS_KP_UHKDF)

/* The 12-byte CKDF derivation label of the layer 0 intermediate. */
#define TFW_BOOT_ELS_L0_LABEL "tfw-dice-l0\0"

#endif /* TFW_BOOT_ELS_H */
