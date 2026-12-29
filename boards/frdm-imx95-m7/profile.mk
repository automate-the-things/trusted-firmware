# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# NXP FRDM-IMX95-PRO, the firmware core on the i.MX 95's Cortex-M7 (SPEC row `imx95`, first slice): a board of the generic Cortex-M port, whose reference board is mps2-an505.
ARCH           := cortex-m
CPU            := cortex-m7
SOC            := imx95
# The part board-check's budgets are checked against (scripts/board-check.py, PARTS): the M7 of the board's MIMX9596 (UM12527 §1.2 Table 1).
MCU            := mimx9596-m7
# The generic script with the resource table's checks (mk/arch/cortex-m.mk).
CM_LDSCRIPT    := mk/arch/cortex-m/imx95.ld

# The core clock, TFW_CM_CPU_HZ in board_profile.h (to CONFIRM there).
F_CPU          := 800000000

# The memory map, as the M7 sees it (IMX95RM, the Cortex-M7 memory map; to CONFIRM): ITCM 256 KiB at 0x00000000 for code, DTCM 256 KiB at 0x20000000 for data.
FLASH_BUDGET   := 196608
RAM_BUDGET     := 65536
FLASH_TOTAL    := 262144
RAM_TOTAL      := 262144

# AHAB alone (#1440 slice 8, docs/plans/1440.md): the boot container's AHAB verifies the M7 image and the System Manager starts it from the vector at ITCM 0, so the application links at the ITCM base and no tfw-boot region is reserved (no BOOT_SECTION, BOOT_BASE or BOOT_BUDGET).
APP_BASE       := 0x00000000
RAM_BASE       := 0x20000000
RAM_END        := 0x2003FFFF

# With no tfw-boot to check a staged trailer at the next reset, OTA_ACTIVATE's manifest check (src/core/ota_manifest.c) is the install-time gate in the running M7 (docs/plans/1440.md slice 11): trailer v1 with board id 0x41, the SUIT gate with the software floor (O10 (a)), then the trailer's signature under the pinned image key (O7 (a)). Linked with the manifest check, where the board stages an image.
BOARD_OTA_GATE_SRCS := src/core/ota_gate_imx95.c src/core/ota_gate_trailer.c

# The region the image is measured over (mk/release.mk's provenance): the application region, TFW_APP_REGION_BASE and TFW_APP_REGION_SIZE in board_profile.h.
FWHASH_BASE    := $(APP_BASE)
FWHASH_SIZE    := $(FLASH_BUDGET)

# IMX_BOOT=1: the image the boot container carries, the same layout without the remoteproc resource table, in its own BUILD_DIR (FW_DIR suffix -imxboot).
IMX_BOOT       ?= 0
ifneq ($(filter-out 0 1,$(IMX_BOOT)),)
$(error IMX_BOOT is 0 or 1, not "$(IMX_BOOT)")
endif
ifeq ($(IMX_BOOT),1)
# Absolute paths: build/, ./build and the repo's absolute build/ all match.
ifeq ($(abspath $(BUILD_DIR)),$(abspath build))
$(error IMX_BOOT=1 links no resource table: give it its own BUILD_DIR (make BOARD=frdm-imx95-m7 IMX_BOOT=1 BUILD_DIR=build/imx95-imxboot firmware), or the ELF linked for the other mode is reused)
endif
BOARD_FEATURES_ON += IMXBOOT
# No resource table: remoteproc is development-only and the M7 is closed to the A55 outside it (owner ruling 1873 item 459, Q7; #50). The default image, the one remoteproc loads, keeps it.
BOARD_HAL_OPTIONAL += src/hal/cortex-m/imx95/rsc_table.c
endif

