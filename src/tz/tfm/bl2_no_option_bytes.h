/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * A BL2 that programs no option byte, for a TF-M platform of STMicroelectronics (row #608).
 *
 * scripts/tfm-bl2-no-option-bytes.cmake includes this file ahead of low_level_security.c, the one file of
 * TF-M's BL2 that writes option bytes. The platform's boot_hal_cfg.h defines the three macros below with no
 * #ifndef, so no -D or -U turns one off. It is included here first, and its include guard keeps the source's
 * own #include of it from defining them again.
 *
 *   TFM_ENABLE_SET_OB       BL2 programs every option byte it finds different, then resets
 *   TFM_WRP_PROTECT_ENABLE  BL2 wants its own pages write-protected (WRP)
 *   TFM_HDP_PROTECT_ENABLE  BL2 wants its own pages hidden (HDP)
 *
 * The last two go with the first: without it BL2 stops at a value it wants and does not find, and no recipe
 * of this repository sets WRP or HDP. BL2 still checks the rest: TZEN, the secure boot address, the secure
 * watermarks, SRAM2_RST, SRAM2_ECC and the boot lock.
 */
#include "boot_hal_cfg.h"

#undef TFM_ENABLE_SET_OB
#undef TFM_WRP_PROTECT_ENABLE
#undef TFM_HDP_PROTECT_ENABLE
