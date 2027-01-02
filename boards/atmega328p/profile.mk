# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
ARCH           := avr
MCU            := atmega328p
F_CPU          := 16000000
AVRDUDE_PART   := m328p
AVRDUDE_PROG   := arduino
AVRDUDE_PORT   ?= /dev/ttyUSB0
AVRDUDE_BAUD   := 115200
# The flash budget is the whole application region below tfw-boot (0x0000-0x6FFF, 28 672 bytes): network OTA over the W5x00 is required on every board, the 328P included. The element-tier ETH=1 images, ATTEST_CSR included, fit under it with either controller; `make size-check BOARD=atmega328p ETH=1` prints the size.
FLASH_BUDGET   := 28672
RAM_BUDGET     := 1024
FLASH_TOTAL    := 32768
RAM_TOTAL      := 2048

# The stack check (mk/firmware.mk, size-check): the RAM budget counts static data only, and an ATTEST_CSR or OTA_ACTIVATE request runs within a few dozen bytes of the static data (scripts/avr-stack-depth.py prints the path). The least margin is 0: the script already counts every push in a function's body as live at its deepest call and adds the deepest interrupt, and the measurement shows no stack use it leaves out, so a margin above 0 would be a guess, not a figure.
STACK_CHECK    := 1
STACK_MIN_LEFT := 0

# Tfw-boot's geometry.
BOOT_SECTION   := 4096
BOOT_BASE      := 0x7000
BOOT_BUDGET    := 4096
RAM_END        := 0x08FF

# The application slot size-check holds the HEX to and provenance measures from (mk/firmware.mk, mk/release.mk): [0, BOOT_BASE), TFW_APP_REGION_SIZE in board_profile.h, never the part's tfw-boot section.
FWHASH_BASE    := 0
FWHASH_SIZE    := 28672

# EESAVE, the fuse bit that keeps the EEPROM through a chip erase: high fuse bit 3 (ATmega328P data sheet, Memory Programming, the Fuse High Byte table).
BOOT_EESAVE_FUSE := hfuse
BOOT_EESAVE_BIT  := 3

# The lock bits that must read programmed (0) before the part is called provisioned: `make lock-check` reads the lock byte back and refuses otherwise (mk/arch/avr.mk, SPEC device-provisioning R6).
BOOT_LOCK_PROGRAMMED := 0:LB1 1:LB2 4:BLB11 5:BLB12

# The Ethernet controller an ETH=1 image drives (docs/ethernet-transport/): the Ethernet Shield Rev3's W5100 unless the command line says w5500 for Shield 2.
ETH_CHIP       ?= w5100

# The ATmega328P is supported only with a secure element: its one tier and its default are the element's, and CRYPTO=soft and CRYPTO=auto (which links the soft root beside the element) are refused here (mk/firmware.mk, BOARD_REFUSED_TIERS) rather than built.
CRYPTO         ?= atecc608a
BOARD_TIERS    := atecc608a
BOARD_REFUSED_TIERS := soft auto

# firmware-matrix also builds the element tier with Ethernet, on either shield's controller (#55 Q1): it must stay inside the budgets above.
BOARD_ROWS     := atecc608a:ETH=1 atecc608a:ETH=1,ETH_CHIP=w5500

# The provisioning image tfwprov drives, a jig image and never a production one (scripts/prov-absent-check.py): a row so that size-check holds it to the same budgets.
BOARD_ROWS     += atecc608a:PROVISION=1

# The external store the OTA stager writes into: its driver is src/store/$(OTA_STORE).c, linked by mk/firmware.mk when OTA_STAGE=1.
OTA_STORE      := spi_nor

# No boot-time rollback on this part (docs/SPEC.md): tfw-boot's store row keeps the signature check and the activation, and drops the restore from PREV and the confirm.
BOOT_PREV      ?= 0

# Its fallback has no PREV restore, so the application does not back up to PREV: mk/firmware.mk links ota_prev_none.c in place of ota_prev.c (docs/ota/architecture.md, "The 328P and 32U4 fallback from PREV").
OTA_NO_PREV    := 1

# The soft root's identity (mk/firmware.mk SOFT_ID): the HMAC signer, which links no P-256 code.
BOARD_SOFT_ID  := hmac