# The soft root, and CRYPTO=ele: the EdgeLock secure enclave as the key tier (src/crypto/ele/provider.c over the HAL's ele_mu.c, tier TFW_CRYPTO_SOC_ENCLAVE once it is up). Built, not run: TFW_IMX95_ELE_MU_BASE is zero until its citation lands (docs/plans/1440.md slice 4), so tfw_crypto_init refuses and sends nothing, and CAPS reports no tier. No alias certificate and no CSR: board_profile.h turns both off.
BOARD_TIERS    := soft ele
ARCH_CRYPTO_TIERS  := ele
# p256_key_slot.c: the image key tfw_crypto_verify_image verifies under, erased until it is provisioned. Its pin's parser, boot/boot_platform.c, is in every image with a RAM_END (mk/firmware.mk, IDENTITY_SRCS).
ARCH_CRYPTO_SRCS_ele = src/crypto/sha256.c src/crypto/ele/provider.c boot/verify/p256_key_slot.c
# Nothing to provision: the enclave makes the key at each start and keeps it. mk/firmware.mk refuses PROVISION=1.
ARCH_PROV_BACKEND_ele := none

# PWM on the M7's TPM (src/hal/cortex-m/imx95/hal_pwm.c), off by default: the TPM instance the System Manager gives the M7 is open (docs/imx95/architecture.md question 17), so TFW_IMX95_TPM_BASE is zero and every PWM call answers unsupported.
PWM               ?= 0
BOARD_DEFS        += $(if $(filter 1,$(PWM)),-DTFW_CM_PWM=1)
BOARD_FEATURES_ON += $(if $(filter 1,$(PWM)),PWM)
BOARD_ROWS        += soft:PWM=1

# The SAR ADC (src/hal/cortex-m/imx95/hal_adc.c), off by default: its base is to CONFIRM (TFW_IMX95_ADC_BASE in board_profile.h, zero until a pinned source gives it) and nothing has run it on the board.
ADC               ?= 0
BOARD_DEFS        += $(if $(filter 1,$(ADC)),-DTFW_CM_ADC=1)
BOARD_FEATURES_ON += $(if $(filter 1,$(ADC)),ANALOG)
BOARD_ROWS        += soft:ADC=1

# I2C over one LPI2C as a polled master (src/hal/cortex-m/imx95/hal_bus.c), off by default.
I2C               ?= 0
BOARD_DEFS        += $(if $(filter 1,$(I2C)),-DTFW_CM_I2C=1)
BOARD_FEATURES_ON += $(if $(filter 1,$(I2C)),I2C)
BOARD_ROWS        += soft:I2C=1

# Tone on a GPT output compare, off by default: the timer's base is to CONFIRM (docs/imx95/architecture.md question 17), so every call answers TFW_ERR_UNSUPPORTED until it is known.
TONE              ?= 0
BOARD_DEFS        += $(if $(filter 1,$(TONE)),-DTFW_CM_TONE=1)
BOARD_FEATURES_ON += $(if $(filter 1,$(TONE)),TONE)
BOARD_ROWS        += soft:TONE=1

# The tamper-response engine (#50 slice 2; mk/firmware.mk HSM_SRCS, behind src/hal/cortex-m/imx95/hsm_port.c), off by default: built in CI in the soft:HSM=1 row, never loaded on the board. Every id and the tenant key are zero in board_profile.h, so every action is unsupported and every policy load is refused (docs/hsm-self-defence/engineering.md).
HSM               ?= 0
ifneq ($(filter-out 0 1,$(HSM)),)
$(error HSM is 0 or 1, not "$(HSM)")
endif
# mk/firmware.mk links the engine for the soft tier alone, so an image of another tier named -hsm would not have it.
ifeq ($(HSM),1)
ifneq ($(or $(CRYPTO),soft),soft)
$(error HSM=1 needs CRYPTO=soft on $(BOARD) -- the tamper-response engine is not linked on CRYPTO=$(CRYPTO))
endif
endif
BOARD_FEATURES_ON += $(if $(filter 1,$(HSM)),HSM)
BOARD_ROWS        += soft:HSM=1
