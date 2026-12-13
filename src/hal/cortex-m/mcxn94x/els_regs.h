/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The MCXN947 EdgeLock Secure subsystem (ELS) registers els.c uses, and no
 * others (row #426, docs/plans/426.md slice 3). Every value is cited to a
 * file pinned in docs/reference/README.md at mcux-sdk 8a289764, by file and
 * line, with the short names of docs/boards/frdm-mcxn947.md "EdgeLock":
 *   dev.h      devices/MCXN947/MCXN947_cm33_core0.h
 *   fsl_clock.h devices/MCXN947/drivers/fsl_clock.h
 *   cfg.h      components/els_pkc/src/platforms/mcxn/inc/ip_css_design_configuration.h
 *   Types.h, Ecc.h, Kdf.h  components/els_pkc/src/comps/mcuxClEls/inc/mcuxClEls_*.h
 *   Internal.h components/els_pkc/src/comps/mcuxClEls/inc/internal/mcuxClEls_Internal.h
 *   mcux_els.c components/els_pkc/src/platforms/mcxn/mcux_els.c
 * Nothing here is a lifecycle, lock or fuse control: the SYSCON ELS
 * registers (dev.h 72365-72371) are left out on purpose, and this driver
 * never writes them.
 */
#ifndef TFW_MCXN_ELS_REGS_H
#define TFW_MCXN_ELS_REGS_H

#include <stdint.h>

#include "soc_regs.h"

/* S50_Type, the secure alias of the block (dev.h 64638). */
#define TFW_ELS_BASE                 0x50054000u

/* Offsets, the fields of S50_Type in declaration order (dev.h 61907-61937). */
#define TFW_ELS_STATUS_OFF           0x000u  /* dev.h 61907 */
#define TFW_ELS_CTRL_OFF             0x004u  /* dev.h 61908 */
#define TFW_ELS_CMDCFG0_OFF          0x008u  /* dev.h 61909 */
#define TFW_ELS_KIDX0_OFF            0x010u  /* dev.h 61911 */
#define TFW_ELS_KIDX1_OFF            0x014u  /* dev.h 61912 */
#define TFW_ELS_KPROPIN_OFF          0x018u  /* dev.h 61913 */
#define TFW_ELS_DMA_SRC0_OFF         0x020u  /* dev.h 61915 */
#define TFW_ELS_DMA_SRC0_LEN_OFF     0x024u  /* dev.h 61916 */
#define TFW_ELS_DMA_RES0_OFF         0x038u  /* dev.h 61921 */
#define TFW_ELS_ERR_STATUS_OFF       0x04Cu  /* dev.h 61926 */
#define TFW_ELS_ERR_STATUS_CLR_OFF   0x050u  /* dev.h 61927 */
#define TFW_ELS_KS_OFF(n)            (0x150u + 4u * (n))  /* ELS_KS0-19, dev.h 61939-61958 */

#define TFW_ELS_STATUS         TFW_CM_REG(TFW_ELS_BASE + TFW_ELS_STATUS_OFF)
#define TFW_ELS_CTRL           TFW_CM_REG(TFW_ELS_BASE + TFW_ELS_CTRL_OFF)
#define TFW_ELS_CMDCFG0        TFW_CM_REG(TFW_ELS_BASE + TFW_ELS_CMDCFG0_OFF)
#define TFW_ELS_KIDX0          TFW_CM_REG(TFW_ELS_BASE + TFW_ELS_KIDX0_OFF)
#define TFW_ELS_KIDX1          TFW_CM_REG(TFW_ELS_BASE + TFW_ELS_KIDX1_OFF)
#define TFW_ELS_KPROPIN        TFW_CM_REG(TFW_ELS_BASE + TFW_ELS_KPROPIN_OFF)
#define TFW_ELS_DMA_SRC0       TFW_CM_REG(TFW_ELS_BASE + TFW_ELS_DMA_SRC0_OFF)
#define TFW_ELS_DMA_SRC0_LEN   TFW_CM_REG(TFW_ELS_BASE + TFW_ELS_DMA_SRC0_LEN_OFF)
#define TFW_ELS_DMA_RES0       TFW_CM_REG(TFW_ELS_BASE + TFW_ELS_DMA_RES0_OFF)
#define TFW_ELS_ERR_STATUS     TFW_CM_REG(TFW_ELS_BASE + TFW_ELS_ERR_STATUS_OFF)
#define TFW_ELS_ERR_STATUS_CLR TFW_CM_REG(TFW_ELS_BASE + TFW_ELS_ERR_STATUS_CLR_OFF)

/* ELS_STATUS (dev.h). */
#define TFW_ELS_STATUS_BUSY          0x1u   /* ELS_BUSY, dev.h 61973 */
#define TFW_ELS_STATUS_ERR           0x4u   /* ELS_ERR, dev.h 61989 */

/* ELS_CTRL (dev.h); the start write is Internal.h 133-141. */
#define TFW_ELS_CTRL_EN              0x1u   /* ELS_EN, dev.h 62055 */
#define TFW_ELS_CTRL_START           0x2u   /* ELS_START, dev.h 62063 */
#define TFW_ELS_CTRL_CMD_SHIFT       3u     /* ELS_CMD bits 7:3, dev.h 62071-62072 */
#define TFW_ELS_CTRL_CMD_MASK        0xF8u  /* dev.h 62071 */
#define TFW_ELS_CTRL_BYTE_ORDER_BE   0x100u /* BYTE_ORDER 1 = big endian, dev.h 62076-62079;
                                             * every command this driver issues
                                             * passes ELS_CMD_BIG_ENDIAN (Internal.h 55):
                                             * Kdf.c 51, 81; Ecc.c 63, 168;
                                             * KeyManagement.c 66 */

/* ELS_ERR_STATUS_CLR (dev.h). */
#define TFW_ELS_ERR_CLR              0x1u   /* ERR_CLR, dev.h 62276 */

/* Command numbers (cfg.h). */
#define TFW_ELS_CMD_ECSIGN           4u     /* cfg.h 141 */
#define TFW_ELS_CMD_KEYGEN           8u     /* cfg.h 145 */
#define TFW_ELS_CMD_KDELETE          11u    /* cfg.h 148 */
#define TFW_ELS_CMD_CKDF             16u    /* cfg.h 153 */
#define TFW_ELS_CMD_HKDF             17u    /* cfg.h 154 */

/* ELS_CMDCFG0 option words. Each command this driver issues takes 0:
 *  - CKDF: CKDF_ALGO bits 12-13 (cfg.h 205-206) = SP 800-108, 0 (Kdf.h 65);
 *  - HKDF: HKDF_ALGO bit 1 (cfg.h 208) = RFC 5869, 0 (Kdf.h 76);
 *  - KEYGEN: option bit 2 clear = deterministic (Ecc.h 77-78, cfg.h 196);
 *  - ECSIGN: ECHASHCHL 0 = the input is a hash (Ecc.h 60, cfg.h 187);
 *  - KDELETE: 0 (KeyManagement.c 66).
 * The CMDCFG0 fields beyond these option bits are not confirmed (board page,
 * plan Q1). */
#define TFW_ELS_CMDCFG0_CKDF_SP800108 0u
#define TFW_ELS_CMDCFG0_HKDF_RFC5869  0u
#define TFW_ELS_CMDCFG0_KEYGEN_DET    0u
#define TFW_ELS_CMDCFG0_ECSIGN_HASHED 0u
#define TFW_ELS_CMDCFG0_KDELETE       0u

/* Bring-up (mcux_els.c 37-41): the GDET and TRNG reference clocks, then the
 * kCLOCK_Css gate, AHB_CLK_CTRL2 bit 18 (fsl_clock.h 439). */
#define TFW_ELS_REF_CLK_CTRL_SET     TFW_CM_REG(TFW_MCXN_SYSCON_BASE + 0x964u)  /* dev.h 72362 */
#define TFW_ELS_REF_CLK_GDET_EN      0x1u   /* dev.h 76919 */
#define TFW_ELS_REF_CLK_TRNG_EN      0x2u   /* dev.h 76927 */
#define TFW_ELS_AHBCLK_REG           2u     /* AHB_CLK_CTRL2, fsl_clock.h 439 */
#define TFW_ELS_AHBCLK_CSS           (1u << 18)  /* fsl_clock.h 439 */

/* How long a command may take before a wait gives up is not confirmed (board
 * page "Status and error bits"): the bound is a poll count, not a time, and a
 * board slice measures it. */
#ifndef TFW_ELS_WAIT_POLLS
#define TFW_ELS_WAIT_POLLS           100000u
#endif

#endif /* TFW_MCXN_ELS_REGS_H */
