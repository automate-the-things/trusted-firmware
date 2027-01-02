# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# ST's STM32H573I-DK Discovery kit: an STM32H573IIK3Q, a Cortex-M33 with 2 MB of flash and 640 KB of SRAM, behind an on-board ST-LINK/V3E.
ARCH           := cortex-m
CPU            := cortex-m33
SOC            := stm32h5
MCU            := stm32h573iik3q

# No QEMU_MACHINE: QEMU models no STM32H5, so integration-test-cortex-m does not run this board.

# The memory map, every address the Non-secure alias, which is what the core sees with TrustZone off, the part's factory state (TZEN in the option bytes; ST's stm32h573xx.h, FLASH_BASE_NS and SRAM1_BASE_NS):
FLASH_BUDGET   := 131072
# ETH_MAC=1 adds the MAC's rings (12 KiB of 1536-byte buffers) and lwIP's heap and pbuf pool: 64 KiB of the 256 KiB bank.
RAM_BUDGET     := 32768
ifeq ($(ETH_MAC),1)
  RAM_BUDGET   := 65536
endif
FLASH_TOTAL    := 2097152
RAM_TOTAL      := 262144

APP_BASE       := 0x08008000
RAM_BASE       := 0x20000000
RAM_END        := 0x2003FFFF

# The application under TF-M (#608 slice 9), as on mps2-an505: TFM_NS=1 links it in TF-M's non-secure image region of this kit's platform (TFM_PLATFORM below), which make tfm-ns-image reads from the TF-M build (scripts/tfm-ns-layout.sh) and passes in as TFM_NS_CODE_START, TFM_NS_CODE_SIZE, TFM_NS_DATA_START and TFM_NS_DATA_SIZE. BOARD_DEFS adds TFW_H5_TFM_NS and the code region, so board_profile.h puts the application region at its start and refuses one that does not fit it (test_stm32h5_map_ns). TFM_NS=0 keeps the map above.
TFM_NS            ?= 0
ifeq ($(TFM_NS),1)
ifneq ($(words $(TFM_NS_CODE_START) $(TFM_NS_CODE_SIZE) $(TFM_NS_DATA_START) $(TFM_NS_DATA_SIZE)),4)
$(error TFM_NS=1 on $(BOARD) links in TF-M's non-secure region: make tfm-ns-image TFM_WORK=... passes TFM_NS_CODE_START, TFM_NS_CODE_SIZE, TFM_NS_DATA_START and TFM_NS_DATA_SIZE from the TF-M build)
endif
APP_BASE       := $(TFM_NS_CODE_START)
RAM_BASE       := $(TFM_NS_DATA_START)
RAM_END        := $(shell printf '0x%X' $$(( $(TFM_NS_DATA_START) + $(TFM_NS_DATA_SIZE) - 1 )))
endif

# The core clock, TFW_CM_CPU_HZ in board_profile.h: the HSI, or under TF-M the clock its BL2 leaves.
F_CPU          := $(if $(filter 1,$(TFM_NS)),240000000,64000000)

# The region tfw-boot measures (mk/release.mk's provenance): the application slot, TFW_APP_REGION_BASE and TFW_APP_REGION_SIZE in board_profile.h, which boot/hal/cortex-m reads by address.
FWHASH_BASE    := $(APP_BASE)
FWHASH_SIZE    := $(FLASH_BUDGET)

# Tfw-boot's geometry.
BOOT_SECTION   := 32768
BOOT_BASE      := 0x08000000
BOOT_BUDGET    := 32768

# The soft root, as on mps2-an505: P-256 in software for the image signature; CRYPTO=stm32h5 is the same root with the part's HASH and PKA under it (src/crypto/stm32h5/provider.c), falling back to soft where the hardware does not answer.
BOARD_TIERS    := soft stm32h5
ARCH_CRYPTO_TIERS      := stm32h5
ARCH_CRYPTO_WRAPS_SOFT := stm32h5
ARCH_CRYPTO_SRCS_stm32h5 = src/crypto/sha256.c src/crypto/soft/provider.c \
                           src/crypto/soft/uds_flash.c \
                           $(filter-out src/third_party/micro-ecc/uECC.c,$(SOFT_ID_SRCS)) \
                           src/crypto/soft/verify_p256.c src/third_party/micro-ecc/uECC.c \
                           src/crypto/stm32h5/h5_hash.c src/crypto/stm32h5/h5_pka.c \
                           src/crypto/stm32h5/provider.c

# I2C4 on the kit's PB8 SCL and PB9 SDA, the instance ST's BSP drives (src/hal/cortex-m/stm32h5/hal_bus.c), off by default: no element is fitted.
I2C               ?= 0
# ETH_PROBE=1 prints one console line at boot, "eth: phy addr=N id=XXXX:XXXX link=up|down", from an MDIO scan of the kit's Ethernet PHY.
ETH_PROBE         ?= 0
BOARD_DEFS         = $(if $(filter 1,$(I2C)),-DTFW_CM_I2C=1) \
                     $(if $(filter 1,$(ETH_PROBE)),-DTFW_CM_ETH_PROBE=1) \
                     $(if $(filter 1,$(TFM_NS)),-DTFW_H5_TFM_NS=1 -DTFW_H5_TFM_NS_CODE_START=$(TFM_NS_CODE_START)uL -DTFW_H5_TFM_NS_CODE_SIZE=$(TFM_NS_CODE_SIZE)uL)
# Each -D above names the image directory too (mk/firmware.mk's ROW_FEATURE_SUFFIX: -i2c, -eth_probe), so switching ETH_PROBE without a clean rebuilds hal_uart.o and the objects that test the -D.
BOARD_FEATURES_ON := $(if $(filter 1,$(I2C)),I2C) \
                     $(if $(filter 1,$(ETH_PROBE)),ETH_PROBE) \
                     $(if $(filter 1,$(TFM_NS)),TFM_NS)
BOARD_ROWS        := soft:I2C=1 soft:ETH_MAC=1

# The secure world (row #608): TF-M v2.3.1's platform for this kit, MCUboot as BL2, with the DICE partition; make tfm-secure builds it (mk/arch/cortex-m-targets.mk).
TFM_PLATFORM   := stm/stm32h573i_dk
# The identity backend under TF-M (#608 slice 5): TFM_NS=1 links the DICE partition's non-secure client, which answers ATTEST, ATTEST_CERT and ATTEST_CSR through psa_call and reports the trustzone tier (TFW_CRYPTO_TRUSTZONE, 4); mk/firmware.mk selects it. Off by default; TFM_NS=1 lays the image out in TF-M's non-secure region (above).
TFM_IDENTITY_SRCS := src/tz/dice_client_psa.c
# The image with the Ethernet MAC under TF-M: make tfm-secure builds, size-checks and signs it after TF-M, once scripts/tfm-ns-needs.py has found in TF-M's source that the Non-secure side has what it takes: the MAC, its RMII pins (docs/boards/stm32h573i-dk.md), the clocks of both, the register that selects RMII, the RAM its DMA reads and writes, and the HCLK that F_CPU above states.
TFM_NS_ROWS  := ETH_MAC=1
TFM_NS_NEEDS := eth pa1 pa2 pa7 pc1 pc4 pc5 pg11 pg12 pg13 \
                gpioa-clk gpioc-clk gpiog-clk eth-clk sbs-pmcr \
                ns-data hclk=240000000
# make tfm-flash (slice 9): TF-M's flash_layout.h gives offsets; these are the part's flash aliases they add to (ST's stm32h573xx.h FLASH_BASE_S and FLASH_BASE_NS), BL2 and the secure image through the secure one. TZEN reads 0xB4 in the option bytes when TrustZone is on (0xC3 is the factory's off); tfm-flash reads it from the board record only.
TFM_FLASH_S_BASE  := 0x0C000000
TFM_FLASH_NS_BASE := 0x08000000
TFM_TZEN_ON       := 0xB4
TFM_TZEN_OFF      := 0xC3
# What TF-M's build answers for BL2_SETS_OB: 0. TF-M's boot_hal_cfg.h defines TFM_ENABLE_SET_OB, with which BL2 programs option bytes on its first boot; scripts/tfm-build.sh builds this board's BL2 without it, and without WRP and HDP (src/tz/tfm/bl2_no_option_bytes.h). make tfm-layout fails when the build answers otherwise (CI's tfm-secure job runs it); make tfm-flash refuses a 1 whatever this says.
TFM_BL2_SETS_OB   := 0

# Written through the kit's ST-LINK/V3E with ST's STM32CubeProgrammer CLI (UM2237), which reads and writes the STM32H5's flash and prints its option bytes; mk/arch/cortex-m.mk holds the recipes.
CM_FLASH_TOOL  := stm32cubeprog
CM_FLASH_BASE  := 0x08000000
# CM_FLASH_TOOL=pyocd is the second path, the one a lane has (pip install pyocd; pyocd pack install stm32h573iitx): the option bytes are read as the FLASH
# registers that hold their current values (RM0481, FLASH_*_CUR at the non-secure FLASH base; the offsets are the DFP's STM32H573.svd), read only, and the
# record names TZEN (OPTSR2_CUR[31:24]) and PRODUCT_STATE (OPTSR_CUR[15:8], 0xED is Open).
CM_PROBE_TARGET   := stm32h573iitx
CM_PYOCD_OB_REGS  := OPTSR_CUR=0x40022050 OPTSR2_CUR=0x40022070 NSBOOTR_CUR=0x40022080 SECBOOTR_CUR=0x40022088 OTPBLR_CUR=0x40022090 \
                     SECWM1R_CUR=0x400220E0 WRP1R_CUR=0x400220E8 HDP1R_CUR=0x400220F8 SECWM2R_CUR=0x400221E0 WRP2R_CUR=0x400221E8 HDP2R_CUR=0x400221F8
CM_PYOCD_OB_BYTES := TZEN=OPTSR2_CUR:24 PRODUCT_STATE=OPTSR_CUR:8

# make lock-check (mk/arch/cortex-m.mk), from RM0481 Rev 6; docs/boards/stm32h573i-dk.md says what is still to confirm on a part. Nothing here writes a protection.
# DBGMCU_SR as access port 0 sees it (66.12.4): bit 17 is set while the core's access port, 1, is enabled; bit 16 and bits 1:0 say that port 0 is enabled and that
# ports 0 and 1 are present, which each value read through port 0 says.
CM_LOCK_PORT := DBGMCU_SR=0xE00E40FC:0x00020000:0x00010003
# The unique id, 96 bits (67.1).
CM_LOCK_UID  := UID_31_0=0x08FFF800 UID_63_32=0x08FFF804 UID_95_64=0x08FFF808
# tfw-boot's region in 8 KiB sectors of bank 1, first to last.
cm_h5_first = (($(BOOT_BASE) - $(CM_FLASH_BASE)) / 8192)
cm_h5_last  = (($(BOOT_BASE) + $(BOOT_SECTION) - 1 - $(CM_FLASH_BASE)) / 8192)
# WRP1R_CUR (7.11.35): one bit for four sectors, 0 write protected, 1 not.
cm_h5_wrp   = ((2 << $(cm_h5_last) / 4) - (1 << $(cm_h5_first) / 4))
# HDP1R_CUR (7.11.39): the hide area's first sector in bits 6:0, its last in bits 22:16. The factory value is first 1, last 0, an area of no size (7.6.2). The area is
# hidden only while the hide level is 2 or more (7.6.2), which the image raises and no option byte shows.
cm_h5_hdp   = ($(cm_h5_last) << 16 | $(cm_h5_first))
CM_LOCK_PARTS = $(shell printf 'WRP=WRP1R_CUR:0x%08X:0x00000000:0x%08X HDP=HDP1R_CUR:0x007F007F:0x%08X:0x00000001' \
                  $$(($(cm_h5_wrp))) $$(($(cm_h5_wrp))) $$(($(cm_h5_hdp))))
