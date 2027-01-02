# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# tfw-boot: a SECOND, separate image.

# Tfw-boot's own hardware layer, flash, EEPROM, UART, handoff placement, jump and reset, one file per architecture, named for it.
BOOT_HAL_DIR := boot/hal/$(ARCH)

# The SoC's half of the bootloader's HAL, on an architecture that splits its HAL by SoC as mk/firmware.mk's HAL_SOC_DIR does: every .c under boot/hal/<arch>/<soc>/, the SoC file both images share for what $(HAL_DIR)/hal_early.c asks of the part (the watchdog and the reset cause, on Cortex-M), its core clock where that is a file of its own (stm32h5's hal_clock.c), the SoC's register-free tables where it has them (nrf54l's soc_tables.c: the baud table, the PSEL encoding, the revision and the RRAM's bounds), and its reset-cause decode where it has a register for one (nrf54l's soc_reset.c), and its LPUART divisor search where it has one (mcxn94x's lpuart_baud.c, the arithmetic both images' UARTs share).
BOOT_SOC_SRCS := $(if $(SOC),$(wildcard $(BOOT_HAL_DIR)/$(SOC)/*.c $(HAL_DIR)/$(SOC)/hal_soc.c \
                                        $(HAL_DIR)/$(SOC)/hal_clock.c $(HAL_DIR)/$(SOC)/soc_tables.c \
                                        $(HAL_DIR)/$(SOC)/soc_reset.c $(HAL_DIR)/$(SOC)/lpuart_baud.c))


# The tier, chosen at LINK time exactly as CRYPTO is for the application.
BOOT_TIER ?= $(if $(filter 4096,$(BOOT_SECTION)),atecc608a,soft)
ifeq ($(BOOT_TIER),soft)
BOOT_TIER_SRCS := boot/tier/cdi_soft.c
else ifeq ($(BOOT_TIER),atecc608a)
# The element driver the APPLICATION links, not a second copy of it.
BOOT_TIER_SRCS := boot/tier/cdi_atecc.c src/crypto/atecc608a/atecc.c \
                  $(HAL_DIR)/hal_bus.c $(HAL_DIR)/hal_sys.c src/core/board_lookup.c \
                  boards/$(BOARD)/board.c
else ifeq ($(BOOT_TIER),enclave)
# The MCXN947's ELS holds the CDI (#426 slice 5): the ELS driver the application links, not a second copy of it.
BOOT_TIER_SRCS := $(BOOT_HAL_DIR)/$(SOC)/boot_els.c $(HAL_DIR)/$(SOC)/els.c
BOOT_TIER_INC  := -I$(HAL_DIR)/$(SOC)
else
$(error unknown BOOT_TIER "$(BOOT_TIER)" -- expected soft, atecc608a or enclave)
endif
# boot_els.c is the enclave tier's, not the SoC's: off every other tier's link.
BOOT_SOC_SRCS := $(filter-out %/boot_els.c,$(BOOT_SOC_SRCS))
# rp2350/boot_otp.c and rp_otp.c take the device secret from OTP: no tier links them yet, and beside cdi_soft.c they would define the CDI functions twice. rp_otp_prov.c, with rp_trng.c, writes it there for good: no image links that.
BOOT_SOC_SRCS := $(filter-out $(addprefix %/rp2350/,boot_otp.c rp_otp.c rp_otp_prov.c rp_trng.c),$(BOOT_SOC_SRCS))

# The signature backend.
BOOT_MEASURING_GOAL := $(filter bootloader-budget boot-core-size,$(MAKECMDGOALS))
BOOT_SIG ?= $(if $(BOOT_MEASURING_GOAL),ed25519-donna,$(if $(filter atecc608a,$(BOOT_TIER)),atecc608a,p256-soft))
BOOT_SIG_OPT_CFLAGS :=
ifeq ($(BOOT_SIG),ed25519-donna)
BOOT_SIG_SRCS := boot/verify/verify_ed25519_donna.c boot/verify/donna_shim.c \
                 src/third_party/ed25519-donna/ed25519.c
else ifeq ($(BOOT_SIG),atecc608a)
# The element verifies.
BOOT_SIG_SRCS := boot/verify/verify_atecc608a.c
else ifeq ($(BOOT_SIG),p256-soft)
# P-256 ECDSA in software: the element's signature over the same trailer v1, so one signed image serves both tiers.
BOOT_SIG_SRCS := boot/verify/verify_p256_soft.c boot/verify/p256_key_slot.c \
                 src/third_party/micro-ecc/uECC.c
BOOT_SIG_SU_SRC    := src/third_party/micro-ecc/uECC.c
BOOT_SIG_SU_CFLAGS  = $(UECC_BOOT_CFLAGS)
BOOT_SIG_SU_FN     := uECC_verify
# Two code-size options for this backend on AVR, every tfw-boot object and micro-ecc: avr-gcc 14.2 splits each 32-bit value into bytes and hoists loop invariants into registers it then saves, and both cost the 2560's soft row more than the 8 KB section holds.
BOOT_SIG_OPT_CFLAGS := $(if $(filter avr,$(ARCH)),-fno-split-wide-types -fno-move-loop-invariants)
else
$(error unknown BOOT_SIG "$(BOOT_SIG)" -- expected ed25519-donna, atecc608a or p256-soft)
endif
# What bootloader-budget reports the peak stack frame of: donna's verify unless the arm names its own.
BOOT_SIG_SU_SRC    ?= src/third_party/ed25519-donna/ed25519.c
BOOT_SIG_SU_CFLAGS ?= $(DONNA_CFLAGS)
BOOT_SIG_SU_FN     ?= ed25519_sign_open

# Where the measurement is computed.
BOOT_MEASURE ?= $(if $(filter enclave,$(BOOT_TIER)),soft,$(BOOT_TIER))
ifeq ($(BOOT_MEASURE),soft)
# The size-first SHA-256: the same digest, sha256.h's API, a third of the bytes.
BOOT_MEASURE_SRCS := boot/measure/measure_soft.c src/crypto/sha256_small.c
else ifeq ($(BOOT_MEASURE),atecc608a)
BOOT_MEASURE_SRCS := boot/measure/measure_atecc608a.c
else
$(error unknown BOOT_MEASURE "$(BOOT_MEASURE)" -- expected soft or atecc608a)
endif

# OTA in the boot section, or not.
BOOT_OTA ?= $(if $(and $(filter atecc608a,$(BOOT_SIG)),$(filter-out 4096,$(BOOT_SECTION))),1,0)
ifeq ($(BOOT_OTA),1)
BOOT_OTA_SRCS := boot/recovery/recovery_ota.c boot/boot_ota.c boot/boot_session.c src/proto/frame.c
BOOT_OTA_DEFS :=
else
# The Cortex-M halt names its refusal in an EVENT frame, so it takes the framer; the AVR halt has no room for it and stops mute.
BOOT_OTA_SRCS := $(BOOT_HAL_DIR)/recovery_halt.c boot/recovery/session_none.c $(if $(filter cortex-m,$(ARCH)),src/proto/frame.c)
BOOT_OTA_DEFS :=
endif

# The application-staged image in the external OTA store, or not.
BOOT_STORE ?= 0
ifeq ($(BOOT_STORE),1)
ifeq ($(OTA_STORE),)
$(error BOOT_STORE=1 but $(BOARD_DIR)/profile.mk names no OTA_STORE -- this board has no external store)
endif
BOOT_STORE_SRCS := boot/boot_stage.c boot/boot_cose.c $(BOOT_HAL_DIR)/boot_ota_store_$(ARCH).c
else
BOOT_STORE_SRCS := boot/boot_stage_none.c
endif

# The 2560's swap-move, on a board with two slots (BOOT_AB in profile.mk) and only where an image lands in the secondary: the store's copy, or the serial session's (TFW_OTA_STAGE_DEST).
BOOT_PREV ?= 1
#
# boot_swap.c verifies OTA_CONFIRM's signature with the Sig_structure boot_cose.c builds, so it brings boot_cose.c along on the serial row too; the store row already links it, and BOOT_SRCS's sort drops the second name.
BOOT_SWAP_SRC := boot/boot_swap_none.c
ifeq ($(BOOT_AB),1)
ifneq ($(BOOT_OTA)$(BOOT_STORE),00)
BOOT_SWAP_SRC := boot/boot_swap.c boot/boot_cose.c
endif
else ifeq ($(BOOT_STORE),1)
ifeq ($(BOOT_PREV),1)
BOOT_SWAP_SRC := boot/boot_prev.c
endif
endif
BOOT_STORE_SRCS += $(BOOT_SWAP_SRC)

# Sorted, for the same reason mk/firmware.mk sorts: a wildcard's order depends on the filesystem, and link order affects the image, so an unsorted list makes the reproducibility check pass on one machine and fail on another.
BOOT_CFG     := $(BOOT_TIER)-$(BOOT_MEASURE)-$(BOOT_SIG)-ota$(BOOT_OTA)-store$(BOOT_STORE)$(AB_SUFFIX)$(if \
                $(and $(filter 1,$(BOOT_STORE)),$(if $(filter 1,$(BOOT_AB)),,1),$(if $(filter 1,$(BOOT_PREV)),,1)),-noprev)$(if \
                $(and $(filter p256-soft,$(BOOT_SIG)),$(filter-out 0,$(UECC_OPT))),-uecc$(UECC_OPT))$(if \
                $(strip $(BOOT_OPT_EXTRA)),-x$(firstword $(shell printf '%s' '$(subst ','\'',$(strip $(BOOT_OPT_EXTRA)))' | cksum)))$(AB_SUFFIX)
BOOT_DIR_OUT := $(BUILD_DIR)/$(BOARD)/boot/$(BOOT_CFG)
BOOT_TARGET  := $(BOOT_DIR_OUT)/tfw-boot

# Cortex-M's jump to the application, apart from boot_hal_cortex-m.c because its msr and bx are the one Arm instruction there, and the host compiles that file. The STM32H5 leaves through boot_hide.c instead, which raises the part's hide level on the way (#1902).
BOOT_JUMP_SRCS := $(if $(filter cortex-m,$(ARCH)),$(if $(filter stm32h5,$(SOC)),\
                    $(BOOT_HAL_DIR)/stm32h5/boot_hide.c,$(BOOT_HAL_DIR)/boot_jump.c))

BOOT_SRCS := $(sort \
  boot/boot_main.c boot/boot_image.c boot/boot_handoff.c boot/boot_store.c \
  boot/boot_request.c boot/boot_entry.c \
  boot/boot_platform.c boot/boot_policy.c boot/boot_trial.c \
  $(BOOT_HAL_DIR)/boot_hal_$(ARCH).c $(BOOT_SOC_SRCS) $(ARCH_BOOT_SRCS) $(BOOT_JUMP_SRCS) \
  src/proto/crc16.c src/proto/crc16_update.c \
  $(HAL_DIR)/hal_early.c src/core/secure_zero.c \
  $(BOOT_MEASURE_SRCS) $(BOOT_OTA_SRCS) $(BOOT_STORE_SRCS) $(BOOT_TIER_SRCS) $(BOOT_SIG_SRCS))

# The architecture's startup, assembly, kept out of BOOT_SRCS because every loop over those compiles C. mk/arch/avr.mk says why the boot has its own.
BOOT_START_OBJ := $(patsubst %.S,$(BOOT_DIR_OUT)/%.o,$(ARCH_BOOT_START_SRC))
BOOT_OBJS := $(patsubst %.c,$(BOOT_DIR_OUT)/%.o,$(BOOT_SRCS)) $(BOOT_START_OBJ)

# The same reproducibility flags as the application, and for a stronger reason: the bootloader is what a verifier must be able to identify, and a bootloader nobody can rebuild byte-for-byte is a root of trust nobody can audit.
BOOT_CFLAGS := -std=c11 $(ARCH_MACH_CFLAGS) $(ARCH_OPT_CFLAGS) \
               -Wall -Wextra -Werror -Wconversion -Wshadow \
               -Wpointer-arith -Wcast-qual -Wstrict-prototypes \
               -ffile-prefix-map=$(CURDIR)=. \
               -Iinclude -Isrc -Isrc/proto -Isrc/crypto -Isrc/crypto/atecc608a \
               -I$(HAL_DIR) -Isrc/third_party/ed25519-donna -Isrc/third_party/micro-ecc \
               -Iboot -Iboot/verify -I$(BOOT_HAL_DIR) -I$(BOARD_DIR) $(BOOT_TIER_INC) \
               -DTFW_BOARD_HEADER='"board_profile.h"' $(BOOT_OTA_DEFS) $(BOARD_DEFS) \
               $(ARCH_BOOT_OPT_CFLAGS) $(BOOT_SIG_OPT_CFLAGS) $(BOOT_OPT_EXTRA)

# The vendored tree, built without -Werror and without our warning set.
DONNA_CFLAGS := -std=gnu11 $(ARCH_MACH_CFLAGS) $(ARCH_OPT_CFLAGS) \
                -ffile-prefix-map=$(CURDIR)=. \
                -DED25519_REFHASH -DED25519_CUSTOMRANDOM -DED25519_NO_INLINE_ASM \
                -Iboot/verify/shim -Isrc/third_party/ed25519-donna \
                -include boot/verify/donna_shim.h $(BOOT_OPT_EXTRA)

# micro-ecc (BOOT_SIG=p256-soft), vendored and built the same way, configured only by its own macros: secp256r1 only, no compressed points, verify is all tfw-boot calls (--gc-sections drops the rest).
UECC_OPT  ?= 0
BOOT_OPT_EXTRA ?=
UECC_DEFS := -DuECC_SUPPORTS_secp160r1=0 -DuECC_SUPPORTS_secp192r1=0 \
             -DuECC_SUPPORTS_secp224r1=0 -DuECC_SUPPORTS_secp256k1=0 \
             -DuECC_SUPPORTS_secp256r1=1 -DuECC_SUPPORT_COMPRESSED_POINT=0 \
             -DuECC_OPTIMIZATION_LEVEL=$(UECC_OPT)
UECC_BOOT_CFLAGS := -std=gnu11 $(ARCH_MACH_CFLAGS) $(ARCH_OPT_CFLAGS) \
                    -ffile-prefix-map=$(CURDIR)=. $(UECC_DEFS) $(ARCH_UECC_CFLAGS) \
                    -Isrc/third_party/micro-ecc $(ARCH_BOOT_OPT_CFLAGS) $(BOOT_SIG_OPT_CFLAGS) $(BOOT_OPT_EXTRA)

# Where .text starts and where the handoff block and the stack go are the architecture's to say, ARCH_BOOT_PLACEMENT_LDFLAGS, which also explains why a board with no boot section still gets through every unrelated make invocation.
BOOT_LDFLAGS := $(ARCH_LDFLAGS) $(ARCH_BOOT_PLACEMENT_LDFLAGS) $(BOOT_OPT_EXTRA)

$(BOOT_DIR_OUT)/src/third_party/ed25519-donna/%.o: src/third_party/ed25519-donna/%.c
	@mkdir -p $(dir $@)
	@$(ARCH_CC) $(DONNA_CFLAGS) -MMD -MP -frandom-seed=$(notdir $<) -c -o $@ $<

$(BOOT_DIR_OUT)/src/third_party/micro-ecc/%.o: src/third_party/micro-ecc/%.c
	@mkdir -p $(dir $@)
	@$(ARCH_CC) $(UECC_BOOT_CFLAGS) -MMD -MP -frandom-seed=$(notdir $<) -c -o $@ $<

$(BOOT_DIR_OUT)/%.o: %.c
	@mkdir -p $(dir $@)
	@$(ARCH_CC) $(BOOT_CFLAGS) -MMD -MP -frandom-seed=$(notdir $<) -c -o $@ $<

$(BOOT_DIR_OUT)/%.o: %.S
	@mkdir -p $(dir $@)
	@$(ARCH_CC) $(ARCH_MACH_CFLAGS) -MMD -MP -c -o $@ $<

# See the same line in mk/firmware.mk: the headers each object read.
-include $(BOOT_OBJS:.o=.d)

# A failed link is REPORTED, not dumped.
$(BOOT_TARGET).elf: $(BOOT_OBJS)
	@$(ARCH_CC) $(BOOT_LDFLAGS) -o $@ $(BOOT_OBJS) 2>$(BOOT_DIR_OUT)/link.err || { \
	  sh scripts/boot_link_report.sh $(BOOT_DIR_OUT)/link.err '$(BOARD)' || exit 1; \
	  echo; \
	  $(MAKE) --no-print-directory boot-core-size || true; \
	  echo; \
	  echo "See docs/secure-boot/engineering.md. The budget is"; \
	  echo "$(BOOT_BUDGET) bytes because BOOTSZ $(BOOT_SECTION) is this part's largest"; \
	  echo "setting -- there is nothing to raise it to."; \
	  exit 1; }

# objcopy -R .eeprom only: mk/handoff.ld makes `.handoff` NOLOAD, so it carries no bytes and no derived image includes it.
$(BOOT_TARGET).hex: $(BOOT_TARGET).elf
	@$(ARCH_OBJCOPY) -O ihex -R .eeprom $< $@


# ---------------------------------------------------------------- host tests
#
# The bootloader's logic on x86 against test/mock/boot_hal_mock.c, exactly as
# the application's layers run against test/mock/hal_mock.c.
#
# Their own rules rather than mk/host.mk's pattern, and they live in
# test/unit/boot/ so that pattern's wildcard does not claim them: each links a
# DIFFERENT set of sources. There is no one library here -- test_boot_policy
# links the real Ed25519 and its own key slot, test_boot_ota links no hardware
# at all -- and a single link line covering all of them would drag donna's 150 KB
# into suites that have no business with it.
## bootloader-check: build every SUPPORTED bootloader configuration
#
# The supported set, and it is short because the boot section is small. Each row
# is a configuration that fits on that board; anything not listed is not
# supported, and `make bootloader` and `make boot-flash` refuse it before they
# build anything (below). `make bootloader-budget` measures any configuration;
# `make bootloader-candidate` builds and sizes a row before it joins (below).
#
#   328P / 32U4  4 KB section  element hash + element verify, no OTA in boot
#   328P         4 KB section  the same plus the store: the copy and the
#                              activation's signature check, no PREV restore and
#                              no confirm (BOOT_PREV=0, owner queue 176 (a));
#                              measured 1498 bytes over: not a supported row
#   2560         8 KB section  the same, plus OTA in boot or the external store
#   mps2-an505   32 KB region  soft hash + P-256 in software, no OTA, no store
#                              (#161, QEMU's Cortex-M33; mk/arch/cortex-m.mk);
#                              the same with OTA in boot, single-slot, and
#                              the same with the memory store (OTA_STORE :=
#                              mem, the copy and PREV of boot_prev.c), which
#                              the QEMU wire run boots under the OTA_STAGE=1
#                              image and the OTA cycle row
#   mps2-an500   32 KB region  the base row and the store row on QEMU's
#                              Cortex-M7, at address 0, both booted as on
#                              mps2-an505
#   both MPS2    A/B           the store row with two slots (a trailing :ab,
#                              BOOT_AB=1): swap-move, the one trial, confirm
#                              and rollback as on the 2560 (boot_swap.c), the
#                              slots in board_profile.h, which the QEMU wire
#                              run boots under the A/B OTA_STAGE=1 image
#   stm32h573i-dk 32 KB region mps2-an505's base row (#14); its writes to the slot and the
#                              platform block go through the flash interface
#                              (boot/hal/cortex-m/stm32h5/h5_flash.c)
#   nucleo-h563zi 32 KB region the same on the STM32H563 (#1891), its console
#                              on USART3 (soc_console.h)
#   rp2350-pico2w 32 KB region the same; platform writes through the boot ROM
#                              (row rp2350, boot/hal/cortex-m/rp2350/)
#   nrf54l15-dk  32 KB region  the same on the nRF54L15's Cortex-M33 (#17); its
#                              platform-block writes go through the RRAM
#                              controller (boot/hal/cortex-m/nrf54l/boot_rram.c)
#   frdm-mcxn947 32 KB region  the same on the MCXN947's core 0 (row mcxn947);
#                              its writes go through the boot ROM's flash
#                              driver (boot/hal/cortex-m/mcxn94x/mcxn_flash.c)
#   frdm-mcxn947 enclave row   the same with the CDI in the ELS (#426 slice 5,
#                              boot_els.c); not yet measured, no Arm toolchain
#                              in the lane that added it
#
# The MPS2 OTA, store and A/B rows are not yet measured: no lane that added
# them had an Arm toolchain, so their bytes used are this target's first run.
#
# Flash used, avr-gcc 14.2.0 with ARCH_BOOT_OPT_CFLAGS (issue #75): 328P 3 746,
# 32U4 3 816, 2560 3 906; 2560 with OTA (session, swap-move, trial) 7 666, was
# 8 190; 2560 with the store 6 256.
#
# The last field is BOOT_STORE. The 2560 with both OTA and the store does not
# fit (8 916 / 8 192 on the element tier with ARCH_BOOT_OPT_CFLAGS; 9 616 at
# c319f07 without), so it is not a row, and each image takes one update path
# (#52): the gate below refuses the pair by name.
#
# The soft tier (#130) has no row without a signature check: every image is
# verified on every row (CA m453, owner item 79). An unverified OTA image is
# remote code execution. docs/dice-attestation/architecture.md, "The soft
# tfw-boot", has the design and the measurements.
#
# Soft rows, BOOT_TIER=soft BOOT_MEASURE=soft BOOT_SIG=p256-soft at the default
# UECC_OPT, measured by lane-verify at 935494f with ld's own overflow message:
#
#   2560, no OTA, no store   fits, 8 190 / 8 192 -- 2 bytes spare. A row.
#                            8 064 / 8 192 with the DeviceID seed, after #173's
#                            rewrites and BOOT_SIG_OPT_CFLAGS (avr-gcc 14.2).
#   2560 with the store      2 680 bytes over. Not a row.
#   2560 with OTA            3 836 bytes over. Not a row.
#   328P, no OTA, no store   4 030 bytes over. Not a row.
#   32U4                     not a row.
#
# The 2560's store and OTA rows shed OTA, never verification (CA m467): with
# OTA shed they are the base row.
#
# A row that stops fitting is a build failure here, which is the point: the
# margin on a 4 KB part is 1 728 bytes and it is the kind of thing that
# disappears one commit at a time.
BOOT_SUPPORTED := \
  atmega328p:atecc608a:atecc608a:atecc608a:0:0 \
  atmega32u4:atecc608a:atecc608a:atecc608a:0:0 \
  atmega2560:atecc608a:atecc608a:atecc608a:0:0 \
  atmega2560:atecc608a:atecc608a:atecc608a:1:0 \
  atmega2560:atecc608a:atecc608a:atecc608a:0:1 \
  atmega2560:soft:soft:p256-soft:0:0 \
  mps2-an505:soft:soft:p256-soft:0:0 \
  mps2-an505:soft:soft:p256-soft:1:0 \
  mps2-an505:soft:soft:p256-soft:0:1 \
  mps2-an505:soft:soft:p256-soft:0:1:ab \
  mps2-an500:soft:soft:p256-soft:0:0 \
  mps2-an500:soft:soft:p256-soft:0:1 \
  mps2-an500:soft:soft:p256-soft:0:1:ab \
  stm32h573i-dk:soft:soft:p256-soft:0:0 \
  nucleo-h563zi:soft:soft:p256-soft:0:0 \
  rp2350-pico2w:soft:soft:p256-soft:0:0 \
  nrf54l15-dk:soft:soft:p256-soft:0:0 \
  frdm-mcxn947:soft:soft:p256-soft:0:0 \
  frdm-mcxn947:enclave:soft:p256-soft:0:0

# A row's optional seventh field, ab, is BOOT_AB=1; a row without it leaves BOOT_AB to the board's profile.mk (1 on the 2560, 0 on the MPS2 boards).
bootloader-check: cm-frame-bound-check
	@fail=0; \
	for row in $(BOOT_SUPPORTED); do \
	  b=$${row%%:*}; r=$${row#*:}; \
	  t=$${r%%:*}; r=$${r#*:}; m=$${r%%:*}; r=$${r#*:}; \
	  g=$${r%%:*}; r=$${r#*:}; o=$${r%%:*}; r=$${r#*:}; s=$${r%%:*}; \
	  ab=; case $$r in *:ab) ab=BOOT_AB=1;; esac; \
	  if ! $(MAKE) --no-print-directory bootloader BOARD=$$b \
	        BOOT_TIER=$$t BOOT_MEASURE=$$m BOOT_SIG=$$g BOOT_OTA=$$o \
	        BOOT_STORE=$$s $$ab; then \
	    echo "SUPPORTED CONFIGURATION NO LONGER FITS: $$row"; fail=1; \
	  elif ! $(MAKE) --no-print-directory boot-load-end-check BOARD=$$b \
	        BOOT_TIER=$$t BOOT_MEASURE=$$m BOOT_SIG=$$g BOOT_OTA=$$o \
	        BOOT_STORE=$$s $$ab; then \
	    echo "SUPPORTED CONFIGURATION RUNS PAST FLASH: $$row"; fail=1; \
	  fi; \
	done; \
	exit $$fail

# The built boot's load end, __data_load_end, the last flash byte .text and .data's initial values occupy, is at most the part's flash.
# region's end address as ARCH_BOOT_LOAD_LIMIT (mk/arch/cortex-m.mk).
BOOT_LOAD_LIMIT := $(or $(ARCH_BOOT_LOAD_LIMIT),$(FLASH_TOTAL))
boot-load-end-check:
	@end=$$($(ARCH_NM) -P $(BOOT_TARGET).elf | awk '$$1 == "__data_load_end" { print $$3 }'); \
	 if [ -z "$$end" ]; then \
	   echo "$(BOOT_TARGET).elf has no __data_load_end"; exit 1; fi; \
	 if [ $$(( 0x$$end )) -gt $$(( $(BOOT_LOAD_LIMIT) )) ]; then \
	   echo "$(BOOT_TARGET).elf ends at 0x$$end, past the part's flash $(BOOT_LOAD_LIMIT)"; exit 1; fi

.PHONY: bootloader-check boot-load-end-check

BOOT_TEST_DIR   := $(HOST_DIR)/boot
BOOT_TEST_SRCS  := $(wildcard test/unit/boot/test_*.c)
BOOT_TEST_BINS  := $(patsubst test/unit/boot/%.c,$(BOOT_TEST_DIR)/%,$(BOOT_TEST_SRCS))

# DED25519_FORCE_32BIT so the host exercises the same 32-bit field arithmetic the AVR build compiles.
BOOT_TEST_CFLAGS := $(HOST_CFLAGS) -Iboot -Iboot/verify -Itest/mock \
                    -Isrc/third_party/ed25519-donna -DF_CPU=16000000UL
BOOT_DONNA_HOST  := -DED25519_REFHASH -DED25519_CUSTOMRANDOM -DED25519_NO_INLINE_ASM \
                    -DED25519_FORCE_32BIT -include boot/verify/donna_shim.h

# boot_policy.c is not here: it is the one unit that calls the verify seam, so every suite that linked it would have to provide a signature backend.
BOOT_LOGIC_SRCS := boot/boot_image.c boot/measure/measure_soft.c boot/boot_handoff.c boot/boot_ota.c \
                   boot/boot_platform.c boot/boot_session.c boot/boot_trial.c \
                   boot/boot_request.c boot/boot_entry.c \
                   src/crypto/sha256.c src/proto/crc16.c src/proto/crc16_update.c \
                   test/mock/boot_hal_mock.c

$(BOOT_TEST_DIR):
	@mkdir -p $(BOOT_TEST_DIR)

# The vendored unit, compiled once without our warning set, the same arrangement mk/host.mk uses for Unity and for the same reason.
$(BOOT_TEST_DIR)/donna_shim.o: boot/verify/donna_shim.c | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -c -o $@ $<

$(BOOT_TEST_DIR)/donna.o: src/third_party/ed25519-donna/ed25519.c | $(BOOT_TEST_DIR)
	@$(HOST_CC) -std=gnu11 -g -O1 $(BOOT_DONNA_HOST) \
	   -Isrc/third_party/ed25519-donna $(EXTRA_CFLAGS) -c -o $@ $<

# The element-backed backends, against the software element.
$(BOOT_TEST_DIR)/test_boot_element: test/unit/boot/test_boot_element.c \
        boot/measure/measure_atecc608a.c boot/verify/verify_atecc608a.c \
        boot/boot_handoff.c src/crypto/atecc608a/atecc.c src/crypto/sha256.c \
        src/core/secure_zero.c src/proto/crc16.c src/proto/crc16_update.c \
        $(ELEMENT_MODEL) test/mock/boot_hal_mock.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_INC) \
	   -o $@ $^ $(EXTRA_LDFLAGS)

# test_measure_atecc608a_mutate drives the element measurement on its own.
$(BOOT_TEST_DIR)/test_measure_atecc608a_mutate: test/unit/boot/test_measure_atecc608a_mutate.c \
        boot/measure/measure_atecc608a.c src/crypto/atecc608a/atecc.c src/core/secure_zero.c src/crypto/sha256.c \
        $(ELEMENT_MODEL) test/mock/boot_hal_mock.c boot/boot_handoff.c \
        src/proto/crc16.c src/proto/crc16_update.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_INC) \
	   -o $@ $^ $(EXTRA_LDFLAGS)

# verify_atecc608a.c under mutation: the same element, the software hash, so the Nonce and the Verify are the only commands the part sees.
$(BOOT_TEST_DIR)/test_boot_verify_atecc_mutate: test/unit/boot/test_boot_verify_atecc_mutate.c \
        boot/verify/verify_atecc608a.c boot/measure/measure_soft.c src/crypto/atecc608a/atecc.c src/core/secure_zero.c \
        src/crypto/sha256.c $(ELEMENT_MODEL) test/mock/boot_hal_mock.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_INC) \
	   -o $@ $^ $(EXTRA_LDFLAGS)

$(BOOT_TEST_DIR)/test_boot_ed25519: test/unit/boot/test_boot_ed25519.c \
        boot/verify/verify_ed25519_donna.c $(BOOT_TEST_DIR)/donna.o $(BOOT_TEST_DIR)/donna_shim.o \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The same backend with its key slot patched after compilation, as the jig patches it: RFC 8032 test 1's public key, so the read-out path runs.
ED25519_TEST_SLOT := \327\132\230\001\202\261\012\267\325\113\376\323\311\144\007\072\016\341\162\363\332\246\043\045\257\002\032\150\367\007\121\032

$(BOOT_TEST_DIR)/verify_ed25519_slot.o: boot/verify/verify_ed25519_donna.c | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -fdata-sections -c -o $@ $<
	@printf '$(ED25519_TEST_SLOT)' > $@.slot
	@objcopy --update-section .rodata.pubkey_slot=$@.slot $@

$(BOOT_TEST_DIR)/test_boot_ed25519_slot: test/unit/boot/test_boot_ed25519_slot.c \
        $(BOOT_TEST_DIR)/verify_ed25519_slot.o $(BOOT_TEST_DIR)/donna.o $(BOOT_TEST_DIR)/donna_shim.o \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The golden signed images (docs/public-surface-stability/) the policy suite verifies.
$(BOOT_TEST_DIR)/test_boot_policy: \
    BOOT_TEST_CFLAGS += -DBOOT_IMAGES_GOLDEN_DIR='"$(CURDIR)/test/data/boot-images"'

$(BOOT_TEST_DIR)/test_boot_policy: test/unit/boot/test_boot_policy.c \
        boot/boot_policy.c $(BOOT_LOGIC_SRCS) $(BOOT_TEST_DIR)/donna.o $(BOOT_TEST_DIR)/donna_shim.o \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The same policy under mutation, with a recording stand-in for verify.
$(BOOT_TEST_DIR)/test_boot_policy_mutate: test/unit/boot/test_boot_policy_mutate.c \
        boot/boot_policy.c $(BOOT_LOGIC_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The application's SHA-256 suite, against the boot's size-first object: the same vectors, so sha256.c and sha256_small.c cannot disagree.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_sha256_small
$(BOOT_TEST_DIR)/test_sha256_small: test/unit/test_sha256.c src/crypto/sha256_small.c src/core/secure_zero.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The same object against seeded mutants: the padding edges hashed every way, the length field's high word, the HMAC key lengths either side of a block.
$(BOOT_TEST_DIR)/test_sha256_small_mutate: test/unit/boot/test_sha256_small_mutate.c \
        src/crypto/sha256_small.c src/core/secure_zero.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)


# micro-ecc for BOOT_SIG=p256-soft, with the boot's UECC_DEFS.
UECC_WORD ?= 1
UECC_HOST_DEFS := $(UECC_DEFS) $(if $(UECC_WORD),-DuECC_WORD_SIZE=$(UECC_WORD))
$(BOOT_TEST_DIR)/uecc.o: src/third_party/micro-ecc/uECC.c | $(BOOT_TEST_DIR)
	@$(HOST_CC) -std=gnu11 -g -O1 $(UECC_HOST_DEFS) $(EXTRA_CFLAGS) -c -o $@ $<

# Every Wycheproof P-256 P1363 vector against micro-ecc, and the shipping backend's contract, and a trailer v1 signed as the element tier signs.
$(BOOT_TEST_DIR)/test_boot_p256_soft: test/unit/boot/test_boot_p256_soft.c \
        boot/verify/verify_p256_soft.c boot/measure/measure_soft.c src/crypto/sha256_small.c src/core/secure_zero.c \
        boot/boot_image.c boot/boot_platform.c src/proto/crc16.c src/proto/crc16_update.c \
        test/mock/boot_hal_mock.c $(BOOT_TEST_DIR)/uecc.o $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(UECC_HOST_DEFS) \
	   -Isrc/third_party/micro-ecc $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The same backend with the key slot that ships, erased: refuses every image.
$(BOOT_TEST_DIR)/test_boot_p256_slot: test/unit/boot/test_boot_p256_slot.c \
        boot/verify/verify_p256_soft.c boot/verify/p256_key_slot.c \
        boot/measure/measure_soft.c src/crypto/sha256_small.c src/core/secure_zero.c \
        test/mock/boot_hal_mock.c $(BOOT_TEST_DIR)/uecc.o $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(UECC_HOST_DEFS) \
	   -Isrc/third_party/micro-ecc $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The slot's own mutants: the suite compiles p256_key_slot.c into its unit, so the slot's size is in view; the unit is data, with no line to cover.
$(BOOT_TEST_DIR)/test_boot_p256_key_slot_mutate: test/unit/boot/test_boot_p256_key_slot_mutate.c \
        boot/verify/p256_key_slot.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $(filter-out boot/verify/p256_key_slot.c,$^) \
	   $(EXTRA_LDFLAGS)

# The ESP32 layer 0's ES256 gate: trailer v1 and the SUIT manifest after an ESP-IDF image, against the mock HAL, with p256-soft and the shared policy primitives the bootloader links (boot/hal/esp32/bootloader_components/main/CMakeLists.txt).
L0_SUIT_HOST   := src/core/suit.c src/core/suit_sig_classical.c boot/hal/esp32/l0_crypto.c tools/suit-emit/emit.c
L0_TEST_CFLAGS := $(filter-out $(HOST_EXTRA_DEFS),\
                    $(subst -Iboards/$(HOST_BOARD) ,-Iboards/esp32-qemu ,$(BOOT_TEST_CFLAGS)))
$(BOOT_TEST_DIR)/test_boot_l0_esp32: test/unit/boot/test_boot_l0_esp32.c \
        boot/hal/esp32/l0_gate.c boot/boot_cose.c boot/boot_policy.c boot/boot_image.c boot/boot_platform.c \
        src/proto/crc16.c src/proto/crc16_update.c boot/verify/verify_p256_soft.c boot/measure/measure_soft.c src/crypto/sha256_small.c src/core/secure_zero.c \
        $(L0_SUIT_HOST) boot/hal/esp32/verify_digest_soft.c \
        test/mock/boot_hal_mock.c $(BOOT_TEST_DIR)/uecc.o $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(L0_TEST_CFLAGS) $(UECC_HOST_DEFS) -Iboot/hal/esp32 -Itools/suit-emit \
	   -Isrc/third_party/micro-ecc $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The same gate, seeded: linked exactly as above.
$(BOOT_TEST_DIR)/test_boot_l0_gate_mutate: test/unit/boot/test_boot_l0_gate_mutate.c \
        boot/hal/esp32/l0_gate.c boot/boot_cose.c boot/boot_policy.c boot/boot_image.c boot/boot_platform.c \
        src/proto/crc16.c src/proto/crc16_update.c boot/verify/verify_p256_soft.c boot/measure/measure_soft.c src/crypto/sha256_small.c src/core/secure_zero.c \
        $(L0_SUIT_HOST) boot/hal/esp32/verify_digest_soft.c \
        test/mock/boot_hal_mock.c $(BOOT_TEST_DIR)/uecc.o $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(L0_TEST_CFLAGS) $(UECC_HOST_DEFS) -Iboot/hal/esp32 -Itools/suit-emit \
	   -Isrc/third_party/micro-ecc $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The P4's backend, the ROM's ECDSA (boot/hal/esp32/verify_p256_rom.c), against a host ROM over micro-ecc that takes the key and signature little-endian as ESP-IDF documents (test/mock/esp_rom_ecdsa_mock.c): every Wycheproof vector, then the same gate suite as above, so the P4's link is the one tested.
ESP_ROM_HOST := boot/hal/esp32/verify_p256_rom.c test/mock/esp_rom_ecdsa_mock.c
$(BOOT_TEST_DIR)/test_boot_p256_rom: test/unit/boot/test_boot_p256_rom.c $(ESP_ROM_HOST) \
        boot/measure/measure_soft.c src/crypto/sha256_small.c src/core/secure_zero.c test/mock/boot_hal_mock.c \
        $(BOOT_TEST_DIR)/uecc.o $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(UECC_HOST_DEFS) \
	   -Isrc/third_party/micro-ecc $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The p256-soft row's digest verify, seeded: boot/hal/esp32/verify_digest_soft.c alone.
$(BOOT_TEST_DIR)/test_boot_verify_digest_soft_mutate: test/unit/boot/test_boot_verify_digest_soft_mutate.c \
        boot/hal/esp32/verify_digest_soft.c src/crypto/sha256_small.c src/core/secure_zero.c \
        $(BOOT_TEST_DIR)/uecc.o $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(UECC_HOST_DEFS) \
	   -Isrc/third_party/micro-ecc $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_l0_esp32_rom
$(BOOT_TEST_DIR)/test_boot_l0_esp32_rom: test/unit/boot/test_boot_l0_esp32.c \
        boot/hal/esp32/l0_gate.c boot/boot_cose.c boot/boot_policy.c boot/boot_image.c boot/boot_platform.c \
        src/proto/crc16.c src/proto/crc16_update.c $(ESP_ROM_HOST) boot/measure/measure_soft.c src/crypto/sha256_small.c src/core/secure_zero.c \
        $(L0_SUIT_HOST) test/mock/boot_hal_mock.c $(BOOT_TEST_DIR)/uecc.o $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(L0_TEST_CFLAGS) $(UECC_HOST_DEFS) -Iboot/hal/esp32 -Itools/suit-emit \
	   -Isrc/third_party/micro-ecc $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The ESP32 boot HAL's aligned read windows: the arithmetic boot_hal_esp32.c reads every piece through, because bootloader_flash_read refuses an unaligned source, length or destination.
$(BOOT_TEST_DIR)/test_boot_flash_span: test/unit/boot/test_boot_flash_span.c \
        boot/hal/esp32/flash_span.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Iboot/hal/esp32 $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The ESP32 layer 0's software rollback floor, boot/hal/esp32/l0_floor.c, built with the fuse flag TFW_L0_FUSE_FLOOR off (the default) and on.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_l0_floor
$(BOOT_TEST_DIR)/test_boot_l0_floor: test/unit/boot/test_boot_l0_floor.c \
        boot/hal/esp32/l0_floor.c boot/hal/esp32/l0_floor_store.c boot/boot_image.c boot/boot_platform.c src/proto/crc16.c src/proto/crc16_update.c test/mock/boot_hal_mock.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Iboot/hal/esp32 $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_l0_floor_fuse
$(BOOT_TEST_DIR)/test_boot_l0_floor_fuse: test/unit/boot/test_boot_l0_floor.c \
        boot/hal/esp32/l0_floor.c boot/hal/esp32/l0_floor_store.c boot/boot_image.c boot/boot_platform.c src/proto/crc16.c src/proto/crc16_update.c test/mock/boot_hal_mock.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Iboot/hal/esp32 -DTFW_L0_FUSE_FLOOR=1 $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# Tfw-boot's STM32H5 flash driver, boot/hal/cortex-m/stm32h5/h5_flash.c, on a flash interface and a flash of the test's own: the test is the hardware, acting at the wait the part's boot_flash.c polls, so boot_flash.c is not here (test_boot_h5_flash_entry, below, has it).
$(BOOT_TEST_DIR)/test_boot_stm32h5_flash: test/unit/boot/test_boot_stm32h5_flash.c \
        boot/hal/cortex-m/stm32h5/h5_flash.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Isrc/hal/cortex-m $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)
# The STM32H5 SoC bring-up both images link, src/hal/cortex-m/stm32h5/hal_soc.c and hal_clock.c, over a register model under the stm32h573i-dk profile: the clock raise's wait states before the divider, the watchdog's keys.
BOOT_TEST_STM32H5_CFLAGS = $(subst -Iboards/$(HOST_BOARD),-Iboards/stm32h573i-dk,\
                             $(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS)))
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_h5_hal_soc
$(BOOT_TEST_DIR)/test_h5_hal_soc: src/hal/cortex-m/stm32h5/test/test_h5_hal_soc.c \
        src/hal/cortex-m/stm32h5/hal_soc.c src/hal/cortex-m/stm32h5/hal_clock.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_STM32H5_CFLAGS) -I$(CM_BOOT_TEST_DIR) -Isrc/hal/cortex-m/stm32h5 \
	   -Isrc/hal/cortex-m $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)
# The same early hook in the image TF-M boots (TFM_NS=1), with hal_clock_tfm.c in hal_clock.c's place: the clock, the voltage range and the wait states BL2 set are left alone.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_h5_hal_clock_tfm
$(BOOT_TEST_DIR)/test_h5_hal_clock_tfm: src/hal/cortex-m/stm32h5/test/test_h5_hal_clock_tfm.c \
        src/hal/cortex-m/stm32h5/hal_soc.c src/hal/cortex-m/stm32h5/hal_clock_tfm.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_STM32H5_CFLAGS) $(STM32H5_TFM_DEFS) -I$(CM_BOOT_TEST_DIR) \
	   -Isrc/hal/cortex-m/stm32h5 -Isrc/hal/cortex-m $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)
# The RP2350's sector read-modify-write (row rp2350): the arithmetic every tfw-boot flash write goes through, over a RAM flash the test supplies in place of rp_flash_rom.c's boot ROM calls.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_rp2350_flash
$(BOOT_TEST_DIR)/test_boot_rp2350_flash: boot/hal/cortex-m/rp2350/test/test_boot_rp2350_flash.c \
        boot/hal/cortex-m/rp2350/rp_flash.c boot/hal/cortex-m/rp2350/boot_flash.c \
        src/core/secure_zero.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_RP2350_CFLAGS) -Iboot/hal/cortex-m/rp2350 $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)
# The MCXN947's flash writes (row mcxn947), boot/hal/cortex-m/mcxn94x/mcxn_flash.c, over a model of the boot ROM's flash driver in place of the ROM's: the test is the driver, so boot_flash.c, which finds the ROM's, is not here: mk/host.mk's test_mcxn_boot_flash has it.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_mcxn_flash $(BOOT_TEST_DIR)/test_mcxn_uart
$(BOOT_TEST_DIR)/test_mcxn_flash: boot/hal/cortex-m/mcxn94x/test/test_mcxn_flash.c \
        boot/hal/cortex-m/mcxn94x/mcxn_flash.c src/core/secure_zero.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Iboot/hal/cortex-m/mcxn94x $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)
# Its polled LPUART, boot/hal/cortex-m/mcxn94x/mcxn_uart.c, over a register model of the LP_FLEXCOMM unit; boot_uart.c, which hands it LP_FLEXCOMM4 and sets the clock and the pins, is test_mcxn_boot_uart below.
$(BOOT_TEST_DIR)/test_mcxn_uart: boot/hal/cortex-m/mcxn94x/test/test_mcxn_uart.c \
        boot/hal/cortex-m/mcxn94x/mcxn_uart.c src/hal/cortex-m/mcxn94x/lpuart_baud.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Iboot/hal/cortex-m/mcxn94x -Isrc/hal/cortex-m $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)
# boot_uart.c itself under the FRDM-MCXN947's profile, which names the link's port and pins: the stand-in cm_regs.h in boot/hal/cortex-m/test/ comes ahead of the real one, so every SYSCON and PORT access lands in the test's register model, and the test stands in for mcxn_uart.c.
BOOT_TEST_MCXN_CFLAGS = $(subst -Iboards/$(HOST_BOARD),-Iboards/frdm-mcxn947,\
                          $(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS)))
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_mcxn_boot_uart
$(BOOT_TEST_DIR)/test_mcxn_boot_uart: boot/hal/cortex-m/mcxn94x/test/test_mcxn_boot_uart.c \
        boot/hal/cortex-m/mcxn94x/boot_uart.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_MCXN_CFLAGS) -I$(CM_BOOT_TEST_DIR) -Iboot/hal/cortex-m/mcxn94x \
	  -Isrc/hal/cortex-m $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)
# The enclave tier's DICE layer 0 (#426 slice 5), boot_els.c on the shared ELS driver over slice 3's register model: test/model's cm_regs.h sends every ELS and clock access to the test.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_mcxn_els_boot
$(BOOT_TEST_DIR)/test_mcxn_els_boot: boot/hal/cortex-m/mcxn94x/test/test_mcxn_els_boot.c \
        boot/hal/cortex-m/mcxn94x/boot_els.c src/hal/cortex-m/mcxn94x/els.c \
        src/core/secure_zero.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_MCXN_CFLAGS) -Itest/model/cortex-m/mcxn94x -Isrc/hal/cortex-m/mcxn94x \
	  -Iboot/hal/cortex-m/mcxn94x -Isrc/hal/cortex-m -DTFW_ELS_WAIT_POLLS=64u \
	  $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The Pico 2 W's flash map by literal, under its own profile: the regions tfw-boot writes, and the 4 MiB flash they must fit (pico-sdk's pico2_w.h).
BOOT_TEST_RP2350_CFLAGS = $(subst -Iboards/$(HOST_BOARD),-Iboards/rp2350-pico2w,\
                            $(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS)))
$(BOOT_TEST_DIR)/test_boot_rp2350_map: test/unit/boot/test_boot_rp2350_map.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_RP2350_CFLAGS) -Iboot/hal/cortex-m/rp2350 $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# Tfw-boot's RP2350 UART over a register model.
RP2350_BOOT_TEST_DIR := boot/hal/cortex-m/rp2350/test
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_rp2350_uart
$(BOOT_TEST_DIR)/test_boot_rp2350_uart: $(RP2350_BOOT_TEST_DIR)/test_boot_rp2350_uart.c \
        boot/hal/cortex-m/rp2350/boot_uart.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_RP2350_CFLAGS) -I$(CM_BOOT_TEST_DIR) -Isrc/hal/cortex-m $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)
# Its sector erase and program through the boot ROM, the same way: rp_flash_rom.c whole, over the test's ROM table model in place of rp_rom_lookup.c and its interrupt mask in place of cm_regs.h's.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_rp2350_rom
$(BOOT_TEST_DIR)/test_boot_rp2350_rom: $(RP2350_BOOT_TEST_DIR)/test_boot_rp2350_rom.c \
        boot/hal/cortex-m/rp2350/rp_flash_rom.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_RP2350_CFLAGS) -I$(CM_BOOT_TEST_DIR) -Iboot/hal/cortex-m/rp2350 $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)
# The SoC half both images link, src/hal/cortex-m/rp2350/hal_soc.c: the clock bring-up, the watchdog and the reset cause over the same register model.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_rp2350_hal_soc
$(BOOT_TEST_DIR)/test_rp2350_hal_soc: $(RP2350_BOOT_TEST_DIR)/test_rp2350_hal_soc.c \
        src/hal/cortex-m/rp2350/hal_soc.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_RP2350_CFLAGS) -I$(CM_BOOT_TEST_DIR) -Isrc/hal/cortex-m \
	  -Isrc/hal/cortex-m/rp2350 $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)
# The OTP's constants, rp_otp_calc.h, over the model of the block every OTP suite of this part links, test/model/cortex-m/rp2350/otp_model.c. That directory has a cm_regs.h of its own, so it comes after $(CM_BOOT_TEST_DIR).
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_rp2350_otp_calc
$(BOOT_TEST_DIR)/test_boot_rp2350_otp_calc: $(RP2350_BOOT_TEST_DIR)/test_boot_rp2350_otp_calc.c \
        test/model/cortex-m/rp2350/otp_model.c test/model/cortex-m/rp2350/otp_model.h \
        boot/hal/cortex-m/rp2350/rp_otp_calc.h src/hal/cortex-m/rp2350/soc_regs.h \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_RP2350_CFLAGS) -I$(CM_BOOT_TEST_DIR) -Iboot/hal/cortex-m/rp2350 \
	  -Itest/model/cortex-m/rp2350 -Isrc/hal/cortex-m/rp2350 -Isrc/hal/cortex-m \
	  $(EXTRA_CFLAGS) -o $@ $(filter-out %.h,$^) $(EXTRA_LDFLAGS)
# Layer 0 over the same model: the read and the lock of the UDS page, rp_otp.c and boot_otp.c. The ROM's lookup is wrapped so the test can take otp_access away.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_rp2350_otp
$(BOOT_TEST_DIR)/test_boot_rp2350_otp: $(RP2350_BOOT_TEST_DIR)/test_boot_rp2350_otp.c \
        boot/hal/cortex-m/rp2350/rp_otp.c boot/hal/cortex-m/rp2350/boot_otp.c \
        boot/hal/cortex-m/rp2350/rp_otp.h boot/hal/cortex-m/rp2350/rp_otp_calc.h \
        test/model/cortex-m/rp2350/otp_model.c test/model/cortex-m/rp2350/otp_model.h \
        src/hal/cortex-m/rp2350/soc_regs.h src/crypto/sha256_small.c test/mock/cdi_residue.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_RP2350_CFLAGS) -I$(CM_BOOT_TEST_DIR) -Iboot/hal/cortex-m/rp2350 \
	  -Itest/model/cortex-m/rp2350 -Isrc/hal/cortex-m/rp2350 -Isrc/hal/cortex-m \
	  $(EXTRA_CFLAGS) -o $@ $(filter-out %.h,$^) -Wl,--wrap=tfw_rp_rom_func $(EXTRA_LDFLAGS)
# The write of that page, rp_otp_prov.c, and the generator it draws from, rp_trng.c, read back with the two files above.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_rp2350_otp_prov
$(BOOT_TEST_DIR)/test_boot_rp2350_otp_prov: $(RP2350_BOOT_TEST_DIR)/test_boot_rp2350_otp_prov.c \
        boot/hal/cortex-m/rp2350/rp_otp_prov.c boot/hal/cortex-m/rp2350/rp_trng.c \
        boot/hal/cortex-m/rp2350/rp_otp.c boot/hal/cortex-m/rp2350/boot_otp.c \
        boot/hal/cortex-m/rp2350/rp_otp_prov.h boot/hal/cortex-m/rp2350/rp_trng.h \
        boot/hal/cortex-m/rp2350/rp_otp.h boot/hal/cortex-m/rp2350/rp_otp_calc.h \
        test/model/cortex-m/rp2350/otp_model.c test/model/cortex-m/rp2350/otp_model.h \
        test/model/cortex-m/rp2350/trng_model.h src/hal/cortex-m/rp2350/soc_regs.h \
        src/crypto/sha256_small.c test/mock/cdi_residue.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_RP2350_CFLAGS) -I$(CM_BOOT_TEST_DIR) -Iboot/hal/cortex-m/rp2350 \
	  -Itest/model/cortex-m/rp2350 -Isrc/hal/cortex-m/rp2350 -Isrc/hal/cortex-m \
	  $(EXTRA_CFLAGS) -o $@ $(filter-out %.h,$^) -Wl,--wrap=tfw_rp_rom_func $(EXTRA_LDFLAGS)

# Tfw-boot's mps2 UART the RP2350's way, under mps2-an505's profile: the stand-in cm_regs.h in boot/hal/cortex-m/test/ comes ahead of src/hal/cortex-m, so every TFW_CM_REG goes to the test's model of UART0, which sees each store.
MPS2_BOOT_TEST_DIR := boot/hal/cortex-m/mps2/test
BOOT_TEST_MPS2_AN505_CFLAGS = $(subst -Iboards/$(HOST_BOARD),-Iboards/mps2-an505,\
                                $(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS)))
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_mps2_uart
$(BOOT_TEST_DIR)/test_boot_mps2_uart: $(MPS2_BOOT_TEST_DIR)/test_boot_mps2_uart.c \
        boot/hal/cortex-m/mps2/boot_uart.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_MPS2_AN505_CFLAGS) -I$(CM_BOOT_TEST_DIR) -Isrc/hal/cortex-m $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# Tfw-boot's STM32H5 UART, the RP2350's way, under the STM32H573I-DK's profile, over the register file test_stm32h5_uart uses: test/model/cortex-m/ comes ahead of src/hal/cortex-m/ so its cm_regs.h, under -DTFW_CM_MODEL_REGFILE, sends every TFW_CM_REG to regfile_model.c.
BOOT_TEST_H5_CFLAGS = -DTFW_CM_MODEL_REGFILE -Itest/model/cortex-m -Isrc/hal/cortex-m \
                      $(subst -Iboards/$(HOST_BOARD),-Iboards/stm32h573i-dk,\
                        $(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS)))
H5_BOOT_TEST_DIR := boot/hal/cortex-m/stm32h5/test
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_h5_uart
$(BOOT_TEST_DIR)/test_boot_h5_uart: $(H5_BOOT_TEST_DIR)/test_boot_h5_uart.c \
        boot/hal/cortex-m/stm32h5/boot_uart.c test/model/cortex-m/regfile_model.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_H5_CFLAGS) $(EXTRA_CFLAGS) -Wl,--wrap=tfw_cm_model_reg -o $@ $^ $(EXTRA_LDFLAGS)
# The same UART on the NUCLEO-H563ZI's profile, whose console is USART3 (src/hal/cortex-m/stm32h5/soc_console.h).
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_h5_uart_usart3
$(BOOT_TEST_DIR)/test_boot_h5_uart_usart3: $(H5_BOOT_TEST_DIR)/test_boot_h5_uart.c \
        boot/hal/cortex-m/stm32h5/boot_uart.c test/model/cortex-m/regfile_model.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(subst -Iboards/stm32h573i-dk,-Iboards/nucleo-h563zi,$(BOOT_TEST_H5_CFLAGS)) $(EXTRA_CFLAGS) \
	  -Wl,--wrap=tfw_cm_model_reg -o $@ $^ $(EXTRA_LDFLAGS)
# Its flash entry points, boot_flash.c, which the test includes itself after pointing NSSR's offset at its poll-counting model; the driver, h5_flash.c, is the test's stand-in, so the address handed to it is what is checked.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_h5_flash_entry
$(BOOT_TEST_DIR)/test_boot_h5_flash_entry: $(H5_BOOT_TEST_DIR)/test_boot_h5_flash_entry.c \
        boot/hal/cortex-m/stm32h5/boot_flash.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_H5_CFLAGS) $(EXTRA_CFLAGS) -o $@ \
	  $(filter-out %/boot_flash.c,$^) $(EXTRA_LDFLAGS)
# Its way out, boot_hide.c, over the same register file. The test puts its own service's address in a 32-bit register word, so the suite is linked at fixed addresses, which are below 4 GiB.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_h5_hide
$(BOOT_TEST_DIR)/test_boot_h5_hide: $(H5_BOOT_TEST_DIR)/test_boot_h5_hide.c \
        boot/hal/cortex-m/stm32h5/boot_hide.c test/model/cortex-m/regfile_model.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_H5_CFLAGS) $(EXTRA_CFLAGS) -fno-pie -no-pie -o $@ $^ $(EXTRA_LDFLAGS)

# Tfw-boot's nRF54L15 UART and RRAM write, the RP2350's way, under the DK's profile, over the nRF54L register model (test/model/nrf54l_model.c): test/model/cortex-m/nrf54l/comes ahead of src/hal/cortex-m/ so its cm_regs.h sends every TFW_CM_REG to the model. The UART test includes boot_uart.c itself, to see its EasyDMA bytes; the RRAM test includes boot_rram.c itself, after naming the RRAM stores.
BOOT_TEST_NRF54L_CFLAGS = -Itest/model/cortex-m/nrf54l -Itest/model -Isrc/hal/cortex-m \
                          $(subst -Iboards/$(HOST_BOARD),-Iboards/nrf54l15-dk,\
                            $(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS)))
NRF54L_BOOT_TEST_DIR := boot/hal/cortex-m/nrf54l/test
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_nrf54l_uart
$(BOOT_TEST_DIR)/test_boot_nrf54l_uart: $(NRF54L_BOOT_TEST_DIR)/test_boot_nrf54l_uart.c \
        boot/hal/cortex-m/nrf54l/boot_uart.c src/hal/cortex-m/nrf54l/soc_tables.c \
        test/model/nrf54l_model.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_NRF54L_CFLAGS) $(EXTRA_CFLAGS) -o $@ \
	  $(filter-out %/boot_uart.c,$^) $(EXTRA_LDFLAGS)
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_nrf54l_rram
$(BOOT_TEST_DIR)/test_boot_nrf54l_rram: $(NRF54L_BOOT_TEST_DIR)/test_boot_nrf54l_rram.c \
        boot/hal/cortex-m/nrf54l/boot_rram.c src/hal/cortex-m/nrf54l/rram_write.h \
        src/hal/cortex-m/nrf54l/soc_tables.c test/model/nrf54l_model.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_NRF54L_CFLAGS) $(EXTRA_CFLAGS) -o $@ \
	  $(filter-out %/boot_rram.c %.h,$^) $(EXTRA_LDFLAGS)

# The MCXN947's early clock and WWDT0, src/hal/cortex-m/mcxn94x/hal_soc.c, which both images link, the RP2350's way under the FRDM-MCXN947's profile: the stand-in cm_regs.h in boot/hal/cortex-m/test/ comes ahead of the real one, so every SYSCON, SCG and WWDT access lands in the test's register model and the interrupt mask is the test's; the test stands in for soc_reset.c.
MCXN_SOC_TEST_CFLAGS = $(subst -Iboards/$(HOST_BOARD),-Iboards/frdm-mcxn947,\
                         $(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS)))
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_mcxn_hal_soc
$(BOOT_TEST_DIR)/test_mcxn_hal_soc: src/hal/cortex-m/mcxn94x/test/test_mcxn_hal_soc.c \
        src/hal/cortex-m/mcxn94x/hal_soc.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(MCXN_SOC_TEST_CFLAGS) -I$(CM_BOOT_TEST_DIR) -Isrc/hal/cortex-m/mcxn94x \
	  -Isrc/hal/cortex-m $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# host-test runs the register-model suites of tfw-boot's RP2350, nRF54L, mps2 and STM32H5 halves and the MCXN947's boot UART as well as boot-test does.
BOOT_SOC_HOST_TEST_BINS := $(BOOT_TEST_DIR)/test_boot_rp2350_uart $(BOOT_TEST_DIR)/test_boot_rp2350_rom \
                           $(BOOT_TEST_DIR)/test_rp2350_hal_soc $(BOOT_TEST_DIR)/test_boot_rp2350_otp_calc \
                           $(BOOT_TEST_DIR)/test_boot_rp2350_otp $(BOOT_TEST_DIR)/test_boot_rp2350_otp_prov \
                           $(BOOT_TEST_DIR)/test_boot_nrf54l_uart $(BOOT_TEST_DIR)/test_boot_nrf54l_rram \
                           $(BOOT_TEST_DIR)/test_boot_mps2_uart \
                           $(BOOT_TEST_DIR)/test_mcxn_boot_uart \
                           $(BOOT_TEST_DIR)/test_boot_h5_uart $(BOOT_TEST_DIR)/test_boot_h5_uart_usart3 \
                           $(BOOT_TEST_DIR)/test_boot_h5_flash_entry $(BOOT_TEST_DIR)/test_boot_h5_hide
.PHONY: boot-soc-host-test
boot-soc-host-test: $(BOOT_SOC_HOST_TEST_BINS) $(addsuffix .run,$(BOOT_SOC_HOST_TEST_BINS))
	@$(call test-verdict,$(BOOT_SOC_HOST_TEST_BINS))
host-test: boot-soc-host-test
# doc-cite-check --ran reads these suites' results too (mk/host.mk, #1567).
DOC_CITE_RAN_BINS += $(BOOT_SOC_HOST_TEST_BINS)

# The ESP32 boot HAL itself, boot/hal/esp32/boot_hal_esp32.c, over stand-ins for the ESP-IDF bootloader calls it makes, which live beside its test (test/unit/boot/boot_hal_esp32/).
BOOT_HAL_ESP32_HOST := boot/hal/esp32/boot_hal_esp32.c boot/hal/esp32/flash_span.c \
        boot/hal/esp32/l0_gate.c boot/boot_cose.c boot/boot_policy.c boot/boot_image.c boot/boot_platform.c \
        src/proto/crc16.c src/proto/crc16_update.c boot/verify/verify_p256_soft.c boot/verify/p256_key_slot.c \
        boot/measure/measure_soft.c src/crypto/sha256_small.c src/core/secure_zero.c $(L0_SUIT_HOST) boot/hal/esp32/verify_digest_soft.c \
        $(BOOT_TEST_DIR)/uecc.o $(HOST_DIR)/unity.o
$(BOOT_TEST_DIR)/test_boot_hal_esp32_mutate: test/unit/boot/test_boot_hal_esp32_mutate.c \
        $(BOOT_HAL_ESP32_HOST) | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(L0_TEST_CFLAGS) $(UECC_HOST_DEFS) -Itest/unit/boot/boot_hal_esp32 -Iboot/hal/esp32 \
	   -Itools/suit-emit -Isrc/third_party/micro-ecc -DCONFIG_IDF_TARGET_ESP32P4=0 \
	   $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The same over the host eFuse simulation tier (#618 slice 11, owner ruling
# 1881) with TFW_L0_FUSE_FLOOR=1: tfw_l0_fuse_floor_read and layer 0's floor
# store read the simulated secure version; no fuse on a board is burned.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_hal_esp32_fuse
$(BOOT_TEST_DIR)/test_boot_hal_esp32_fuse: test/unit/boot/test_boot_hal_esp32_mutate.c \
        $(BOOT_HAL_ESP32_HOST) boot/hal/esp32/l0_floor.c boot/hal/esp32/l0_floor_fuse.c boot/hal/esp32/l0_floor_store.c \
        test/mock/esp32/efuse_sim.c | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(L0_TEST_CFLAGS) $(UECC_HOST_DEFS) -Itest/unit/boot/boot_hal_esp32 -Iboot/hal/esp32 \
	   -Itools/suit-emit -Isrc/third_party/micro-ecc -Itest/mock/esp32 -DCONFIG_IDF_TARGET_ESP32P4=1 \
	   -DTFW_L0_FUSE_FLOOR=1 $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_hal_esp32_mutate_p4
$(BOOT_TEST_DIR)/test_boot_hal_esp32_mutate_p4: test/unit/boot/test_boot_hal_esp32_mutate.c \
        $(BOOT_HAL_ESP32_HOST) | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(L0_TEST_CFLAGS) $(UECC_HOST_DEFS) -Itest/unit/boot/boot_hal_esp32 -Iboot/hal/esp32 \
	   -Itools/suit-emit -Isrc/third_party/micro-ecc -DCONFIG_IDF_TARGET_ESP32P4=1 \
	   $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)


# The ESP32 layer 0's hash, boot/hal/esp32/measure_esp32.c, over the bootloader SHA as the C3 and the P4 build it and, with CONFIG_IDF_TARGET_ESP32, over the ROM SHA as the classic ESP32 does; test/mock/esp_sha_mock.c holds each call to its silicon's contract.
ESP_SHA_HOST := boot/hal/esp32/measure_esp32.c test/mock/esp_sha_mock.c src/crypto/sha256_small.c src/core/secure_zero.c
$(BOOT_TEST_DIR)/test_boot_measure_esp32: test/unit/boot/test_boot_measure_esp32.c $(ESP_SHA_HOST) \
        test/mock/boot_hal_mock.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Itest/mock/esp32 -DCONFIG_IDF_TARGET_ESP32=0 \
	   $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_measure_esp32_classic
$(BOOT_TEST_DIR)/test_boot_measure_esp32_classic: test/unit/boot/test_boot_measure_esp32.c $(ESP_SHA_HOST) \
        test/mock/boot_hal_mock.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Itest/mock/esp32 -DCONFIG_IDF_TARGET_ESP32=1 \
	   $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_l0_esp32_sha
$(BOOT_TEST_DIR)/test_boot_l0_esp32_sha: test/unit/boot/test_boot_l0_esp32.c \
        boot/hal/esp32/l0_gate.c boot/boot_cose.c boot/boot_policy.c boot/boot_image.c boot/boot_platform.c \
        src/proto/crc16.c src/proto/crc16_update.c boot/verify/verify_p256_soft.c $(ESP_SHA_HOST) \
        $(L0_SUIT_HOST) boot/hal/esp32/verify_digest_soft.c \
        test/mock/boot_hal_mock.c $(BOOT_TEST_DIR)/uecc.o $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(L0_TEST_CFLAGS) $(UECC_HOST_DEFS) -Iboot/hal/esp32 -Itools/suit-emit \
	   -Itest/mock/esp32 -DCONFIG_IDF_TARGET_ESP32=0 \
	   -Isrc/third_party/micro-ecc $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# l0_crypto.c alone: over measure_soft.c's hash, then over measure_esp32.c's, the hash the C3 and the P4 link.
$(BOOT_TEST_DIR)/test_boot_l0_crypto_mutate: test/unit/boot/test_boot_l0_crypto_mutate.c \
        boot/hal/esp32/l0_crypto.c boot/measure/measure_soft.c src/crypto/sha256_small.c src/core/secure_zero.c \
        test/mock/boot_hal_mock.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_l0_crypto_mutate_sha
$(BOOT_TEST_DIR)/test_boot_l0_crypto_mutate_sha: test/unit/boot/test_boot_l0_crypto_mutate.c \
        boot/hal/esp32/l0_crypto.c $(ESP_SHA_HOST) test/mock/boot_hal_mock.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Itest/mock/esp32 -DCONFIG_IDF_TARGET_ESP32=0 \
	   $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# boot_ota_store_avr.c alone: register-level over test/mock/avr_regs's <avr/io.h>, under the host board's pins, then under the 2560's.
$(BOOT_TEST_DIR)/test_boot_ota_store_avr_mutate: test/unit/boot/test_boot_ota_store_avr_mutate.c \
        boot/hal/avr/boot_ota_store_avr.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Itest/mock/avr_regs $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_ota_store_avr_mutate_2560
$(BOOT_TEST_DIR)/test_boot_ota_store_avr_mutate_2560: test/unit/boot/test_boot_ota_store_avr_mutate.c \
        boot/hal/avr/boot_ota_store_avr.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) -Itest/mock/avr_regs $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# recovery_halt.c with the no-op session of its row: cli and power-down over test/mock/avr_regs.
$(BOOT_TEST_DIR)/test_boot_recovery_halt_avr_mutate: test/unit/boot/test_boot_recovery_halt_avr_mutate.c \
        boot/hal/avr/recovery_halt.c boot/recovery/session_none.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Itest/mock/avr_regs $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# boot/hal/cortex-m/recovery_halt.c with the no-op session of its row and the framer it sends its EVENT through, under the MPS2 AN505's profile.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_cm_recovery_halt
$(BOOT_TEST_DIR)/test_boot_cm_recovery_halt: boot/hal/cortex-m/test/test_boot_cm_recovery_halt.c \
        boot/hal/cortex-m/recovery_halt.c boot/recovery/session_none.c src/proto/frame.c src/proto/crc16.c src/proto/crc16_update.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) -Iboot -Itest/model/cortex-m -Itest/model -Isrc/hal/cortex-m -Isrc/proto \
	   $(subst -Iboards/$(HOST_BOARD),-Iboards/mps2-an505,$(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS))) \
	   $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# boot_hal_avr.c alone: the part's FLASHEND, SPM_PAGESIZE and, on the 2560, EIND come from -D, as avr-libc brings them from the part's header.
BOOT_HAL_AVR_TEST_CFLAGS = -Itest/mock/avr_regs -Isrc/hal/avr -Wno-int-to-pointer-cast
$(BOOT_TEST_DIR)/test_boot_hal_avr_mutate: test/unit/boot/test_boot_hal_avr_mutate.c \
        boot/hal/avr/boot_hal_avr.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(BOOT_HAL_AVR_TEST_CFLAGS) -DFLASHEND=0x7FFFul -DSPM_PAGESIZE=128 \
	   $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_hal_avr_mutate_2560
$(BOOT_TEST_DIR)/test_boot_hal_avr_mutate_2560: test/unit/boot/test_boot_hal_avr_mutate.c \
        boot/hal/avr/boot_hal_avr.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) $(BOOT_HAL_AVR_TEST_CFLAGS) -DFLASHEND=0x3FFFFul -DSPM_PAGESIZE=256 \
	   '-DEIND=(*tfw_avr_reg(TFW_AVR_EIND))' $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# boot_hal_cortex-m.c alone, under the MPS2 AN505's profile, over boot/hal/cortex-m/test/'s stubs for the SoC's flash write, the factory copy and the early latch.
CM_BOOT_TEST_DIR := boot/hal/cortex-m/test
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_hal_cortex-m
$(BOOT_TEST_DIR)/test_boot_hal_cortex-m: $(CM_BOOT_TEST_DIR)/test_boot_hal_cortex-m.c \
        $(CM_BOOT_TEST_DIR)/boot_hal_cortex-m_stubs.c boot/hal/cortex-m/boot_hal_cortex-m.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) -Iboot/hal/cortex-m -Itest/model/cortex-m -Isrc/hal/cortex-m \
	   $(subst -Iboards/$(HOST_BOARD),-Iboards/mps2-an505,$(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS))) \
	   $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The two DICE layer 0 tiers (BOOT_TIER_SRCS above). test_boot_cdi_soft links cdi_soft.c as built, its UDS slot the erased placeholder.
CDI_SOFT_TEST_UDS := cdi_soft.c TEST UDS, not a key!!

$(BOOT_TEST_DIR)/cdi_soft_uds.o: boot/tier/cdi_soft.c | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -fdata-sections -c -o $@ $<
	@printf '%s' '$(CDI_SOFT_TEST_UDS)' > $@.uds
	@objcopy --update-section .rodata.uds_slot=$@.uds $@

$(BOOT_TEST_DIR)/test_boot_cdi_soft: test/unit/boot/test_boot_cdi_soft.c \
        boot/tier/cdi_soft.c src/crypto/sha256_small.c src/core/secure_zero.c test/mock/boot_hal_mock.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

$(BOOT_TEST_DIR)/test_boot_cdi_soft_uds: test/unit/boot/test_boot_cdi_soft_uds.c \
        $(BOOT_TEST_DIR)/cdi_soft_uds.o src/crypto/sha256_small.c src/core/secure_zero.c test/mock/boot_hal_mock.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# Test_boot_cdi_soft_uds's link with uds_slot made global, so the mutation test can flip the patched slot's bits in place.
$(BOOT_TEST_DIR)/cdi_soft_mut.o: $(BOOT_TEST_DIR)/cdi_soft_uds.o
	@objcopy --globalize-symbol=uds_slot $< $@

$(BOOT_TEST_DIR)/test_boot_cdi_soft_mutate: test/unit/boot/test_boot_cdi_soft_mutate.c \
        $(BOOT_TEST_DIR)/cdi_soft_mut.o src/crypto/sha256_small.c src/core/secure_zero.c test/mock/boot_hal_mock.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

$(BOOT_TEST_DIR)/test_boot_cdi_atecc: test/unit/boot/test_boot_cdi_atecc.c \
        boot/tier/cdi_atecc.c src/crypto/atecc608a/atecc.c src/crypto/sha256.c \
        src/core/secure_zero.c src/proto/crc16.c src/proto/crc16_update.c \
        $(ELEMENT_MODEL) test/mock/boot_hal_mock.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_INC) \
	   -o $@ $^ $(EXTRA_LDFLAGS)

# The element tier's mutation tests: the test file is the driver's wake, exec and sleep and the I2C init, so the driver and the model stay out.
$(BOOT_TEST_DIR)/test_boot_cdi_atecc_mutate: test/unit/boot/test_boot_cdi_atecc_mutate.c \
        boot/tier/cdi_atecc.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -Isrc/crypto/atecc608a \
	   -o $@ $^ $(EXTRA_LDFLAGS)

# The ESP32 layer 0's own unit, boot_l0.c, driven through call_start_cpu0.
$(BOOT_TEST_DIR)/test_boot_l0_esp32_mutate: test/unit/boot/test_boot_l0_esp32_mutate.c \
        boot/hal/esp32/boot_l0.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) -Itest/unit/boot/boot_l0_esp32 $(L0_TEST_CFLAGS) -Iboot/hal/esp32 $(EXTRA_CFLAGS) \
	   -o $@ $^ $(EXTRA_LDFLAGS)

# HW Req 6.4: no copy of the CDI left once a tier has handed it over.
$(BOOT_TEST_DIR)/test_boot_cdi_soft_clear: test/unit/boot/test_boot_cdi_soft_clear.c \
        $(BOOT_TEST_DIR)/cdi_soft_uds.o src/crypto/sha256_small.c test/mock/cdi_residue.c \
        test/mock/boot_hal_mock.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

$(BOOT_TEST_DIR)/test_boot_cdi_atecc_clear: test/unit/boot/test_boot_cdi_atecc_clear.c \
        boot/tier/cdi_atecc.c src/crypto/atecc608a/atecc.c src/crypto/sha256_small.c \
        test/mock/cdi_residue.c src/proto/crc16.c src/proto/crc16_update.c \
        $(ELEMENT_MODEL) test/mock/boot_hal_mock.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_INC) \
	   -o $@ $^ $(EXTRA_LDFLAGS)

# The hand-over itself: boot_main.c as built, its main renamed so Unity's is the program's, over the soft tier with the patched slot and the boot's hash in place of the application's.
$(BOOT_TEST_DIR)/boot_main_ho.o: boot/boot_main.c | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Iboot/hal/avr $(EXTRA_CFLAGS) -c -o $@ $<
	@objcopy --redefine-sym main=tfw_boot_main_not_linked $@

# Both hand-over tests wrap the derive so they read the stack the moment it returns: the calls the hand-over makes after it, at the same depth, overwrite its frame, and a scan after the jump finds the UDS's copy gone whether or not the derive cleared it.
DERIVE_WRAP := -Wl,--wrap=tfw_boot_cdi_derive

$(BOOT_TEST_DIR)/test_boot_hand_over_clear: test/unit/boot/test_boot_hand_over_clear.c \
        $(BOOT_TEST_DIR)/boot_main_ho.o $(BOOT_TEST_DIR)/cdi_soft_uds.o \
        src/crypto/sha256_small.c test/mock/cdi_residue.c \
        boot/recovery/recovery_ota.c boot/boot_store.c boot/boot_swap_none.c \
        boot/boot_stage_none.c src/proto/frame.c \
        $(filter-out src/crypto/sha256.c,$(BOOT_LOGIC_SRCS)) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Iboot/hal/host $(EXTRA_CFLAGS) -o $@ $^ -Wl,-z,now $(DERIVE_WRAP) $(EXTRA_LDFLAGS)

# The same hand-over on an unprovisioned device: cdi_soft.c as it ships, its UDS slot erased.
$(BOOT_TEST_DIR)/test_boot_hand_over_erased: test/unit/boot/test_boot_hand_over_erased.c \
        $(BOOT_TEST_DIR)/boot_main_ho.o boot/tier/cdi_soft.c \
        src/crypto/sha256_small.c test/mock/cdi_residue.c \
        boot/recovery/recovery_ota.c boot/boot_store.c boot/boot_swap_none.c \
        boot/boot_stage_none.c src/proto/frame.c \
        $(filter-out src/crypto/sha256.c,$(BOOT_LOGIC_SRCS)) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Iboot/hal/host $(EXTRA_CFLAGS) -o $@ $^ -Wl,-z,now $(DERIVE_WRAP) $(EXTRA_LDFLAGS)

# The session loop with tfw_boot_evaluate and tfw_boot_hand_over supplied by the test, so boot_policy.c and the signature backend stay out of this link.
$(BOOT_TEST_DIR)/test_boot_recovery_session: test/unit/boot/test_boot_recovery_session.c \
        boot/recovery/recovery_ota.c boot/boot_store.c boot/boot_swap_none.c src/proto/frame.c \
        $(BOOT_LOGIC_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Iboot/hal/host $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The faults the session suite let through, planted in recovery_ota.c: linked exactly as above.
$(BOOT_TEST_DIR)/test_boot_recovery_ota_mutate: test/unit/boot/test_boot_recovery_ota_mutate.c \
        boot/recovery/recovery_ota.c boot/boot_store.c boot/boot_swap_none.c src/proto/frame.c \
        $(BOOT_LOGIC_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Iboot/hal/host $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The settle against the floor's authority: the real boot_store.c over the mock EEPROM, with the element's counter supplied by the test.
$(BOOT_TEST_DIR)/test_boot_settle: test/unit/boot/test_boot_settle.c \
        boot/boot_store.c $(BOOT_LOGIC_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The same link under a block and a request rewritten at random.
$(BOOT_TEST_DIR)/test_boot_state_mutate: test/unit/boot/test_boot_state_mutate.c \
        boot/boot_store.c $(BOOT_LOGIC_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# Boot_store.c's settle under a refused block write, a part-way counter and seeded floors: the same link again.
$(BOOT_TEST_DIR)/test_boot_store_mutate: test/unit/boot/test_boot_store_mutate.c \
        boot/boot_store.c $(BOOT_LOGIC_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The external store's read, check and copy, against the software nor part on the mock's store bus.
BOOT_STAGE_TEST_SRCS := test/unit/boot/test_boot_stage.c boot/boot_stage.c boot/boot_cose.c \
                        test/model/spi_nor_model.c test/mock/boot_verify_mock.c $(BOOT_LOGIC_SRCS)

# The golden boot-record dumps (docs/public-surface-stability/) the store and request
# suites read.
$(BOOT_TEST_DIR)/test_boot_stage $(BOOT_TEST_DIR)/test_boot_stage_2560 $(BOOT_TEST_DIR)/test_boot_request \
$(BOOT_TEST_DIR)/test_boot_swap: \
    BOOT_TEST_CFLAGS += -DBOOT_RECORDS_GOLDEN_DIR='"$(CURDIR)/test/data/boot-records"'
$(BOOT_TEST_DIR)/test_boot_l0_esp32 $(BOOT_TEST_DIR)/test_boot_l0_esp32_rom $(BOOT_TEST_DIR)/test_boot_l0_esp32_sha: \
    L0_TEST_CFLAGS += -DBOOT_RECORDS_GOLDEN_DIR='"$(CURDIR)/test/data/boot-records"'
# The recorded platform blocks of past releases (docs/public-surface-stability/engineering.md).
$(BOOT_TEST_DIR)/test_boot_platform: \
    BOOT_TEST_CFLAGS += -DEEPROM_GOLDEN_DIR='"$(CURDIR)/test/data/eeprom"'

$(BOOT_TEST_DIR)/test_boot_stage: $(BOOT_STAGE_TEST_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# Again under the 2560's profile, where STAGE (64 KB) is smaller than the application region and the trailer that ends the staged stream is copied to the region's end, far past it.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_stage_2560
BOOT_TEST_2560_CFLAGS = $(subst -Iboards/$(HOST_BOARD),-Iboards/atmega2560,\
                          $(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS)))

$(BOOT_TEST_DIR)/test_boot_stage_2560: $(BOOT_STAGE_TEST_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The geometry suite under the 2560's profile, the pattern rule's link: its boot section, and the write end the A/B secondary sets, are that profile's.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_geometry_2560
$(BOOT_TEST_DIR)/test_boot_geometry_2560: test/unit/boot/test_boot_geometry.c $(BOOT_LOGIC_SRCS) \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The unprovisioned hand-over under the 2560's profile, the soft row's: the link above, with boot_main.c compiled against that profile too.
$(BOOT_TEST_DIR)/boot_main_ho_2560.o: boot/boot_main.c | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) -Iboot/hal/avr $(EXTRA_CFLAGS) -c -o $@ $<
	@objcopy --redefine-sym main=tfw_boot_main_not_linked $@

BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_hand_over_erased_2560
$(BOOT_TEST_DIR)/test_boot_hand_over_erased_2560: test/unit/boot/test_boot_hand_over_erased.c \
        $(BOOT_TEST_DIR)/boot_main_ho_2560.o boot/tier/cdi_soft.c \
        src/crypto/sha256_small.c test/mock/cdi_residue.c \
        boot/recovery/recovery_ota.c boot/boot_store.c boot/boot_swap_none.c \
        boot/boot_stage_none.c src/proto/frame.c \
        $(filter-out src/crypto/sha256.c,$(BOOT_LOGIC_SRCS)) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) -Iboot/hal/host $(EXTRA_CFLAGS) -o $@ $^ -Wl,-z,now $(DERIVE_WRAP) $(EXTRA_LDFLAGS)

# And under the 32U4's, the third tfw-boot row in BOOT_SUPPORTED.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_geometry_32u4
BOOT_TEST_32U4_CFLAGS = $(subst -Iboards/$(HOST_BOARD),-Iboards/atmega32u4,\
                          $(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS)))

$(BOOT_TEST_DIR)/test_boot_geometry_32u4: test/unit/boot/test_boot_geometry.c $(BOOT_LOGIC_SRCS) \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_32U4_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The MPS2 A/B slot geometry, boot/hal/cortex-m/boot_slots.h, under each MPS2 profile with TFW_CM_AB as its A/B rows build.
BOOT_TEST_MPS2_BINS := $(BOOT_TEST_DIR)/test_boot_slots_mps2-an505 $(BOOT_TEST_DIR)/test_boot_slots_mps2-an500
BOOT_TEST_BINS := $(filter-out $(BOOT_TEST_DIR)/test_boot_slots_mps2,$(BOOT_TEST_BINS)) $(BOOT_TEST_MPS2_BINS)
BOOT_TEST_MPS2_CFLAGS = -Iboot/hal/cortex-m $(subst -Iboards/$(HOST_BOARD),-Iboards/$(1),\
                          $(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS))) -DTFW_CM_AB=1

# A static pattern, so the binaries' .run targets are not taken for a board.
$(BOOT_TEST_MPS2_BINS): $(BOOT_TEST_DIR)/test_boot_slots_mps2-%: test/unit/boot/test_boot_slots_mps2.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(call BOOT_TEST_MPS2_CFLAGS,mps2-$*) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The factory copy of the A/B rows, on host memory mapped at mps2-an505's addresses; tfw_cm_dsb comes through the stand-in cm_regs.h beside the test.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_cm_boot_factory
# host-test runs it too, through boot-soc-host-test: the rule above expanded its prerequisites when it was read, so the binary joins them here; the verdict reads BOOT_SOC_HOST_TEST_BINS when it runs and so checks its exit status.
BOOT_SOC_HOST_TEST_BINS += $(BOOT_TEST_DIR)/test_cm_boot_factory
boot-soc-host-test: $(BOOT_TEST_DIR)/test_cm_boot_factory $(BOOT_TEST_DIR)/test_cm_boot_factory.run
$(BOOT_TEST_DIR)/test_cm_boot_factory: boot/hal/cortex-m/test/test_cm_boot_factory.c \
        boot/hal/cortex-m/boot_factory.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) -I$(CM_BOOT_TEST_DIR) $(call BOOT_TEST_MPS2_CFLAGS,mps2-an505) $(EXTRA_CFLAGS) \
	   -o $@ $^ $(EXTRA_LDFLAGS)

# The SoC file both MPS2 images link, src/hal/cortex-m/mps2/hal_soc.c, the RP2350 UART's way: the stand-in cm_regs.h in boot/hal/cortex-m/test/ comes ahead of src/hal/cortex-m, so every TFW_CM_REG lands in the test's access log.
MPS2_SOC_TEST_DIR := src/hal/cortex-m/mps2/test
BOOT_TEST_MPS2_SOC_BINS := $(BOOT_TEST_DIR)/test_mps2_soc_wdog-an505 $(BOOT_TEST_DIR)/test_mps2_soc_wdog-an500
BOOT_TEST_BINS += $(BOOT_TEST_MPS2_SOC_BINS)
MPS2_WDOG_BASE_an505 := 0x50081000u
MPS2_WDOG_BASE_an500 := 0x40008000u
# The real SSP and SBCon accessors ride the same binaries, their bases by literal too (shield 0's PL022 and SBCon, the FPGA I/O block).
MPS2_SPI_BASE_an505 := 0x4020A000u
MPS2_SPI_BASE_an500 := 0x40026000u
MPS2_I2C_BASE_an505 := 0x4020C000u
MPS2_I2C_BASE_an500 := 0x40029000u
MPS2_FPGAIO_BASE_an505 := 0x40302000u
MPS2_FPGAIO_BASE_an500 := 0x40028000u
BOOT_TEST_MPS2_SOC_CFLAGS = -I$(CM_BOOT_TEST_DIR) -Isrc/hal/cortex-m/mps2 -Isrc/hal/cortex-m \
                            $(subst -Iboards/$(HOST_BOARD),-Iboards/mps2-$(1),\
                              $(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS))) \
                            -DTEST_WDOG_BASE=$(MPS2_WDOG_BASE_$(1)) -DTEST_SPI_BASE=$(MPS2_SPI_BASE_$(1)) \
                            -DTEST_I2C_BASE=$(MPS2_I2C_BASE_$(1)) -DTEST_FPGAIO_BASE=$(MPS2_FPGAIO_BASE_$(1))
$(BOOT_TEST_MPS2_SOC_BINS): $(BOOT_TEST_DIR)/test_mps2_soc_wdog-%: $(MPS2_SOC_TEST_DIR)/test_mps2_soc_wdog.c \
        src/hal/cortex-m/mps2/hal_soc.c src/hal/cortex-m/mps2/pl022.c src/hal/cortex-m/mps2/sbcon.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(call BOOT_TEST_MPS2_SOC_CFLAGS,$*) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The same take over a store rewritten at random: test_boot_stage's link.
$(BOOT_TEST_DIR)/test_boot_stage_mutate: test/unit/boot/test_boot_stage_mutate.c boot/boot_stage.c boot/boot_cose.c \
        test/model/spi_nor_model.c test/mock/boot_verify_mock.c $(BOOT_LOGIC_SRCS) \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The MPS2 boards' memory image store, the application's driver and tfw-boot's together over one host array: the model header is forced into every unit, so both address the array as they address the board's RAM.
$(BOOT_TEST_DIR)/test_store_mem: test/unit/boot/test_store_mem.c src/store/mem.c \
        boot/hal/cortex-m/boot_ota_store_cortex-m.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -Itest/model -Isrc/core \
	   -include test/model/store_mem_model.h -o $@ $^ $(EXTRA_LDFLAGS)

# The OTA_ACTIVATE Sig_structure against literal bytes: boot_cose.c alone, the algorithm byte the test's.
$(BOOT_TEST_DIR)/test_boot_cose_mutate: test/unit/boot/test_boot_cose_mutate.c boot/boot_cose.c \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The swap-move under the 2560's geometry (boot/hal/avr/boot_slots.h; the MPS2 boards' is pinned by test_boot_slots_mps2 and runs under QEMU in CI).
$(BOOT_TEST_DIR)/test_boot_swap: test/unit/boot/test_boot_swap.c boot/boot_swap.c \
                                 boot/recovery/recovery_ota.c src/proto/frame.c \
                                 boot/boot_stage.c boot/boot_cose.c test/model/spi_nor_model.c test/mock/boot_verify_mock.c \
                                 $(BOOT_LOGIC_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) -Iboot/hal/host $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The same link under a journal and a confirm request rewritten at random.
$(BOOT_TEST_DIR)/test_boot_swap_mutate: test/unit/boot/test_boot_swap_mutate.c boot/boot_swap.c \
                                        boot/recovery/recovery_ota.c src/proto/frame.c \
                                        boot/boot_stage.c boot/boot_cose.c test/model/spi_nor_model.c test/mock/boot_verify_mock.c \
                                        $(BOOT_LOGIC_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) -Iboot/hal/host $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

$(BOOT_TEST_DIR)/test_boot_recovery_ota_swap_mutate: test/unit/boot/test_boot_recovery_ota_swap_mutate.c boot/boot_swap.c \
                                        boot/recovery/recovery_ota.c src/proto/frame.c \
                                        boot/boot_stage.c boot/boot_cose.c test/model/spi_nor_model.c test/mock/boot_verify_mock.c \
                                        $(BOOT_LOGIC_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) -Iboot/hal/host $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The 328P's fallback: PREV copied back by the store's copy loop, under the host board's profile, which is the 328P's.
$(BOOT_TEST_DIR)/test_boot_prev: test/unit/boot/test_boot_prev.c boot/boot_prev.c \
                                 boot/boot_stage.c boot/boot_cose.c test/model/spi_nor_model.c test/mock/boot_verify_mock.c \
                                 $(BOOT_LOGIC_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The same fallback under a hostile store, seeded: linked exactly as above.
$(BOOT_TEST_DIR)/test_boot_prev_mutate: test/unit/boot/test_boot_prev_mutate.c boot/boot_prev.c \
                                        boot/boot_stage.c boot/boot_cose.c test/model/spi_nor_model.c test/mock/boot_verify_mock.c \
                                        $(BOOT_LOGIC_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The simavr harness's store select and UART, from each store board's profile: the host board's (the 328P's), then the 2560's and the 32U4's.
BOOT_HARNESS_IO_SRCS := test/unit/boot/test_boot_harness_io.c $(HOST_DIR)/unity.o
BOOT_HARNESS_IO_CFLAGS = $(BOOT_TEST_CFLAGS) -Itest/integration/simavr
BOOT_TEST_32U4_CFLAGS = $(subst -Iboards/$(HOST_BOARD),-Iboards/atmega32u4,\
                          $(filter-out $(HOST_EXTRA_DEFS),$(BOOT_TEST_CFLAGS)))

$(BOOT_TEST_DIR)/test_boot_harness_io: $(BOOT_HARNESS_IO_SRCS) | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_HARNESS_IO_CFLAGS) -DEXPECT_STORE_CS_PORT="'B'" -DEXPECT_STORE_CS_BIT=0u \
	   -DEXPECT_UART="'0'" -DEXPECT_UCSRA=0xC0u $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The p256 stage probe's per-level cycle budget covers a healthy run (host-only; the harness needs simavr).
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_p256_stages_budget
$(BOOT_TEST_DIR)/test_p256_stages_budget: test/integration/simavr/test_p256_stages_budget.c \
        test/integration/simavr/p256_stages_budget.h $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Itest/integration/simavr $(EXTRA_CFLAGS) -o $@ $(filter-out %.h,$^) $(EXTRA_LDFLAGS)

BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_harness_io_2560
$(BOOT_TEST_DIR)/test_boot_harness_io_2560: $(BOOT_HARNESS_IO_SRCS) | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) -Itest/integration/simavr \
	   -DEXPECT_STORE_CS_PORT="'H'" -DEXPECT_STORE_CS_BIT=5u \
	   -DEXPECT_UART="'0'" -DEXPECT_UCSRA=0xC0u $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_harness_io_32u4
$(BOOT_TEST_DIR)/test_boot_harness_io_32u4: $(BOOT_HARNESS_IO_SRCS) | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_32U4_CFLAGS) -Itest/integration/simavr \
	   -DEXPECT_STORE_CS_PORT="'B'" -DEXPECT_STORE_CS_BIT=4u \
	   -DEXPECT_UART="'1'" -DEXPECT_UCSRA=0xC8u $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The rows with no staging and no swap: the two stand-ins alone, under a seeded hostile block.
$(BOOT_TEST_DIR)/test_boot_none_mutate: test/unit/boot/test_boot_none_mutate.c \
                                        boot/boot_stage_none.c boot/boot_swap_none.c \
                                        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# Boot_main.c's main as tfw_boot_main_ut, against the test's own stand-ins for every unit it calls: the sequence, not the callees.
BOOT_TEST_BINS += $(BOOT_TEST_DIR)/test_boot_main_seq
$(BOOT_TEST_DIR)/test_boot_main_seq.o: boot/boot_main.c | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -Iboot/hal/avr -Dmain=tfw_boot_main_ut -c -o $@ $<

$(BOOT_TEST_DIR)/test_boot_main_seq: test/unit/boot/boot_main/test_boot_main.c \
                                     $(BOOT_TEST_DIR)/test_boot_main_seq.o \
                                     $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -Iboot/hal/avr -o $@ $^ $(EXTRA_LDFLAGS)

# Tfw-boot's own main on the host board's in-place row, renamed here so the suite's main can call it: the order of the trial's writes, the watchdog and the jump is tested in the file the device links, and nothing is added to tfw-boot for it.
$(BOOT_TEST_DIR)/test_boot_main: test/unit/boot/test_boot_main.c boot/boot_main.c \
                                 boot/boot_policy.c boot/boot_store.c \
                                 boot/boot_stage_none.c boot/boot_swap_none.c \
                                 src/core/secure_zero.c test/mock/boot_verify_mock.c \
                                 $(BOOT_LOGIC_SRCS) $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Iboot/hal/avr $(EXTRA_CFLAGS) -c -Dmain=tfw_boot_main \
	   -o $(BOOT_TEST_DIR)/boot_main_host.o boot/boot_main.c
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ \
	   $(filter-out boot/boot_main.c,$(filter %.c %.o,$^)) $(BOOT_TEST_DIR)/boot_main_host.o \
	   $(EXTRA_LDFLAGS)

$(BOOT_TEST_DIR)/%: test/unit/boot/%.c $(BOOT_LOGIC_SRCS) \
        $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

## boot-test: run the bootloader's host unit tests
boot-test: $(BOOT_TEST_BINS) $(addsuffix .run,$(BOOT_TEST_BINS))
	@$(call test-verdict,$(BOOT_TEST_BINS))

## bootloader: build tfw-boot for BOARD and enforce the boot-section budget
bootloader: $(BOOT_TARGET).hex boot-size-check
	@echo "built $(BOOT_TARGET).hex"

## boot-dir: print the directory `bootloader` builds tfw-boot in, for the flags given (used by scripts/test_build_dirs.py)
boot-dir:
	@echo $(BOOT_DIR_OUT)

## boot-integration-dir: print the directory `integration-test-boot` builds its harness in, for the flags given (used by scripts/test_build_dirs.py)
boot-integration-dir:
	@echo $(BOOT_INT_DIR)

.PHONY: boot-dir boot-integration-dir

## boot-size-check: fail when tfw-boot does not fit in the boot section
boot-size-check: $(BOOT_TARGET).elf
	@flash=$$($(ARCH_SIZE) --format=berkeley $< | awk 'NR==2{print $$1+$$2}'); \
	 ram=$$($(ARCH_SIZE)  --format=berkeley $< | awk 'NR==2{print $$2+$$3}'); \
	 printf 'tfw-boot %-10s flash %6s / %-6s   ram %5s / %-5s (%s tier, %s)\n' \
	   "$(BOARD)" "$$flash" "$(BOOT_BUDGET)" "$$ram" "$(RAM_TOTAL)" \
	   "$(BOOT_TIER)" "$(BOOT_SIG)"; \
	 if [ "$$flash" -gt "$(BOOT_BUDGET)" ]; then \
	   echo "BOOT SECTION BUDGET EXCEEDED: $$flash > $(BOOT_BUDGET) by $$((flash-$(BOOT_BUDGET))) bytes"; \
	   echo "run 'make bootloader-budget' for the per-component breakdown"; \
	   exit 1; fi

## bootloader-budget: what each part of tfw-boot costs, measured
BOOT_MEAS_DIR := $(BOOT_DIR_OUT)/measure
BOOT_CORE_SRCS := $(filter-out $(BOOT_SIG_SRCS),$(BOOT_SRCS))

bootloader-budget:
	@mkdir -p $(BOOT_MEAS_DIR)
	@echo "tfw-boot component sizes -- $(BOARD), $(BOOT_TIER) tier, $(BOOT_SIG)"
	@echo "budget: $(BOOT_BUDGET) bytes (BOOTSZ $(BOOT_SECTION) bytes, part flash $(FLASH_TOTAL), part SRAM $(RAM_TOTAL))"
	@echo
	@core=0; \
	 for src in $(BOOT_CORE_SRCS); do \
	   o=$(BOOT_MEAS_DIR)/$$(echo $$src | tr / _).o; \
	   $(ARCH_CC) $(BOOT_CFLAGS) -fno-lto -c -o $$o $$src 2>/dev/null; \
	   n=$$($(ARCH_SIZE) --format=berkeley $$o | awk 'NR==2{print $$1+$$2}'); \
	   printf '  %-52s %7s\n' "$$src" "$$n"; core=$$((core+n)); \
	 done; \
	 printf '  %-52s %7s\n' "-- core, summed before --gc-sections" "$$core"; \
	 echo; \
	 for src in $(BOOT_SIG_SRCS); do \
	   o=$(BOOT_MEAS_DIR)/$$(echo $$src | tr / _).o; \
	   $(ARCH_CC) $(if $(findstring third_party,$(src)),$(DONNA_CFLAGS),$(BOOT_CFLAGS)) -fno-lto -c -o $$o $$src 2>/dev/null || \
	     $(ARCH_CC) $(DONNA_CFLAGS) -fno-lto -c -o $$o $$src 2>/dev/null || \
	     $(ARCH_CC) $(UECC_BOOT_CFLAGS) -fno-lto -c -o $$o $$src 2>/dev/null; \
	   n=$$($(ARCH_SIZE) --format=berkeley $$o | awk 'NR==2{print $$1+$$2}'); \
	   printf '  %-52s %7s\n' "$$src" "$$n"; \
	 done
	@echo
	@$(MAKE) --no-print-directory boot-core-size
	@echo
	@echo "signature backend, linked and gc-sectioned (verify reachable only):"
	@$(ARCH_CC) $(BOOT_SIG_SU_CFLAGS) -fno-lto -fstack-usage -c \
	   -o $(BOOT_MEAS_DIR)/su.o $(BOOT_SIG_SU_SRC) 2>/dev/null; \
	 mv $(BOOT_MEAS_DIR)/su.su $(BOOT_MEAS_DIR)/sig.su 2>/dev/null || \
	   mv su.su $(BOOT_MEAS_DIR)/sig.su 2>/dev/null || \
	   mv $(basename $(notdir $(BOOT_SIG_SU_SRC))).su $(BOOT_MEAS_DIR)/sig.su 2>/dev/null || true; \
	 awk -F'\t' '$$1 ~ /$(BOOT_SIG_SU_FN)$$/ {printf "  peak stack frame  %7s bytes   (part SRAM %s)\n", $$2, "$(RAM_TOTAL)"}' \
	   $(BOOT_MEAS_DIR)/sig.su 2>/dev/null || true

## boot-core-size: tfw-boot WITHOUT a signature backend, linked and measured
boot-core-size:
	@mkdir -p $(BOOT_MEAS_DIR)
	@for src in $(BOOT_CORE_SRCS); do \
	   o=$(BOOT_MEAS_DIR)/lto_$$(echo $$src | tr / _).o; \
	   $(ARCH_CC) $(BOOT_CFLAGS) -frandom-seed=$$(basename $$src) -c -o $$o $$src; \
	 done
	@# The image's own startup and no crt, so the core is the size it ships at.
	@$(if $(ARCH_BOOT_START_SRC),$(ARCH_CC) $(ARCH_MACH_CFLAGS) -c \
	   -o $(BOOT_MEAS_DIR)/lto_start.o $(ARCH_BOOT_START_SRC))
	@# Linked at address zero, NOT at the boot section's start. The question is
	@# how many bytes the core is, and placing it at 0x7000 makes an image that
	@# is merely too big fail to link instead of reporting its size -- which is
	@# the one thing this target exists to do.
	@$(ARCH_CC) $(ARCH_LDFLAGS) $(ARCH_BOOT_START_LDFLAGS) $(BOOT_OPT_EXTRA) \
	   $(if $(ARCH_BOOT_STACK_TOP),-Wl$(BOOT_COMMA)--defsym=__stack=$(ARCH_BOOT_STACK_TOP)) \
	   -Wl,--defsym=tfw_boot_verify=0 -Wl,--defsym=tfw_boot_pubkey=0 \
	   -Wl,--defsym=tfw_boot_cose_alg=0 \
	   -o $(BOOT_MEAS_DIR)/core.elf $(BOOT_MEAS_DIR)/lto_*.o
	@flash=$$($(ARCH_SIZE) --format=berkeley $(BOOT_MEAS_DIR)/core.elf | awk 'NR==2{print $$1+$$2}'); \
	 ram=$$($(ARCH_SIZE) --format=berkeley $(BOOT_MEAS_DIR)/core.elf | awk 'NR==2{print $$2+$$3}'); \
	 printf 'tfw-boot core, linked (measure + verify seam + rollback + EEPROM + CDI + OTA + UART + framing):\n'; \
	 printf '  flash %6s / %-6s   ram %5s / %-5s\n' "$$flash" "$(BOOT_BUDGET)" "$$ram" "$(RAM_TOTAL)"; \
	 printf '  a signature backend has %s bytes of flash and %s bytes of SRAM to fit in\n' \
	   "$$(($(BOOT_BUDGET)-flash))" "$$(($(RAM_TOTAL)-ram))"

## bootloader-reproducible: two tfw-boot builds from clean copies of HEAD, diffed
bootloader-reproducible:
	@python3 scripts/repro_build.py --make "$(MAKE)" --image $(BOOT_TARGET).hex \
	   --dir /tmp/agboot-a --dir /tmp/agboot-b -- \
	   BOARD=$(BOARD) BOOT_TIER=$(BOOT_TIER) BOOT_MEASURE=$(BOOT_MEASURE) \
	   BOOT_SIG=$(BOOT_SIG) BOOT_OTA=$(BOOT_OTA) BOOT_STORE=$(BOOT_STORE) \
	   $(BOOT_TARGET).hex

## bootloader-reproducible-check: bootloader-reproducible on the 2560 soft base row
bootloader-reproducible-check:
	@$(MAKE) --no-print-directory bootloader-reproducible BOARD=atmega2560 \
	   BOOT_TIER=soft BOOT_MEASURE=soft BOOT_SIG=p256-soft BOOT_OTA=0 BOOT_STORE=0

## boot-flash: write tfw-boot to a connected board (AVR: ISP; Cortex-M: the debug probe, after board-record)
BOOT_ROW  := $(BOARD):$(BOOT_TIER):$(BOOT_MEASURE):$(BOOT_SIG):$(BOOT_OTA):$(BOOT_STORE)$(if $(AB_SUFFIX),:ab)
BOOT_FITS := $(filter $(BOARD):%,$(BOOT_SUPPORTED))
# A literal comma, which $(if) would otherwise read as its argument separator.
BOOT_COMMA := ,
# $(call BOOT_ARCH_GATE,<goal>,<variable>): stop <goal> with the reason mk/arch/$(ARCH).mk holds in <variable>, which is empty where the goal may run on this board. Only a value from a makefile counts, so a file that defines none, a command line and an environment open nothing.
BOOT_ARCH_GATE = $(if $(filter file,$(origin $(2))),$(if $(strip $($(2))),$(error $(1): REFUSED. $($(2)))),$(error $(1): REFUSED. mk/arch/$(ARCH).mk does not define $(2) (it is: $(origin $(2))), so nothing says whether $(1) may run on $(BOARD). Only that file sets it: leave it off the command line and out of the environment))
# boot-provision-uds places the soft root's UDS, so a board needs a soft-root row; asked before the row gate, so one refusal names the reason whatever BOOT_TIER is. It also needs a protection make lock-check can read, or its UDS could never be shown to be locked: the architecture file says which board has one.
ifneq ($(filter boot-provision-uds,$(MAKECMDGOALS)),)
ifeq ($(filter $(BOARD):soft:%,$(BOOT_SUPPORTED)),)
$(error boot-provision-uds: REFUSED. $(BOARD) has no soft-root row in BOOT_SUPPORTED (mk/boot.mk), so no tfw-boot of its own holds a UDS in flash$(if $(BOOT_FITS),. Its rows are: $(BOOT_FITS)). See docs/device-provisioning/user.md)
endif
$(call BOOT_ARCH_GATE,boot-provision-uds,ARCH_LOCK_OPEN_REFUSED)
endif
# Why no image of this row is built or flashed, and empty for a supported one. override, or a command line that names it would open every row. A goal make is given is refused here, while make reads its files; the two that flash a UDS ask again in BOOT_UDS_GATE.
override BOOT_ROW_REFUSED :=
# One update path per image: tfw-boot opens a session over the UART or installs what the application staged in the external store, never both.
ifeq ($(BOOT_OTA)$(BOOT_STORE),11)
override BOOT_ROW_REFUSED := BOOT_OTA=1 BOOT_STORE=1 is two update paths, and an image takes one. Choose BOOT_OTA=1 BOOT_STORE=0, OTA in tfw-boot, for an application built OTA_STAGE=0; or BOOT_OTA=0 BOOT_STORE=1, the external store, for an application built OTA_STAGE=1. See docs/ota/architecture.md, "The 2560 with OTA and the store"
else ifeq ($(filter $(BOOT_ROW),$(BOOT_SUPPORTED)),)
override BOOT_ROW_REFUSED := $(BOOT_ROW) (BOARD:BOOT_TIER:BOOT_MEASURE:BOOT_SIG:BOOT_OTA:BOOT_STORE) is not a supported configuration$(if $(BOOT_AB_OPTIONAL), (a trailing :ab is BOOT_AB=1)). $(if $(BOOT_FITS),For $(BOARD) the supported rows$(BOOT_COMMA) which fit$(BOOT_COMMA) are: $(BOOT_FITS),No tfw-boot configuration fits $(BOARD)). See BOOT_SUPPORTED in mk/boot.mk and docs/secure-boot/cli.md
endif
BOOT_GATED_GOAL := $(firstword $(filter bootloader boot-flash boot-bench boot-flash-uds boot-provision-uds,$(MAKECMDGOALS)))
ifneq ($(and $(BOOT_GATED_GOAL),$(BOOT_ROW_REFUSED)),)
$(error $(BOOT_GATED_GOAL): $(BOOT_ROW_REFUSED))
endif

## bootloader-candidate: measure a row that is not in BOOT_SUPPORTED yet
BOOT_CANDIDATE ?=
BOOT_CAND_FIELDS := $(subst :, ,$(BOOT_CANDIDATE))
BOOT_CAND_BOARD  := $(word 1,$(BOOT_CAND_FIELDS))
ifneq ($(filter bootloader-candidate,$(MAKECMDGOALS)),)
ifneq ($(words $(BOOT_CAND_FIELDS)),6)
$(error bootloader-candidate: BOOT_CANDIDATE="$(BOOT_CANDIDATE)" is not a row. Name six fields, BOARD:BOOT_TIER:BOOT_MEASURE:BOOT_SIG:BOOT_OTA:BOOT_STORE, e.g. BOOT_CANDIDATE=atmega32u4:atecc608a:atecc608a:atecc608a:0:1)
endif
ifeq ($(wildcard boards/$(BOOT_CAND_BOARD)/profile.mk),)
$(error bootloader-candidate: no such board "$(BOOT_CAND_BOARD)" -- expected boards/$(BOOT_CAND_BOARD)/profile.mk, one of: $(notdir $(wildcard boards/*)))
endif
ifneq ($(filter $(BOOT_CANDIDATE),$(BOOT_SUPPORTED)),)
$(error bootloader-candidate: $(BOOT_CANDIDATE) is already in BOOT_SUPPORTED; make bootloader-check builds it)
endif
endif
BOOT_CAND_VARS = BOARD=$(BOOT_CAND_BOARD) BOOT_TIER=$(word 2,$(BOOT_CAND_FIELDS)) \
                 BOOT_MEASURE=$(word 3,$(BOOT_CAND_FIELDS)) BOOT_SIG=$(word 4,$(BOOT_CAND_FIELDS)) \
                 BOOT_OTA=$(word 5,$(BOOT_CAND_FIELDS)) BOOT_STORE=$(word 6,$(BOOT_CAND_FIELDS))

bootloader-candidate:
	@if $(MAKE) --no-print-directory boot-size-check $(BOOT_CAND_VARS) && \
	    $(MAKE) --no-print-directory boot-load-end-check $(BOOT_CAND_VARS); then \
	   echo "CANDIDATE FITS: $(BOOT_CANDIDATE) -- not a row until it is in BOOT_SUPPORTED"; \
	 else \
	   echo "CANDIDATE DOES NOT FIT: $(BOOT_CANDIDATE)"; exit 1; \
	 fi

.PHONY: bootloader-candidate

# The same of the board's profile: on AVR the flash step reads EESAVE where the profile says it is.
override BOOT_EESAVE_REFUSED :=
ifeq ($(ARCH),avr)
ifeq ($(and $(BOOT_EESAVE_FUSE),$(BOOT_EESAVE_BIT)),)
override BOOT_EESAVE_REFUSED := boards/$(BOARD)/profile.mk names no BOOT_EESAVE_FUSE/BOOT_EESAVE_BIT, so boot-flash cannot check that the chip erase keeps the EEPROM
endif
endif
BOOT_FLASH_GOAL := $(firstword $(filter boot-flash boot-flash-uds boot-provision-uds,$(MAKECMDGOALS)))
ifneq ($(and $(BOOT_FLASH_GOAL),$(BOOT_EESAVE_REFUSED)),)
$(error $(BOOT_FLASH_GOAL): $(BOOT_EESAVE_REFUSED))
endif
# First in the recipes of boot-flash-uds and boot-provision-uds, which an application's own target can have as a prerequisite: make is then given that target's name, and the checks above see neither. make expands a whole recipe before it runs a line of it, so nothing is drawn, read or written.
override BOOT_UDS_GATE = $(if $(BOOT_ROW_REFUSED),$(error $@: $(BOOT_ROW_REFUSED)))$(if $(BOOT_EESAVE_REFUSED),$(error $@: $(BOOT_EESAVE_REFUSED)))
# The fuse and bit those checks read are the board's own, its profile's := and nothing else: another bit that reads 0 would pass for EESAVE, and the chip erase would take the EEPROM. Refused whatever the goal is, since an application's own target can have boot-flash as a prerequisite. The rule pins them against an app.mk that sets either for one target.
ifneq ($(filter-out file undefined,$(origin BOOT_EESAVE_FUSE) $(origin BOOT_EESAVE_BIT)),)
$(error $(or $(firstword $(MAKECMDGOALS)),make): REFUSED. BOOT_EESAVE_FUSE and BOOT_EESAVE_BIT are the part's, and only boards/$(BOARD)/profile.mk sets them; leave both off the command line and out of the environment)
endif
BOOT_EESAVE_GOALS := boot-flash boot-flash-uds boot-provision-uds board-restore
# By another name first: in the rule, the variable's own name is already the value app.mk gave the target. override, or a command line that sets these names would win.
override BOOT_EESAVE_PROFILE_FUSE := $(BOOT_EESAVE_FUSE)
override BOOT_EESAVE_PROFILE_BIT  := $(BOOT_EESAVE_BIT)
$(BOOT_EESAVE_GOALS): override BOOT_EESAVE_FUSE := $(BOOT_EESAVE_PROFILE_FUSE)
$(BOOT_EESAVE_GOALS): override BOOT_EESAVE_BIT := $(BOOT_EESAVE_PROFILE_BIT)

# On AVR the recipe reads EESAVE before the chip erase and refuses an erase that would take the EEPROM; see ARCH_BOOT_FLASH in mk/arch/$(ARCH).mk.
# boot-provision-uds and mk/boot-bench.mk's boot-flash-uds run the same recipe, in BOOT_UDS_FLASH.
boot-flash boot-flash-uds boot-provision-uds: ISP_RERUN = BOOT_TIER=$(BOOT_TIER) BOOT_MEASURE=$(BOOT_MEASURE) BOOT_SIG=$(BOOT_SIG) \
                        BOOT_OTA=$(BOOT_OTA) BOOT_STORE=$(BOOT_STORE)
# ARCH_FLASH_IMAGE is the HEX a flash recipe of mk/arch/$(ARCH).mk writes: the goal's first prerequisite, and for the two goals that flash a UDS the patched copy in the directory BOOT_UDS_TMP made. override, so that no caller names another image; private, so that it stays out of what builds the ELF.
override ARCH_FLASH_IMAGE = $<
boot-flash-uds boot-provision-uds: private override ARCH_FLASH_IMAGE = $$hexdir/tfw-boot.hex
# BOOT_FLASH_HEX is the image boot-flash writes: the build's, unless the caller names another.
BOOT_FLASH_HEX ?= $(BOOT_TARGET).hex
boot-flash: $(BOOT_FLASH_HEX)
	@$(ARCH_BOOT_FLASH)

# BOOT_PUBKEY is the image-signing public key boot-provision-uds puts in the release tfw-boot: a PEM PUBLIC KEY. The Makefile takes its name as data.
ifneq ($(filter boot-provision-uds,$(MAKECMDGOALS)),)
ifneq ($(BOOT_TIER):$(BOOT_SIG),soft:p256-soft)
$(error boot-provision-uds: BOOT_TIER=$(BOOT_TIER) BOOT_SIG=$(BOOT_SIG) has no UDS and key slots in flash; the soft root is BOOT_TIER=soft BOOT_SIG=p256-soft)
endif
ifneq ($(words $(BOOT_PUBKEY)),1)
$(error boot-provision-uds: REFUSED. BOOT_PUBKEY="$(BOOT_PUBKEY)" is not one path without spaces: name the PEM PUBLIC KEY that verifies this board's images)
endif
endif

# $(call BOOT_SHQ,<text>): <text> as one single-quoted shell word.
BOOT_SHQ = '$(subst ','\'',$(1))'
# BOOT_PUBKEY's 64 bytes against the bench key's, in $$tmp/bench.pub. The bench key's private half is on a bench, so a part that trusts it is not a released part.
BOOT_NOT_BENCH = \
  cmp -s "$$tmp/pub" "$$tmp/bench.pub"; \
  case $$? in \
    1) ;; \
    0) echo "$@: REFUSED. BOOT_PUBKEY=$$BOOT_PUBKEY is the bench key's public half, development only; nothing was flashed" >&2; exit 1;; \
    *) echo "$@: could not compare BOOT_PUBKEY=$$BOOT_PUBKEY with the bench key; nothing was flashed" >&2; exit 1;; esac

# The image is patched and flashed by mk/boot-bench.mk's BOOT_UDS_FLASH, as boot-flash-uds's is. The steps on the part itself are mk/arch/$(ARCH).mk's: ARCH_UDS_PRECHECK before anything is read, ARCH_LOCK_OPEN before the UDS is drawn, ARCH_LOCK_LAST_STEP once it is written.
## boot-provision-uds: flash the release tfw-boot with BOOT_PUBKEY=<pem> and a fresh UDS that is never kept (soft tier); lock-check is the last step
boot-provision-uds: $(BOOT_TARGET).elf
	@$(BOOT_UDS_GATE)set -o pipefail; $(ARCH_UDS_PRECHECK); \
	 if [ ! -f "$$BENCH_PUBKEY" ]; then \
	   echo "$@: REFUSED. BENCH_PUBKEY names no file (\"$$BENCH_PUBKEY\"): it is the bench key's public half in PEM, which BOOT_PUBKEY must not be." >&2; \
	   echo "  On the bench: openssl pkey -in <the bench key> -pubout -out <file>. Nothing was drawn or written" >&2; exit 1; \
	 fi; \
	 $(BOOT_UDS_TMP); \
	 if [ "$$(tr -d '\r' < "$$BOOT_PUBKEY" | grep -e '-----BEGIN')" != '-----BEGIN PUBLIC KEY-----' ]; then \
	   echo "$@: REFUSED. BOOT_PUBKEY=$$BOOT_PUBKEY is not one PEM PUBLIC KEY; a private key is never read here" >&2; exit 1; \
	 fi; \
	 $(call P256_PUB,-pubin < "$$BOOT_PUBKEY",BOOT_PUBKEY=$$BOOT_PUBKEY is not a P-256 public key in PEM,"$$tmp/pub"); \
	 $(call P256_PUB,-pubin < "$$BENCH_PUBKEY",BENCH_PUBKEY=$$BENCH_PUBKEY is not a P-256 public key in PEM,"$$tmp/bench.pub"); \
	 $(BOOT_NOT_BENCH); \
	 if [ -e "$$BENCH_KEY" ]; then $(call BENCH_KEY_PUB,"$$tmp/bench.pub"); $(BOOT_NOT_BENCH); fi; \
	 $(ARCH_LOCK_OPEN); \
	 $(call BOOT_SLOT_PATCH,$<,tfw_boot_p256_key,$$tmp/pub,$$tmp/keyed.elf); \
	 uds_elf=$$tmp/keyed.elf; uds_what="the release tfw-boot"; $(BOOT_UDS_FLASH); \
	 $(ARCH_LOCK_LAST_STEP)

.PHONY: boot-provision-uds

## lock-check: read the lock bits back over ISP; refuse unless they lock the UDS
ifneq ($(filter lock-check,$(MAKECMDGOALS)),)
$(call BOOT_ARCH_GATE,lock-check,ARCH_LOCK_CHECK_REFUSED)
endif

lock-check:
	@$(ARCH_LOCK_CHECK)

.PHONY: boot-test bootloader boot-size-check bootloader-budget boot-core-size bootloader-reproducible bootloader-reproducible-check boot-flash lock-check

# simavr integration: the real tfw-boot and application images and a modelled ATECC608A.
IMAGE_FLAGS ?= 0x00

# Its own variable rather than mk/integration.mk's INT_DIR: that file is included after this one, so INT_DIR is still empty here and the rule target would expand to "/boot_harness", a path at the filesystem root, and a "no rule to make target" that names something nobody wrote.
BOOT_INT_DIR := $(BUILD_DIR)/integration/$(BOARD)$(if $(filter-out 0,$(UECC_OPT)),-uecc$(UECC_OPT))$(if \
                $(filter-out 0x00,$(IMAGE_FLAGS)),-flags$(IMAGE_FLAGS))

# Which row of BOOT_SUPPORTED this runs; it is not the default board.
BOOT_INT_BOARD := atmega2560
BOOT_INT_ROW   := BOOT_TIER=atecc608a BOOT_MEASURE=atecc608a BOOT_SIG=atecc608a BOOT_OTA=1 \
                  BOOT_STORE=0

# The harness's half that names the store's PREV: only a board whose profile has one links it, the board that tfw-boot's store row gives boot_prev.c above: an OTA_STORE, one slot (no BOOT_AB) and BOOT_PREV=1.
BOOT_INT_HAS_PREV := $(if $(OTA_STORE),$(if $(filter 1,$(BOOT_AB)),,$(if $(filter 1,$(BOOT_PREV)),1)))
BOOT_INT_PREV_SRC := test/integration/simavr/boot_harness_prev_none.c
ifeq ($(BOOT_INT_HAS_PREV),1)
BOOT_INT_PREV_SRC := test/integration/simavr/boot_harness_prev.c
endif

# The same warning set as the firmware.
BOOT_HARNESS_AB_SRC := test/integration/simavr/boot_harness_ab_none.c
ifeq ($(BOOT_AB),1)
BOOT_HARNESS_AB_SRC := test/integration/simavr/boot_harness_ab.c
endif

$(BOOT_INT_DIR)/boot_harness: test/integration/simavr/boot_harness.c test/integration/simavr/boot_harness_bridge.c $(BOOT_HARNESS_AB_SRC) $(BOOT_INT_PREV_SRC) \
        src/proto/crc16.c src/proto/crc16_update.c \
        src/crypto/sha256.c src/crypto/atecc608a/atecc.c src/core/secure_zero.c \
        src/crypto/deviceid_p256.c \
        boot/boot_image.c boot/boot_platform.c boot/boot_request.c \
        test/model/spi_nor_model.c test/model/w5x00_model.c $(BOOT_INT_DIR)/uECC.o
	@mkdir -p $(BOOT_INT_DIR)
	@$(HOST_CC) -std=c11 -g -O1 -Wall -Wextra -Werror -Wconversion -Wshadow \
	   -Iinclude -Isrc -Isrc/proto -Isrc/crypto -Isrc/crypto/atecc608a -Iboot -Itest/model -Itest/integration/simavr \
	   -Isrc/third_party/micro-ecc $(UECC_DEFS) \
	   -I$(HAL_DIR) -I$(BOARD_DIR) -DTFW_BOARD_HEADER='"board_profile.h"' \
	   -DTFW_SIMAVR_MCU='"$(MCU)"' -DTFW_IMAGE_FLAGS='$(IMAGE_FLAGS)u' \
	   -o $@ $^ -lsimavr -lelf
	@echo "built $@"

# The soft row's signer: the one vendored micro-ecc, built for the host without our warning set, as every vendored tree is.
$(BOOT_INT_DIR)/uECC.o: src/third_party/micro-ecc/uECC.c
	@mkdir -p $(BOOT_INT_DIR)
	@$(HOST_CC) -std=gnu11 -O1 $(UECC_DEFS) -Isrc/third_party/micro-ecc -c -o $@ $<
# The headers the two read, written by mk/ccdeps.sh ($(HOST_CC)).
-include $(BOOT_INT_DIR)/boot_harness.d $(BOOT_INT_DIR)/uECC.o.d

## integration-test-boot: run tfw-boot under simavr
BOOT_INT_SOFT_ROW := BOOT_TIER=soft BOOT_MEASURE=soft BOOT_SIG=p256-soft BOOT_OTA=0 \
                     BOOT_STORE=0
BOOT_INT_STORE_ROW := BOOT_TIER=atecc608a BOOT_MEASURE=atecc608a BOOT_SIG=atecc608a BOOT_OTA=0 \
                      BOOT_STORE=1

# The first row's application is CRYPTO=soft by name: test_signed_image_boots (test/integration/simavr/boot_harness.c) proves a soft application refuses the element-derived CDI tfw-boot hands off.
# The net-attest row links the example application (APP_DIR): "APP_INFO over TCP answers" asks for the device profile an enrolment reads, and an image with no application has no APP_INFO handler and answers TFW_ERR_UNKNOWN_CMD, the same status as the link's refusal, so only an image with an application tells the link's admission apart.
# #1622: CI's Integration shards run it in three parts (mk/stages.mk IT_SHARD_N); run in
# order, the parts are the whole of it. The soft-root rows (soft, net-identity) take about
# 200 s each under simavr, so each is a part of its own; part 1 is the rest, about 2 min.
# Part 4 (#1555) is the version-3 images' round: two soft-root images, run at the same time.
BOOT_INT_PARTS := 1 2 3 4
integration-test-boot:
	@for p in $(BOOT_INT_PARTS); do $(MAKE) --no-print-directory integration-test-boot-$$p || exit 1; done

integration-test-boot-1:
	@$(MAKE) --no-print-directory uecc-avr-vectors-run
	@$(MAKE) --no-print-directory boot-harness-run \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_ROW) ETH=0 CRYPTO=soft
	@$(MAKE) --no-print-directory boot-harness-run \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_STORE_ROW) ETH=0 BOOT_HARNESS_MODE=store
	@$(MAKE) --no-print-directory boot-bridge-run \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_STORE_ROW) ETH=0 OTA_STAGE=1 CRYPTO=soft
	@$(MAKE) --no-print-directory integration-test-boot-upgrade
	@$(MAKE) --no-print-directory boot-harness-run \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_STORE_ROW) ETH=1 BOOT_HARNESS_MODE=net CRYPTO=soft
	@$(MAKE) --no-print-directory boot-harness-run \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_STORE_ROW) ETH=1 ETH_CHIP=w5500 BOOT_HARNESS_MODE=net CRYPTO=soft
	@$(MAKE) --no-print-directory boot-harness-run \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_STORE_ROW) ETH=1 BOOT_HARNESS_MODE=net-gate CRYPTO=auto
	@$(MAKE) --no-print-directory boot-harness-run \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_STORE_ROW) ETH=1 BOOT_HARNESS_MODE=net-attest CRYPTO=auto \
	   APP_DIR=test/app/example
	@$(MAKE) --no-print-directory boot-harness-run \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_STORE_ROW) ETH=1 ETH_CHIP=w5500 BOOT_HARNESS_MODE=net-attest CRYPTO=auto \
	   APP_DIR=test/app/example
	@$(MAKE) --no-print-directory boot-harness-run \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_STORE_ROW) ETH=1 DHCP=1 BOOT_HARNESS_MODE=net-dhcp CRYPTO=soft

integration-test-boot-2:
	@$(MAKE) --no-print-directory boot-harness-run \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_SOFT_ROW) ETH=0 BOOT_HARNESS_MODE=soft

integration-test-boot-3:
	@$(MAKE) --no-print-directory boot-harness-run \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_SOFT_ROW) ETH=1 BOOT_HARNESS_MODE=net-identity CRYPTO=soft

# The version-3 claims set from a running image (docs/manifest-device-layers/): the soft row
# with the example application and with one that reports no evidence, each read by the Go SDK
# over the harness's TCP bridge. The images are built one after the other, as they share
# tfw-boot's and the harness's directories; the Go tests then run the two rounds in parallel.
BOOT_INT_V3_IMAGE := BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_SOFT_ROW) ETH=1 CRYPTO=auto ALIAS_UCCS_V3=1
integration-test-boot-4:
	@$(MAKE) --no-print-directory boot-layers-build $(BOOT_INT_V3_IMAGE) APP_DIR=test/app/no-evidence
	@none=$$($(MAKE) --no-print-directory -s app-image $(BOOT_INT_V3_IMAGE) APP_DIR=test/app/no-evidence) && \
	 $(MAKE) --no-print-directory boot-layers-run $(BOOT_INT_V3_IMAGE) APP_DIR=test/app/example \
	   BOOT_LAYERS_NO_EVIDENCE_ELF="$$none"

## integration-test-boot-enrol: the soft-root Mega under simavr enrols through `make hw-enroll` over a loopback TCP bridge (#55; a rehearsal, not the board proof)
# hw-enroll listens on loopback as the bench host does and runs as this recipe's own child, its output in the invocation's own log (below); the harness's net-bridge mode boots the soft row with an auto image and no element (so the soft root answers) and carries its TCP connection to that port. The target fails unless both pass.
# BOOT_ENROL_HW_VARS are command-line variables of the hw-enroll make, so they beat a bench environment's ACME_DIRECTORY/ACME_ROOTS/DEVICEID: the rehearsal enrols against the e2e test's in-process ACME server only, never an external one (docs/SPEC.md row #55 keeps it apart from control-plane enrolment).
# hw-enroll runs in its own session (setsid), so a harness failure or an interrupt kills it and its go test at once instead of leaving the listener in CONNECT_WAIT (scripts/test_boot_enrol_target.py).
# The port is the listener's own, never a setting: hw-enroll binds 127.0.0.1:0 and its go test logs "hw-enroll listening on port <n>" once it listens (xkms/e2e listeningLine); the recipe waits for that line in its own log and hands the port to the harness, so no other process can take the port in between (Codex round 3) and hw-enroll writes no file of a caller's choosing (#1607). If hw-enroll exits before it logs the port, the recipe fails at once with its log.
# Each invocation has its own directory under BOOT_ENROL_DIR (mktemp): its log and run records, so two rehearsals in one BUILD_DIR never read each other's port or write one log (#1607).
BOOT_ENROL_DIR  := $(BUILD_DIR)/integration/boot-enrol
BOOT_ENROL_PORT_SED := 's/^.*hw-enroll listening on port \([0-9][0-9]*\)$$/\1/p'
BOOT_ENROL_HW_VARS = SOFT_ROOT=1 CONNECT_WAIT=30m \
                     ACME_DIRECTORY= ACME_ROOTS= DEVICEID=
integration-test-boot-enrol:
	@mkdir -p $(BOOT_ENROL_DIR)
	@run=$$(mktemp -d $(abspath $(BOOT_ENROL_DIR))/run.XXXXXX) || exit 1; log=$$run/hw-enroll.log; \
	 GOFLAGS='$(GOFLAGS) -timeout=60m' setsid $(MAKE) --no-print-directory hw-enroll DEVICE=127.0.0.1:0 \
	   $(BOOT_ENROL_HW_VARS) HW_ENROLL_RECORDS=$$run/records > $$log 2>&1 & enrol=$$!; \
	 trap 'kill -TERM -- -$$enrol 2>/dev/null || kill -TERM $$enrol 2>/dev/null; wait $$enrol; exit 130' INT TERM; \
	 port=; \
	 until port=$$(sed -n $(BOOT_ENROL_PORT_SED) $$log | head -n 1) && [ -n "$$port" ]; do \
	   if ! kill -0 $$enrol 2>/dev/null; then \
	     port=$$(sed -n $(BOOT_ENROL_PORT_SED) $$log | head -n 1); [ -n "$$port" ] && break; \
	     wait $$enrol; enrolled=$$?; trap - INT TERM; tail -n 40 $$log; \
	     echo "integration-test-boot-enrol: hw-enroll exited (rc=$$enrolled) before it published its port (log: $$log)"; exit 1; \
	   fi; \
	   sleep 0.2; \
	 done; \
	 TFW_SIMAVR_NET_PEER=$$port $(MAKE) --no-print-directory boot-harness-run \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_SOFT_ROW) ETH=1 BOOT_HARNESS_MODE=net-bridge CRYPTO=auto; \
	 harness=$$?; \
	 if [ $$harness -ne 0 ]; then kill -TERM -- -$$enrol 2>/dev/null || kill -TERM $$enrol 2>/dev/null; fi; \
	 wait $$enrol; enrolled=$$?; trap - INT TERM; \
	 tail -n 40 $$log; \
	 echo "integration-test-boot-enrol: harness rc=$$harness, hw-enroll rc=$$enrolled (log: $$log)"; \
	 test $$harness -eq 0 && test $$enrolled -eq 0

## p256-stages-run: the soft root's ATTEST_CERT mint on the 2560 under simavr, cycles per stage (#55 slice 3)
# test/bench/p256_stages.c runs the mint's production calls (src/crypto/soft/id_p256.c's kept public point, src/caps/alias.c's TBS digest over the soft root's template, the sign's halves from src/crypto/deviceid_p256.c) with the application's micro-ecc flags (mk/firmware.mk FW_UECC_CFLAGS) and the Mega's alias sources (mk/firmware.mk ALIAS_SRCS); the harness stamps the cycle counter at each stage marker and stops the run at its own simulated-cycle budget. Test-only: the image is linked nowhere else.
P256_STAGES_DIR      := $(BUILD_DIR)/bench/p256-stages$(if $(filter-out 0,$(FW_UECC_OPT)),-uecc$(FW_UECC_OPT))
P256_STAGES_SRCS     := test/bench/p256_stages.c src/crypto/deviceid_p256.c src/crypto/sha256.c \
                        src/core/secure_zero.c src/third_party/micro-ecc/uECC.c src/crypto/soft/id_p256.c \
                        src/caps/alias.c src/caps/alias_tmpl_v1.c src/caps/tmpl.c src/caps/tmpl_digest.c src/caps/uccs.c \
                        src/core/writer.c
P256_STAGES_INC      := -Isrc/crypto -Isrc/crypto/soft -Isrc/core -Isrc/caps -Iinclude -DTFW_FEATURE_ALIAS_CERT=1 \
                        -ffunction-sections -fdata-sections -Wl,--gc-sections
# uECC.c includes the rest of the vendored tree (asm_avr.inc on AVR): a change there rebuilds the image.
UECC_INCLUDED        := $(wildcard src/third_party/micro-ecc/*.h src/third_party/micro-ecc/*.inc)
# The bench images' marker: GPIOR0 on the 2560 (I/O 0x1E, data address 0x3E), named here so test/bench spells no AVR header (lint-arch-leak).
BENCH_MARK_DEFS      := -DTFW_BENCH_MARK_ADDR=0x3E
# The compiler lists the headers the probe's sources include (-MM) in p256_stages.elf.d, read back below: a change to a production header the mint uses (src/caps/alias_tmpl_v1.h's template lengths, say) rebuilds the image, so a repeated run never reports a stale image's timings (#1607). -MP keeps a header that was removed from failing the make.
ifeq ($(BOARD),atmega2560)
$(P256_STAGES_DIR)/p256_stages.elf: $(P256_STAGES_SRCS) $(UECC_INCLUDED)
	@mkdir -p $(dir $@)
	@$(ARCH_CC) $(FW_UECC_CFLAGS) $(BENCH_MARK_DEFS) $(P256_STAGES_INC) -o $@ $(P256_STAGES_SRCS)
	@t=$$(mktemp $@.d.XXXXXX) && $(ARCH_CC) $(FW_UECC_CFLAGS) $(BENCH_MARK_DEFS) $(P256_STAGES_INC) -MM -MP -MT $@ $(P256_STAGES_SRCS) > "$$t" && mv -f "$$t" $@.d
-include $(P256_STAGES_DIR)/p256_stages.elf.d
endif
$(P256_STAGES_DIR)/p256_stages_harness: test/integration/simavr/p256_stages_harness.c test/integration/simavr/p256_stages_budget.h
	@mkdir -p $(dir $@)
	@$(HOST_CC) -std=c11 -g -O1 -Wall -Wextra -Werror -Wconversion -Wshadow -DP256_STAGES_UECC_OPT=$(FW_UECC_OPT)u -o $@ $< -lsimavr -lelf
-include $(P256_STAGES_DIR)/p256_stages_harness.d
# The directory names the 2560's application level (mk/firmware.mk FW_UECC_OPT), so the run itself is made with BOARD=atmega2560.
p256-stages-run:
	@$(MAKE) --no-print-directory BOARD=atmega2560 p256-stages-hang-exec p256-stages-exec
p256-stages-exec: $(P256_STAGES_DIR)/p256_stages.elf $(P256_STAGES_DIR)/p256_stages_harness
	@$(P256_STAGES_DIR)/p256_stages_harness $(P256_STAGES_DIR)/p256_stages.elf
# The probe's own test: test/bench/p256_stages_hang.c loops after stage 2 without its end marker; the harness must stop it at a cycle cap (lowered to one simulated second here) and name stage 2. The timeout only turns a harness that runs forever into a failure.
ifeq ($(BOARD),atmega2560)
$(P256_STAGES_DIR)/p256_stages_hang.elf: test/bench/p256_stages_hang.c
	@mkdir -p $(dir $@)
	@$(ARCH_CC) $(FW_UECC_CFLAGS) $(BENCH_MARK_DEFS) -o $@ $<
endif
p256-stages-hang-exec: $(P256_STAGES_DIR)/p256_stages_hang.elf $(P256_STAGES_DIR)/p256_stages_harness
	@out=$$(timeout 120 $(P256_STAGES_DIR)/p256_stages_harness $(P256_STAGES_DIR)/p256_stages_hang.elf 16000000 2>&1); rc=$$?; \
	 echo "$$out" | tail -n 1; \
	 test $$rc -eq 1 && echo "$$out" | grep -q 'no end marker within 16000000 cycles.*last stage 2' \
	   || { echo "p256-stages-hang-exec: the probe did not stop a mint that never ends (rc=$$rc)"; exit 1; }

## uecc-avr-vectors-run: micro-ecc's AVR assembly against known answers on the 2560 under simavr, at levels 1 and 2 (#55 slice 3)
# test/bench/uecc_avr_vectors.c: add and subtract on their carry, borrow and modulus edges, then RFC 6979 A.2.5's P-256 key and signature, built with the application's flags (FW_UECC_CFLAGS) at each level; level 0 runs the same assembly and takes minutes. Test-only: the image is linked nowhere else.
UECC_VECTORS_DIR  := $(BUILD_DIR)/bench/uecc-avr-vectors
UECC_VECTORS_SRCS := test/bench/uecc_avr_vectors.c src/crypto/deviceid_p256.c src/crypto/sha256.c \
                     src/core/secure_zero.c
UECC_VECTOR_LEVELS := 1 2
ifeq ($(BOARD),atmega2560)
$(UECC_VECTORS_DIR)/uecc_avr_vectors-%.elf: $(UECC_VECTORS_SRCS) src/third_party/micro-ecc/uECC.c $(UECC_INCLUDED)
	@mkdir -p $(dir $@)
	@sh mk/ccdeps.sh $(ARCH_CC) $(filter-out -DuECC_OPTIMIZATION_LEVEL=%,$(FW_UECC_CFLAGS)) -DuECC_OPTIMIZATION_LEVEL=$* $(BENCH_MARK_DEFS) \
	   -Isrc/crypto -Isrc/core -Iinclude -o $@ $(UECC_VECTORS_SRCS)
-include $(wildcard $(UECC_VECTORS_DIR)/*.elf.d)
endif
$(UECC_VECTORS_DIR)/uecc_vectors_harness: test/integration/simavr/uecc_vectors_harness.c
	@mkdir -p $(dir $@)
	@$(HOST_CC) -std=c11 -g -O1 -Wall -Wextra -Werror -Wconversion -Wshadow -o $@ $< -lsimavr -lelf
-include $(UECC_VECTORS_DIR)/uecc_vectors_harness.d
uecc-avr-vectors-run:
	@$(MAKE) --no-print-directory BOARD=atmega2560 uecc-avr-vectors-exec
uecc-avr-vectors-exec: $(foreach l,$(UECC_VECTOR_LEVELS),$(UECC_VECTORS_DIR)/uecc_avr_vectors-$(l).elf) \
                       $(UECC_VECTORS_DIR)/uecc_vectors_harness
	@for l in $(UECC_VECTOR_LEVELS); do \
	   printf 'level %s: ' $$l; \
	   $(UECC_VECTORS_DIR)/uecc_vectors_harness $(UECC_VECTORS_DIR)/uecc_avr_vectors-$$l.elf || exit 1; \
	 done

.PHONY: p256-stages-run p256-stages-exec uecc-avr-vectors-run uecc-avr-vectors-exec

## integration-test-boot-prev: BOARD's BOOT_STORE=1 restore from PREV under simavr
ifneq ($(filter integration-test-boot-prev,$(MAKECMDGOALS)),)
ifneq ($(BOOT_INT_HAS_PREV),1)
$(error integration-test-boot-prev: $(BOARD) has no PREV in a store (boards/$(BOARD)/profile.mk: $(if $(OTA_STORE),$(if $(filter 1,$(BOOT_AB)),BOOT_AB=1$(BOOT_COMMA) it falls back to its secondary slot,BOOT_PREV=0$(BOOT_COMMA) it has no boot-time rollback),no OTA_STORE)). Name a one-slot board with a store: BOARD=<board>)
endif
endif
integration-test-boot-prev:
	@$(MAKE) --no-print-directory boot-harness-run \
	   BOARD=$(BOARD) $(BOOT_INT_STORE_ROW) ETH=0 BOOT_HARNESS_MODE=prev

# The same store row from the host: the application built with the stager (OTA_STAGE=1, mk/firmware.mk), the harness in its bridge mode, and the Go SDK staging into it over the emulated UART.
boot-bridge-run: $(BOOT_INT_DIR)/boot_harness $(BOOT_TARGET).elf $(TARGET).elf
	@cd $(SDK_DIR) && TFW_BOOT_HARNESS=$(abspath $(BOOT_INT_DIR)/boot_harness) \
	   TFW_BOOT_ELF=$(abspath $(BOOT_TARGET).elf) TFW_APP_ELF=$(abspath $(TARGET).elf) \
	   TFW_PREV_IMAGE=$(if $(BOOT_PREV_IMAGE),$(abspath $(BOOT_PREV_IMAGE))) \
	   $(GO) test -count=1$(call go-tags,-tags,simavr) -run '^TestOTAStageThroughTfwBoot$$' ./cmd/tfwctl/

# integration-test-boot-4's image, and its two rounds (sdk/go/cmd/tfwctl/device_layers_simavr_test.go). The rounds are as slow as the soft mint, past go test's 10 minutes on a loaded host.
boot-layers-build: $(BOOT_INT_DIR)/boot_harness $(BOOT_TARGET).elf $(TARGET).elf
boot-layers-run: boot-layers-build
	@cd $(SDK_DIR) && TFW_BOOT_HARNESS=$(abspath $(BOOT_INT_DIR)/boot_harness) \
	   TFW_BOOT_ELF=$(abspath $(BOOT_TARGET).elf) TFW_APP_ELF=$(abspath $(TARGET).elf) \
	   TFW_APP_NO_EVIDENCE_ELF=$(abspath $(BOOT_LAYERS_NO_EVIDENCE_ELF)) \
	   $(GO) test -count=1 -timeout=30m -parallel=3$(call go-tags,-tags,simavr) -run '^TestSimavrVersion3' ./cmd/tfwctl/

# The application .elf is a prerequisite and not an assumption: "a correctly signed image boots" is observed by the application answering CAPS after the jump, so the image in the emulated flash has to be code that runs.
boot-harness-run: $(BOOT_INT_DIR)/boot_harness $(BOOT_TARGET).elf $(TARGET).elf
	@$(BOOT_INT_DIR)/boot_harness $(BOOT_TARGET).elf $(TARGET).elf $(BOOT_HARNESS_MODE)$(if $(filter 1,$(ETH)), $(ETH_CHIP))

## integration-test-boot-upgrade: the update from each recorded earlier release's image to this one under simavr
# The store row's running image as each release recorded it (make boot-release-image), in
# test/data/release-images/ named with that release: tfw-boot boots it, it stages this build's
# image from the host and activates it, and this image comes up on trial from the store and the
# EEPROM the earlier one left, is confirmed and settles (docs/public-surface-stability/).
BOOT_RELEASE_IMAGES_DIR := test/data/release-images
BOOT_RELEASE_IMAGES      = $(sort $(wildcard $(BOOT_RELEASE_IMAGES_DIR)/v*-$(BOOT_INT_BOARD)-store.bin))
integration-test-boot-upgrade:
	@[ -n "$(BOOT_RELEASE_IMAGES)" ] || { echo "no recorded release image in $(BOOT_RELEASE_IMAGES_DIR)"; exit 1; }
	@set -e; for img in $(BOOT_RELEASE_IMAGES); do \
	   echo "update from $$img"; \
	   $(MAKE) --no-print-directory boot-bridge-run \
	     BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_STORE_ROW) ETH=0 OTA_STAGE=1 CRYPTO=soft BOOT_PREV_IMAGE=$$img; \
	 done

## boot-release-image: record a release's store-row running image for integration-test-boot-upgrade (RELEASE=<tag>)
# RELEASE names the file. A recorded image is never replaced: both targets refuse, before
# anything is built, a file that exists, and a name integration-test-boot-upgrade would not
# read (v*, no "/").
RELEASE ?= v$(VERSION)
ifneq ($(filter boot-release-image boot-release-image-run,$(MAKECMDGOALS)),)
ifneq ($(words $(RELEASE)),1)
$(error boot-release-image: RELEASE="$(RELEASE)" is not one release tag. Pass RELEASE=<tag>)
endif
ifneq ($(filter-out v%,$(RELEASE))$(findstring /,$(RELEASE)),)
$(error boot-release-image: RELEASE=$(RELEASE) must start with v and hold no /: integration-test-boot-upgrade reads v*-<board>-store.bin. Pass RELEASE=<tag>)
endif
BOOT_RELEASE_IMAGE := $(BOOT_RELEASE_IMAGES_DIR)/$(RELEASE)-$(if $(filter boot-release-image,$(MAKECMDGOALS)),$(BOOT_INT_BOARD),$(BOARD))-store.bin
ifneq ($(wildcard $(BOOT_RELEASE_IMAGE)),)
$(error boot-release-image: $(BOOT_RELEASE_IMAGE) exists, and a recorded release image is never replaced. Pass RELEASE=<tag> to record another release)
endif
endif
boot-release-image:
	@$(MAKE) --no-print-directory boot-release-image-run \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_STORE_ROW) ETH=0 OTA_STAGE=1 CRYPTO=soft
boot-release-image-run: $(BOOT_INT_DIR)/boot_harness $(BOOT_TARGET).elf $(TARGET).elf
	@mkdir -p $(BOOT_RELEASE_IMAGES_DIR)
	@$(BOOT_INT_DIR)/boot_harness $(BOOT_TARGET).elf $(TARGET).elf image $(BOOT_RELEASE_IMAGE)

.PHONY: integration-test-boot integration-test-boot-1 integration-test-boot-2 integration-test-boot-3 integration-test-boot-4 integration-test-boot-prev integration-test-boot-upgrade integration-test-boot-enrol boot-harness-run boot-bridge-run boot-layers-build boot-layers-run boot-release-image boot-release-image-run

# tfw_boot_measure through the boot HAL flash on the ESP32 measure.
$(BOOT_TEST_DIR)/test_boot_measure_esp32_flash: test/unit/boot/test_boot_measure_esp32_flash.c $(ESP_SHA_HOST) \
        test/mock/boot_hal_mock.c $(HOST_DIR)/unity.o | $(BOOT_TEST_DIR)
	@$(HOST_CC) $(BOOT_TEST_CFLAGS) -Itest/mock/esp32 -DCONFIG_IDF_TARGET_ESP32=0 \
	   $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)
