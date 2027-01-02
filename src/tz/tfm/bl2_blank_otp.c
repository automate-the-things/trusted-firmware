/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The one-time storage area in TF-M's BL2 for an STMicroelectronics platform,
 * blank (#1555). It takes the place of the platform's otp_provision.c, which
 * fills the area with public dummy keys: scripts/tfm-bl2-no-dummy-otp.cmake.
 *
 * Zeros are no valid area to TF-M (init_value and swap_count), so a BL2 with
 * this one has no key it trusts and starts no image until the step that
 * provisions the device's secrets has written them.
 */
#include "template/flash_otp_nv_counters_backend.h"

/* The name boot_hal_bl2.c refers to, in the section its linker script keeps. */
__attribute__((section(".BL2_OTP_Const")))
const struct flash_otp_nv_counters_region_t otp_stm_provision = { 0 };
