# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The Cortex-M port's QEMU target.

# The one row it runs: the board's only tier, with tfw-boot verifying a P-256 signature in software and halting on a refusal (no OTA, no store).
CM_QEMU_BOARDS := mps2-an505 mps2-an500
CM_QEMU_TIER  := soft
CM_QEMU_ROW   := BOOT_TIER=soft BOOT_MEASURE=soft BOOT_SIG=p256-soft BOOT_OTA=0 BOOT_STORE=0

# The soft root's identity on this row: the ES256 P-256 DeviceID derived from the UDS (mk/firmware.mk SOFT_ID), as on the ATmega2560, P-256 on every row.
CM_QEMU_SOFT_ID := p256

# What CAPS must report, as literals on purpose: each board's id (docs/boards/board-id-registry.md) and the soft tier's wire value.
CM_QEMU_BOARD_ID.mps2-an505 := 0x40
CM_QEMU_BOARD_ID.mps2-an500 := 0x42
CM_QEMU_TIER_ID  := 1

# Under the board's integration directory, beside mk/boot.mk's harness, whose host micro-ecc object the signer links.
CM_QEMU_DIR := $(BOOT_INT_DIR)/qemu

# The store row the wire run also boots (mk/boot.mk BOOT_SUPPORTED): tfw-boot takes an image the application staged into the board's memory store (OTA_STORE := mem), with no A/B.
CM_QEMU_STORE_BOARDS := mps2-an505 mps2-an500
CM_QEMU_STORE_ROW    := BOOT_TIER=soft BOOT_MEASURE=soft BOOT_SIG=p256-soft BOOT_OTA=0 BOOT_STORE=1
CM_QEMU_STORE_DIR    := $(BOOT_INT_DIR)/qemu-store

# The A/B row (mk/boot.mk BOOT_SUPPORTED's :ab rows): the store row with two slots, the board's profile at BOOT_AB=1.
CM_QEMU_AB_BOARDS := mps2-an505 mps2-an500
CM_QEMU_AB_ROW    := BOOT_TIER=soft BOOT_MEASURE=soft BOOT_SIG=p256-soft BOOT_OTA=0 BOOT_STORE=1 BOOT_AB=1
CM_QEMU_AB_DIR    := $(BOOT_INT_DIR)/qemu-ab

# The SPI row (profile.mk's soft:SPI=1): the base row's image built with SPI=1, so SPI_XFER reaches the shield 0 PL022, which QEMU models with nothing on its bus (sdk/go/cmd/tfwctl/spi_qemu_test.go).
CM_QEMU_SPI_BOARDS := mps2-an505 mps2-an500
CM_QEMU_SPI_BUILD  := $(BUILD_DIR)/qemu-spi

# The tone row (profile.mk's soft:TONE=1), the same way: the base row's image built with TONE=1, so TONE and NOTONE reach hal_tone.c's TIMER0 (sdk/go/cmd/tfwctl/tone_qemu_test.go).
CM_QEMU_TONE_BOARDS := mps2-an505 mps2-an500
CM_QEMU_TONE_BUILD  := $(BUILD_DIR)/qemu-tone

# The PWM row (profile.mk's soft:PWM=1), the same way: the base row's image built with PWM=1, so PWM_WRITE reaches the software PWM on the CMSDK dual timer (sdk/go/cmd/tfwctl/pwm_qemu_test.go).
CM_QEMU_PWM_BOARDS := mps2-an505 mps2-an500
CM_QEMU_PWM_BUILD  := $(BUILD_DIR)/qemu-pwm

# The I2C row, the same way: the base row's image built with I2C=1, so I2C_XFER reaches the shield 0 SBCon, which QEMU models with nothing on its bus (sdk/go/cmd/tfwctl/i2c_qemu_test.go).
CM_QEMU_I2C_BOARDS := mps2-an505 mps2-an500
CM_QEMU_I2C_BUILD  := $(BUILD_DIR)/qemu-i2c

# The PULSE row: the base row's image built with PULSE=1, so PULSE_IN and PULSE_CAPTURE run the SysTick timer (src/hal/cortex-m/hal_pulse.c) on a pin QEMU does not drive (sdk/go/cmd/tfwctl/pulse_qemu_test.go).
CM_QEMU_PULSE_BOARDS := mps2-an505 mps2-an500
CM_QEMU_PULSE_BUILD  := $(BUILD_DIR)/qemu-pulse

# The 1-Wire row (profile.mk's soft:ONEWIRE=1), the same way: the base row's image built with ONEWIRE=1, so the 1-Wire verbs time their slots on GPIO block 0 bit 0, pin 3 (sdk/go/cmd/tfwctl/onewire_qemu_test.go).
CM_QEMU_ONEWIRE_BOARDS := mps2-an505 mps2-an500
CM_QEMU_ONEWIRE_BUILD  := $(BUILD_DIR)/qemu-onewire

# The version-3 row (#1555): the base row's image built with ALIAS_UCCS_V3=1, so its certificate names the firmware layer beside the security-event record's digest (sdk/go/cmd/tfwctl/device_layers_qemu_test.go). mps2-an505 alone: the other board's image issues no certificate.
CM_QEMU_V3_BOARDS := mps2-an505
CM_QEMU_V3_BUILD  := $(BUILD_DIR)/qemu-v3

## cm-frame-bound-check: the Cortex-M build refuses a frame past TFW_CM_FRAME_MAX, and a VLA (row 482)
CM_FRAME_PROBE_BOARD ?= mps2-an500
cm-frame-bound-check:
	@$(MAKE) --no-print-directory cm-frame-bound-probe BOARD=$(CM_FRAME_PROBE_BOARD)

CM_FRAME_PROBE_DIR := $(BUILD_DIR)/cm-frame-probe
cm-frame-bound-probe:
	@d=$(CM_FRAME_PROBE_DIR); mkdir -p $$d; \
	 probe() { $(ARCH_CC) -std=c11 -Wall -Wextra -Werror $(ARCH_MACH_CFLAGS) $(ARCH_OPT_CFLAGS) \
	             -c -o $$d/probe.o test/unit/cm_frame_probe.c "$$1" > $$d/probe.log 2>&1 && \
	           $(ARCH_CC) $(ARCH_LDFLAGS) -nostdlib -Wl,-e,probe_entry -o $$d/probe.elf $$d/probe.o \
	             >> $$d/probe.log 2>&1; }; \
	 fail=0; \
	 probe -DPROBE_FRAME=256 || { echo "$@: a 256-byte frame is refused:"; cat $$d/probe.log; fail=1; }; \
	 for n in $$(( $(CM_FRAME_MAX) + 8 )) 4096; do \
	   if probe -DPROBE_FRAME=$$n; then echo "$@: a $$n-byte frame links past the $(CM_FRAME_MAX)-byte bound"; fail=1; \
	   elif ! grep -q 'frame size of' $$d/probe.log; then echo "$@: a $$n-byte frame failed, not for its size:"; cat $$d/probe.log; fail=1; fi; \
	 done; \
	 if probe -DPROBE_VLA; then echo "$@: a variable-length array links"; fail=1; \
	 elif ! grep -q 'variable length array' $$d/probe.log; then echo "$@: the VLA failed, not as one:"; cat $$d/probe.log; fail=1; fi; \
	 [ $$fail = 0 ] && echo "$@: $(BOARD) refuses frames past $(CM_FRAME_MAX) bytes and VLAs"; exit $$fail

.PHONY: cm-frame-bound-check cm-frame-bound-probe

## integration-test-cortex-m: QEMU mps2-an505 (M33) and mps2-an500 (M7): tfw-boot verifies and boots the firmware across a reset; a tampered image and another key's stay silent; with no platform block tfw-boot refuses and names TFW_ERR_NOT_PROVISIONED; on mps2-an505 the tamper-response loop decides as its sets require; then the TZ=1 split is built for nucleo-h563zi and run on mps2-an505
integration-test-cortex-m:
	@$(foreach b,$(CM_QEMU_BOARDS),$(MAKE) --no-print-directory integration-test-cortex-m-$(b) &&) true
	@$(MAKE) --no-print-directory tz-firmware BOARD=nucleo-h563zi
	@$(MAKE) --no-print-directory integration-test-cortex-m-tz
	@echo "integration-test-cortex-m: green"

$(addprefix integration-test-cortex-m-,$(CM_QEMU_BOARDS)): integration-test-cortex-m-%:
	@$(MAKE) --no-print-directory firmware BOARD=$* CRYPTO=$(CM_QEMU_TIER) SOFT_ID=$(CM_QEMU_SOFT_ID)
	@$(MAKE) --no-print-directory bootloader BOARD=$* $(CM_QEMU_ROW)
	@$(MAKE) --no-print-directory cortex-m-qemu-run BOARD=$* CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) $(CM_QEMU_ROW)
	@echo "$@: green"

## integration-test-cortex-m-wire: the tfwctl wire suite (hw-test) on QEMU mps2-an505 and mps2-an500, through a pty and a QMP reset
integration-test-cortex-m-wire:
	@$(foreach b,$(CM_QEMU_BOARDS),$(MAKE) --no-print-directory integration-test-cortex-m-wire-$(b) &&) true
	@echo "integration-test-cortex-m-wire: green"

$(addprefix integration-test-cortex-m-wire-,$(CM_QEMU_BOARDS)): integration-test-cortex-m-wire-%:
	@$(MAKE) --no-print-directory firmware BOARD=$* CRYPTO=$(CM_QEMU_TIER) SOFT_ID=$(CM_QEMU_SOFT_ID)
	@$(MAKE) --no-print-directory bootloader BOARD=$* $(CM_QEMU_ROW)
	@$(MAKE) --no-print-directory cortex-m-qemu-wire-run BOARD=$* CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) $(CM_QEMU_ROW)
	@$(if $(filter $*,$(CM_QEMU_STORE_BOARDS)),$(MAKE) --no-print-directory cortex-m-qemu-store-wire BOARD=$*,true)
	@$(if $(filter $*,$(CM_QEMU_AB_BOARDS)),$(MAKE) --no-print-directory cortex-m-qemu-ab-wire BOARD=$*,true)
	@$(if $(filter $*,$(CM_QEMU_SPI_BOARDS)),$(MAKE) --no-print-directory cortex-m-qemu-spi-wire BOARD=$*,true)
	@$(if $(filter $*,$(CM_QEMU_I2C_BOARDS)),$(MAKE) --no-print-directory cortex-m-qemu-i2c-wire BOARD=$*,true)
	@$(if $(filter $*,$(CM_QEMU_TONE_BOARDS)),$(MAKE) --no-print-directory cortex-m-qemu-tone-wire BOARD=$*,true)
	@$(if $(filter $*,$(CM_QEMU_PULSE_BOARDS)),$(MAKE) --no-print-directory cortex-m-qemu-pulse-wire BOARD=$*,true)
	@$(if $(filter $*,$(CM_QEMU_ONEWIRE_BOARDS)),$(MAKE) --no-print-directory cortex-m-qemu-onewire-wire BOARD=$*,true)
	@$(if $(filter $*,$(CM_QEMU_PWM_BOARDS)),$(MAKE) --no-print-directory cortex-m-qemu-pwm-wire BOARD=$*,true)
	@$(if $(filter $*,$(CM_QEMU_V3_BOARDS)),$(MAKE) --no-print-directory cortex-m-qemu-v3-wire BOARD=$*,true)
	@echo "$@: green"

# The store row's run, after the base row's, whose application it stages.
cortex-m-qemu-store-wire:
	@$(MAKE) --no-print-directory firmware BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) OTA_STAGE=1
	@$(MAKE) --no-print-directory bootloader BOARD=$(BOARD) $(CM_QEMU_STORE_ROW)
	@$(MAKE) --no-print-directory cortex-m-qemu-wire-run BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) OTA_STAGE=1 $(CM_QEMU_STORE_ROW) \
	   CM_QEMU_DIR=$(CM_QEMU_STORE_DIR) CM_QEMU_STAGED=$(TARGET)

# The A/B row's run, after the store row's.
cortex-m-qemu-ab-wire:
	@$(MAKE) --no-print-directory firmware BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) OTA_STAGE=1 BOOT_AB=1
	@$(MAKE) --no-print-directory bootloader BOARD=$(BOARD) $(CM_QEMU_AB_ROW)
	@$(MAKE) --no-print-directory cortex-m-qemu-wire-run BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) OTA_STAGE=1 $(CM_QEMU_AB_ROW) \
	   CM_QEMU_DIR=$(CM_QEMU_AB_DIR) CM_QEMU_AB=1

# The SPI row's run, after the A/B row's: the base row's tfw-boot and the SPI=1 application, every path under CM_QEMU_SPI_BUILD.
cortex-m-qemu-spi-wire:
	@$(MAKE) --no-print-directory firmware BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) SPI=1 BUILD_DIR=$(CM_QEMU_SPI_BUILD)
	@$(MAKE) --no-print-directory bootloader BOARD=$(BOARD) $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_SPI_BUILD)
	@$(MAKE) --no-print-directory cortex-m-qemu-wire-run BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) SPI=1 $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_SPI_BUILD) CM_QEMU_SPI=1

# The tone row's run, after the I2C row's: the base row's tfw-boot and the TONE=1 application, every path under CM_QEMU_TONE_BUILD.
cortex-m-qemu-tone-wire:
	@$(MAKE) --no-print-directory firmware BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) TONE=1 BUILD_DIR=$(CM_QEMU_TONE_BUILD)
	@$(MAKE) --no-print-directory bootloader BOARD=$(BOARD) $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_TONE_BUILD)
	@$(MAKE) --no-print-directory cortex-m-qemu-wire-run BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) TONE=1 $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_TONE_BUILD) CM_QEMU_TONE=1

# The PWM row's run: the base row's tfw-boot and the PWM=1 application, every path under CM_QEMU_PWM_BUILD.
cortex-m-qemu-pwm-wire:
	@$(MAKE) --no-print-directory firmware BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) PWM=1 BUILD_DIR=$(CM_QEMU_PWM_BUILD)
	@$(MAKE) --no-print-directory bootloader BOARD=$(BOARD) $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_PWM_BUILD)
	@$(MAKE) --no-print-directory cortex-m-qemu-wire-run BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) PWM=1 $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_PWM_BUILD) CM_QEMU_PWM=1

# The I2C row's run, after the SPI row's: the base row's tfw-boot and the I2C=1 application, every path under CM_QEMU_I2C_BUILD.
cortex-m-qemu-i2c-wire:
	@$(MAKE) --no-print-directory firmware BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) I2C=1 BUILD_DIR=$(CM_QEMU_I2C_BUILD)
	@$(MAKE) --no-print-directory bootloader BOARD=$(BOARD) $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_I2C_BUILD)
	@$(MAKE) --no-print-directory cortex-m-qemu-wire-run BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) I2C=1 $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_I2C_BUILD) CM_QEMU_I2C=1

# The PULSE row's run, after the tone row's: the base row's tfw-boot and the PULSE=1 application, every path under CM_QEMU_PULSE_BUILD.
cortex-m-qemu-pulse-wire:
	@$(MAKE) --no-print-directory firmware BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) PULSE=1 BUILD_DIR=$(CM_QEMU_PULSE_BUILD)
	@$(MAKE) --no-print-directory bootloader BOARD=$(BOARD) $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_PULSE_BUILD)
	@$(MAKE) --no-print-directory cortex-m-qemu-wire-run BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) PULSE=1 $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_PULSE_BUILD) CM_QEMU_PULSE=1

# The 1-Wire row's run, after the PULSE row's: the base row's tfw-boot and the ONEWIRE=1 application, every path under CM_QEMU_ONEWIRE_BUILD.
cortex-m-qemu-onewire-wire:
	@$(MAKE) --no-print-directory firmware BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) ONEWIRE=1 BUILD_DIR=$(CM_QEMU_ONEWIRE_BUILD)
	@$(MAKE) --no-print-directory bootloader BOARD=$(BOARD) $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_ONEWIRE_BUILD)
	@$(MAKE) --no-print-directory cortex-m-qemu-wire-run BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) ONEWIRE=1 $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_ONEWIRE_BUILD) CM_QEMU_ONEWIRE=1

# The version-3 row's run, after the PWM row's: the base row's tfw-boot and the ALIAS_UCCS_V3=1 application, every path under CM_QEMU_V3_BUILD.
cortex-m-qemu-v3-wire:
	@$(MAKE) --no-print-directory firmware BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) ALIAS_UCCS_V3=1 BUILD_DIR=$(CM_QEMU_V3_BUILD)
	@$(MAKE) --no-print-directory bootloader BOARD=$(BOARD) $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_V3_BUILD)
	@$(MAKE) --no-print-directory cortex-m-qemu-wire-run BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) ALIAS_UCCS_V3=1 $(CM_QEMU_ROW) BUILD_DIR=$(CM_QEMU_V3_BUILD) CM_QEMU_V3=1

# One OTA test against a boot qemu_wire_test.sh started for it, as it starts hw-test: PORT and HW_RESET are that boot's pty and QMP socket, STAGED the directory cm_image wrote the staged images and their authorizations into. The version-3 row's test takes the reference CoSWID make firmware wrote beside the image the boot runs.
CYCLE_TEST ?= TestQEMUOTACycle
cortex-m-qemu-cycle:
	@cd $(SDK_DIR) && TFW_HW_PORT=$(PORT) TFW_HW_BOARD=$(BOARD) TFW_HW_RESET='$(HW_RESET)' \
	   TFW_QEMU_STAGED=$(abspath $(STAGED)) TFW_QEMU_FAULTFRAME=$(CM_FAULTFRAME_AT) \
	   $(if $(filter 1,$(CM_QEMU_V3)),TFW_QEMU_REFERENCE=$(abspath $(TARGET).coswid)) \
	   $(GO) test -count=1$(call go-tags,-tags,qemu) -p 1 -run '^$(CYCLE_TEST)$$' ./cmd/tfwctl

# The runs themselves, recursive so BOARD is the Cortex-M board's and every path below (TARGET, BOOT_TARGET, the toolchain) is that board's.
cm-qemu-hsm = $(if $(filter 1soft,$(HSM)$(CRYPTO)),hsm)
cortex-m-qemu-run: cortex-m-qemu-image $(if $(cm-qemu-hsm),$(CM_QEMU_DIR)/hsm_sets)
	@$(if $(cm-qemu-hsm),$(CM_QEMU_DIR)/hsm_sets $(CM_QEMU_DIR),true)
	@cd test/integration/esp32 && $(GO) build$(call go-tags,-tags) -o $(abspath $(CM_QEMU_DIR))/wirecheck ./wirecheck
	@test/integration/cortex-m/qemu_test.sh $(CM_QEMU_DIR) $(QEMU_MACHINE) $(CM_QEMU_BOARD_ID.$(BOARD)) $(CM_QEMU_TIER_ID) $(cm-qemu-hsm)

# hw-test is a sub-make the script starts, with the board's BOARD, once it knows the pty; MAKE is passed so it is this make.
cortex-m-qemu-wire-run: cortex-m-qemu-image
	@command -v python3 >/dev/null || { \
	   echo "$@: python3 is not on PATH: qmp_pty.py reads the pty's path over QMP"; exit 1; }
	@MAKE='$(MAKE)' QEMU_RAM='$(RAM_BASE) $(RAM_BUDGET)' QEMU_UART='$(QEMU_UART)' \
	   QEMU_ELF='$(abspath $(TARGET).elf)' test/integration/cortex-m/qemu_wire_test.sh $(CM_QEMU_DIR) $(QEMU_MACHINE) $(BOARD) \
	   $(if $(filter 1,$(CM_QEMU_AB)),ab,$(if $(CM_QEMU_STAGED),store,$(if $(filter 1,$(CM_QEMU_SPI)),spi,$(if $(filter 1,$(CM_QEMU_I2C)),i2c,$(if $(filter 1,$(CM_QEMU_TONE)),tone,$(if $(filter 1,$(CM_QEMU_PWM)),pwm,$(if $(filter 1,$(CM_QEMU_ONEWIRE)),onewire,$(if $(filter 1,$(CM_QEMU_PULSE)),pulse,$(if $(filter 1,$(CM_QEMU_V3)),v3)))))))))

# The signed image both runs boot.
cortex-m-qemu-image: $(CM_QEMU_DIR)/cm_image
	@if [ "$(ARCH)" != cortex-m ]; then \
	   echo "$@: $(BOARD) is ARCH $(ARCH); run make integration-test-cortex-m"; exit 1; fi
	@if [ -z "$(CM_QEMU_BOARD_ID.$(BOARD))" ]; then \
	   echo "$@: $(BOARD) has no CM_QEMU_BOARD_ID.$(BOARD) literal in mk/arch/cortex-m-targets.mk"; exit 1; fi
	@command -v qemu-system-arm >/dev/null || { \
	   echo "$@: qemu-system-arm is not on PATH: install the Debian package qemu-system-arm"; \
	   echo "  (docker/packages.txt; the CI image has it)"; exit 1; }
	@$(ARCH_OBJCOPY) -O binary $(BOOT_TARGET).elf $(CM_QEMU_DIR)/tfw-boot.bin
	@$(ARCH_NM) $(BOOT_TARGET).elf > $(CM_QEMU_DIR)/tfw-boot.nm
	@$(ARCH_OBJCOPY) -O binary $(TARGET).elf $(CM_QEMU_DIR)/trusted-firmware.bin
	@$(if $(cm-qemu-staged),$(ARCH_OBJCOPY) -O binary $(cm-qemu-staged).elf $(CM_QEMU_DIR)/staged-app.bin,true)
	@$(CM_QEMU_DIR)/cm_image $(CM_QEMU_DIR)/tfw-boot.bin $(CM_QEMU_DIR)/tfw-boot.nm \
	   $(CM_QEMU_DIR)/trusted-firmware.bin $(CM_QEMU_DIR) \
	   $(if $(cm-qemu-staged),$(CM_QEMU_DIR)/staged-app.bin) $(if $(filter 1,$(CM_QEMU_AB)),ab)

# The application cortex-m-qemu-image signs for staging, if any.
cm-qemu-staged = $(if $(filter 1,$(CM_QEMU_AB)),$(TARGET),$(CM_QEMU_STAGED))

# The signer and jig, for the host, with the board's profile compiled in: the addresses it signs for and writes into addrs.env are the board's.
$(CM_QEMU_DIR)/cm_image: test/integration/cortex-m/cm_image.c boot/boot_image.c boot/boot_platform.c boot/boot_cose.c \
        src/crypto/sha256.c src/crypto/deviceid_p256.c src/core/secure_zero.c \
        src/proto/crc16.c src/proto/crc16_update.c $(BOOT_INT_DIR)/uECC.o
	@mkdir -p $(CM_QEMU_DIR)
	@$(HOST_CC) -std=c11 -g -O1 -Wall -Wextra -Werror -Wconversion -Wshadow \
	   -Iinclude -Isrc -Isrc/proto -Isrc/crypto -Iboot -Isrc/third_party/micro-ecc $(UECC_DEFS) \
	   -I$(HAL_DIR) -I$(BOARD_DIR) -DTFW_BOARD_HEADER='"board_profile.h"' $(BOARD_DEFS) \
	   -DTFW_IMAGE_FLAGS='$(IMAGE_FLAGS)u' -o $@ $^
	@echo "built $@"

## cortex-m-dk-image: the signed soft-tier bench set, with its unprovisioned boot, each checked against the build (BOARD=stm32h573i-dk, frdm-mcxn947 or rp2350-pico2w)
CM_DK_BOARDS := stm32h573i-dk nucleo-h563zi frdm-mcxn947 rp2350-pico2w
# The boards bench-flash writes a set to, each with its profile's CM_FLASH_TOOL.
CM_BENCH_BOARDS := stm32h573i-dk nucleo-h563zi frdm-mcxn947 rp2350-pico2w
CM_DK_DIR    := $(BOOT_INT_DIR)/bench
CM_DK_DEFS   := -DTFW_CM_LOAD_APP_AT=TFW_APP_REGION_BASE -DTFW_CM_LOAD_PLATFORM_AT=TFW_CM_PLATFORM_BASE \
                -DTFW_OTA_STORE_STAGE_LEN=0x020000ul

cortex-m-dk-image:
	@if [ -z "$(filter $(BOARD),$(CM_DK_BOARDS))" ]; then \
	   echo "$@: BOARD=$(BOARD) is not one of $(CM_DK_BOARDS); a QEMU board runs cortex-m-qemu-image"; exit 1; fi
	@$(MAKE) --no-print-directory firmware BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) SOFT_ID=$(CM_QEMU_SOFT_ID)
	@$(MAKE) --no-print-directory bootloader BOARD=$(BOARD) $(CM_QEMU_ROW)
	@$(MAKE) --no-print-directory cortex-m-dk-sign BOARD=$(BOARD) CRYPTO=$(CM_QEMU_TIER) \
	   SOFT_ID=$(CM_QEMU_SOFT_ID) $(CM_QEMU_ROW)

# The signing step, recursive so TARGET and BOOT_TARGET are the board's.
cortex-m-dk-sign: $(CM_DK_DIR)/cm_image
	@$(ARCH_OBJCOPY) -O binary $(BOOT_TARGET).elf $(CM_DK_DIR)/tfw-boot.bin
	@$(ARCH_NM) $(BOOT_TARGET).elf > $(CM_DK_DIR)/tfw-boot.nm
	@$(ARCH_OBJCOPY) -O binary $(TARGET).elf $(CM_DK_DIR)/trusted-firmware.bin
	@$(MAKE) --no-print-directory cm-dk-set

# The set from the two raw images and the nm listing in CM_DK_DIR: signed, packed, then checked. No cross compiler: scripts/test_cortex_m_dk_set.py runs it on small blobs.
cm-dk-set: $(CM_DK_DIR)/cm_image
	@$(CM_DK_DIR)/cm_image $(CM_DK_DIR)/tfw-boot.bin $(CM_DK_DIR)/tfw-boot.nm \
	   $(CM_DK_DIR)/trusted-firmware.bin $(CM_DK_DIR)
	@$(call cm-dk-pack,boot.bin,bench.hex)
	@$(call cm-dk-pack,boot-unprovisioned.bin,bench-unprovisioned.hex)
	@$(MAKE) --no-print-directory cm-dk-verify
	@echo "$(BOARD): bench set in $(CM_DK_DIR) (bench.hex, bench-unprovisioned.hex)"

# The packed set against the build it was made from, a changed byte refused: each HEX split as bench-flash splits it, then its parts held by cm_image verify.
cm-dk-verify: $(CM_DK_DIR)/cm_image
	@$(call cm-dk-verify-hex,bench.hex,$(CM_DK_DIR)/addrs.env)
	@$(call cm-dk-verify-hex,bench-unprovisioned.hex)
	@echo "$(BOARD): bench.hex and bench-unprovisioned.hex are the build's, signed for this board"
cm-dk-verify-hex = d=$(CM_DK_DIR); mkdir -p "$$d/verify" && \
	python3 -B scripts/fwhash.py $(foreach p,$(call cm_bench_parts,$(CM_BENCH_PLATFORM),$(CM_BENCH_SECTOR)),--part \
	   $(p):"$$d/verify/$(call cm_bench_word,$(p),1).bin") --keep-out $(CM_BENCH_KEEP_OUT) --sector $(CM_BENCH_SECTOR) \
	   "$$d/$(1)" > /dev/null && \
	"$$d/cm_image" verify "$$d/tfw-boot.bin" "$$d/tfw-boot.nm" "$$d/trusted-firmware.bin" "$$d/verify" $(2) || \
	{ echo "$@: $(1) is not a set of $(BOARD) this build made" >&2; exit 1; }

# One Intel HEX of a boot, app.bin and platform.bin at addrs.env's addresses: each blob converted on its own, their end-of-file records dropped, one added.
cm-dk-pack = d=$(CM_DK_DIR); . $$d/addrs.env || exit 1; \
	{ keep=1; for p in "$(1) $$BOOT_AT" "app.bin $$APP_AT" "platform.bin $$PLATFORM_AT"; do \
	    set -- $$p; $(ARCH_OBJCOPY) -I binary -O ihex --change-addresses $$2 $$d/$$1 $$d/part.hex || exit 1; \
	    if [ $$keep = 1 ]; then grep -v '^:00000001FF' $$d/part.hex; \
	    else grep -v -e '^:00000001FF' -e '^:0400000[35]' $$d/part.hex; fi; keep=0; \
	    done; echo ':00000001FF'; } > $$d/$(2).tmp && \
	mv $$d/$(2).tmp $$d/$(2) && rm -f $$d/part.hex && $(call cm-dk-hex-check,$$d/$(2))

cm-dk-hex-check = s=$$(grep -c '^:0400000[35]' $(1)); e=$$(grep -c '^:00000001FF' $(1)); \
	if [ "$$s" != 1 ] || [ "$$e" != 1 ]; then \
	  echo "$(1): $$s start-address and $$e end-of-file records, want 1 and 1"; exit 1; fi

# The packer on three small blobs with the host objcopy, no board image: the packed HEX carries one start-address record and one end-of-file record.
cm-dk-pack-test: CM_DK_DIR = $(BUILD_DIR)/cm-dk-pack-test
cm-dk-pack-test: ARCH_OBJCOPY = $(or $(CM_DK_TEST_OBJCOPY),objcopy)
cm-dk-pack-test:
	@rm -rf $(CM_DK_DIR) && mkdir -p $(CM_DK_DIR)
	@printf 'BOOT_AT=0x08000000\nAPP_AT=0x08008000\nPLATFORM_AT=0x080FE000\n' > $(CM_DK_DIR)/addrs.env
	@for f in boot.bin app.bin platform.bin; do printf '%s-0123456789' $$f > $(CM_DK_DIR)/$$f; done
	@$(call cm-dk-pack,boot.bin,bench.hex)
	@echo "cm-dk-pack-test: one start-address and one end-of-file record"
	@rm -rf $(CM_DK_DIR)

## bench-flash: write the packed bench set cortex-m-dk-image left with the board's write tool (a debug probe, or picotool over USB), its boot, application and platform block each on its own, the user EEPROM left as it was (needs a board-record; BENCH_FLASH_HEX picks the hex)
# The set is one HEX of three parts, which boot-flash refuses past BOOT_SECTION. fwhash.py reads it once and splits it (review of #1727): every record in the boot region [BOOT_BASE, + BOOT_SECTION), the slot [APP_BASE, + FWHASH_SIZE) or the platform block [TFW_CM_PLATFORM_BASE, + TFW_CM_PLATFORM_SIZE), each part at its region's base, no region reaching the user EEPROM, every region whole sectors (TFW_CM_PLATFORM_SIZE, the one-sector block, scripts/test_cortex_m_flash.py holds it to the flash driver's sector), or nothing is written. Each part is then written, read back and compared on its own: no byte between them reaches the probe, so the probe's sector erase never touches the user EEPROM. The record and probe checks are boot-flash's.
BENCH_FLASH_HEX ?= $(CM_DK_DIR)/bench.hex
bench-flash: $(BENCH_FLASH_HEX)
	@$(if $(filter $(BOARD),$(CM_BENCH_BOARDS)),$(if $(strip $(CM_FLASH_GATED_WHY)),$(ARCH_CM_GATED),$(if \
	   $(CM_FLASH_TOOL),$(cm_write_bench),$(ARCH_CM_NOFLASH))),echo \
	   "$@: BOARD=$(BOARD) is not one of $(CM_BENCH_BOARDS)" >&2; exit 1)

# $(call cm_profile,MACRO): MACRO of the board's board_profile.h under BOARD_DEFS, the one definition, in decimal; empty if the host preprocessor cannot read it as a number (an undefined MACRO is left a name, which the case refuses).
cm_profile = $(shell printf '%s\n' '$(1)' | $(CC) -E -P -x c -include $(BOARD_DIR)/board_profile.h $(BOARD_DEFS) - 2>/dev/null | \
  tr -d 'uUlL' | while IFS= read -r l; do case "$$l" in (''|*[!0-9A-Fa-fxX\ \(\)+*-]*) ;; (*) echo "$$(( $$l ))";; esac; done)
CM_BENCH_PLATFORM = $(call cm_addr,$(call cm_profile,TFW_CM_PLATFORM_BASE))
CM_BENCH_SECTOR   = $(call cm_profile,TFW_CM_PLATFORM_SIZE)
CM_BENCH_KEEP_OUT = $(call cm_addr,$(call cm_profile,TFW_CM_USER_EE_BASE)):$(call cm_profile,TFW_CM_USER_EE_SIZE)
# Each part as NAME:ADDR:SIZE, ADDR in cm_addr's one spelling for the split, the write and the read-back.
cm_bench_parts = boot:$(call cm_addr,$(BOOT_BASE)):$(BOOT_SECTION) app:$(call cm_addr,$(APP_BASE)):$(FWHASH_SIZE) \
  platform:$(1):$(2)
cm_bench_word = $(word $(2),$(subst :, ,$(1)))
cm_write_bench = $(call cm_write_bench_at,$(call cm_bench_parts,$(CM_BENCH_PLATFORM),$(CM_BENCH_SECTOR)),$(CM_BENCH_KEEP_OUT),$(CM_BENCH_SECTOR))
cm_write_bench_at = \
  case '$(1) $(2) $(3)' in (*::*|*:\ *|*:|*' ') \
    echo "$@: REFUSED. $(BOARD)'s platform block or user EEPROM is not readable from $(BOARD_DIR)/board_profile.h with $(CC): nothing written" >&2; exit 1;; esac; \
  d=$$(mktemp -d "$(basename $<).flash.XXXXXX") || { echo "$@: cannot create a directory beside $<" >&2; exit 1; }; \
  trap 'rm -rf "$$d"' EXIT; \
  python3 -B scripts/fwhash.py $(foreach p,$(1),--part $(p):"$$d/$(call cm_bench_word,$(p),1).bin") \
    --keep-out $(2) --sector $(3) $< > /dev/null || \
    { echo "$@: $< is not a whole bench set of $(BOARD): nothing written" >&2; exit 1; }; \
  $(CM_PROBE_CHECK); \
  $(CM_RECORD_GUARD); \
  $(foreach p,$(1),$(call cm_write_verify,"$$d/$(call cm_bench_word,$(p),1).bin",$(call cm_bench_word,$(p),2));) \
  echo "$@: $(BOARD) has the boot, application and platform block of $< at their bases, each read back equal; the user EEPROM is left as it was"

# The signer for the DK: cm_image's sources, with CM_DK_DEFS added to the board's BOARD_DEFS, in a directory of its own.
$(CM_DK_DIR)/cm_image: test/integration/cortex-m/cm_image.c boot/boot_image.c boot/boot_platform.c boot/boot_cose.c \
        src/crypto/sha256.c src/crypto/deviceid_p256.c src/core/secure_zero.c \
        src/proto/crc16.c src/proto/crc16_update.c $(BOOT_INT_DIR)/uECC.o
	@mkdir -p $(CM_DK_DIR)
	@$(HOST_CC) -std=c11 -g -O1 -Wall -Wextra -Werror -Wconversion -Wshadow \
	   -Iinclude -Isrc -Isrc/proto -Isrc/crypto -Iboot -Isrc/third_party/micro-ecc $(UECC_DEFS) \
	   -I$(HAL_DIR) -I$(BOARD_DIR) -DTFW_BOARD_HEADER='"board_profile.h"' $(BOARD_DEFS) $(CM_DK_DEFS) \
	   -DTFW_IMAGE_FLAGS='$(IMAGE_FLAGS)u' -o $@ $^
	@echo "built $@"

# The tamper-response cases' policy sets (test/integration/cortex-m/hsm_sets.c), signed by the build's SUIT emitter with the same host micro-ecc object.
$(CM_QEMU_DIR)/hsm_sets: test/integration/cortex-m/hsm_sets.c tools/suit-emit/emit.c \
        src/crypto/sha256.c $(BOOT_INT_DIR)/uECC.o
	@mkdir -p $(CM_QEMU_DIR)
	@$(HOST_CC) -std=c11 -g -O1 -Wall -Wextra -Werror -Wconversion -Wshadow \
	   -Iinclude -Isrc -Isrc/crypto -Itools/suit-emit -Isrc/third_party/micro-ecc $(UECC_DEFS) \
	   -o $@ $^
	@echo "built $@"
# The headers the signers and the sets read, written by mk/ccdeps.sh ($(HOST_CC)).
-include $(CM_QEMU_DIR)/cm_image.d $(CM_DK_DIR)/cm_image.d $(CM_QEMU_DIR)/hsm_sets.d

# TZ=1: the TrustZone-M split, a -mcmse secure image with its NSC veneer import library and a non-secure image linked against it, for boards whose profile.mk names TZ_MAP.
TZ_DIR      = $(BUILD_DIR)/tz/$(BOARD)
TZ_SRC     := src/hal/cortex-m/tz
TZ_CFLAGS   = -mcpu=$(CPU) -mthumb -mfloat-abi=soft -std=c11 -Os -g -ffreestanding \
              -Wall -Wextra -Werror -Wconversion -Wshadow \
              -include $(TZ_MAP) -Iinclude -I$(TZ_SRC)
TZ_LDFLAGS  = -nostdlib -nostartfiles -Wl,--no-warn-rwx-segments
TZ_S_SRCS   = $(TZ_SRC)/tz_s_main.c $(TZ_SRC)/tz_veneer.c $(TZ_SRC)/tz_regions.c $(TZ_SOC_SRCS)
TZ_NS_SRCS  = $(TZ_SRC)/tz_ns_main.c
TZ_HDRS    := $(wildcard $(TZ_SRC)/*.h) include/tfw/tz_s_api.h

# The split images do not measure themselves, so they cannot carry version 3's
# claims set: tz-firmware and tz-size-check are callable without TZ=1, which
# mk/firmware.mk refuses with it, so their guard refuses ALIAS_UCCS_V3=1 too,
# where make expands its recipe (also under make -n; review #1645 round 7).
tz-guard:
	$(if $(filter 1,$(ALIAS_UCCS_V3)),$(error tz-firmware: ALIAS_UCCS_V3=1: the TZ split build does not measure its own secure and non-secure images yet, so its claims set would name a measurement and tag-id of no image it ships; build it without ALIAS_UCCS_V3=1))
	@if [ -z "$(TZ_MAP)" ]; then \
	   echo "TZ=1: $(BOARD) has no TZ_MAP in its profile.mk (mps2-an505 and nucleo-h563zi have)"; exit 1; fi

# The linker scripts, through the C preprocessor with the board's map.
$(TZ_DIR)/%.ld: mk/arch/cortex-m/%.ld $(TZ_MAP)
	@mkdir -p $(@D)
	@$(ARCH_CC) -E -P -x c -include $(TZ_MAP) $< -o $@

$(TZ_DIR)/tz_s.elf: $(TZ_S_SRCS) $(TZ_HDRS) $(TZ_MAP) $(TZ_DIR)/tz_s.ld
	@$(ARCH_CC) $(TZ_CFLAGS) -mcmse $(TZ_LDFLAGS) -T $(TZ_DIR)/tz_s.ld \
	   -Wl,--section-start=.gnu.sgstubs=$$(echo TZ_NSC_BASE | $(ARCH_CC) -E -P -x c -include $(TZ_MAP) -) \
	   -Wl,--cmse-implib -Wl,--out-implib=$(TZ_DIR)/tz_s_veneers.o \
	   -o $@ $(TZ_S_SRCS) -lgcc
	@echo "built $@"

# Written by the secure link above.
$(TZ_DIR)/tz_s_veneers.o: $(TZ_DIR)/tz_s.elf
	@test -f $@

$(TZ_DIR)/tz_ns.elf: $(TZ_NS_SRCS) $(TZ_HDRS) $(TZ_MAP) $(TZ_DIR)/tz_ns.ld $(TZ_DIR)/tz_s_veneers.o
	@$(ARCH_CC) $(TZ_CFLAGS) $(TZ_LDFLAGS) -Wl,--gc-sections -ffunction-sections -T $(TZ_DIR)/tz_ns.ld \
	   -o $@ $(TZ_NS_SRCS) $(TZ_DIR)/tz_s_veneers.o -lgcc
	@echo "built $@"

## tz-firmware: TZ=1 boards (mps2-an505, nucleo-h563zi): the secure image, its veneer import library and the non-secure image, size-checked
tz-firmware: tz-guard
	@$(MAKE) --no-print-directory tz-size-check

# Each image against its regions in the board's map: code (load end), the NSC region's veneers (secure image), RAM (.data and .bss). An image whose symbols cannot all be read fails; tz_ns has no NSC region.
tz-size-check: tz-guard $(TZ_DIR)/tz_s.elf $(TZ_DIR)/tz_ns.elf
	@fail=0; for img in tz_s tz_ns; do \
	   tz_code_used=; tz_code_size=; tz_nsc_used=; tz_nsc_size=; tz_ram_used=; tz_ram_size=; \
	   if [ "$$img" = tz_ns ]; then tz_nsc_used=0; tz_nsc_size=0; fi; \
	   syms=$$($(ARCH_NM) $(TZ_DIR)/$$img.elf) || { echo "tz-size-check: cannot measure $$img: $(ARCH_NM) failed"; fail=1; continue; }; \
	   eval "$$(printf '%s\n' "$$syms" | awk '$$3 ~ /^__tz_(code|ram|nsc)_(used|size)$$/ { print substr($$3, 3) "=$$((0x" $$1 "))" }')"; \
	   if [ -z "$$tz_code_used" ] || [ -z "$$tz_code_size" ] || [ -z "$$tz_nsc_used" ] || [ -z "$$tz_nsc_size" ] || \
	      [ -z "$$tz_ram_used" ] || [ -z "$$tz_ram_size" ]; then echo "tz-size-check: cannot measure $$img: a __tz_ symbol is missing"; fail=1; continue; fi; \
	   printf '%-14s %-5s code %6d / %-6d nsc %4d / %-4d ram %6d / %-6d\n' "$(BOARD)" "$$img" \
	     "$$tz_code_used" "$$tz_code_size" "$$tz_nsc_used" "$$tz_nsc_size" "$$tz_ram_used" "$$tz_ram_size"; \
	   if [ "$$tz_code_used" -gt "$$tz_code_size" ] || [ "$$tz_nsc_used" -gt "$$tz_nsc_size" ] || \
	      [ "$$tz_ram_used" -gt "$$tz_ram_size" ]; then echo "TZ BUDGET EXCEEDED for $(BOARD) $$img"; fail=1; fi; \
	 done; exit $$fail

## integration-test-cortex-m-tz: QEMU mps2-an505, TZ=1: the secure image sets up the SAU and enters the non-secure image, which calls tfw_s_version through its NSC veneer; a non-secure read of secure SRAM is a SecureFault the secure handler reports
integration-test-cortex-m-tz:
	@$(MAKE) --no-print-directory cortex-m-qemu-tz-run BOARD=mps2-an505 TZ=1
	@echo "$@: green"

cortex-m-qemu-tz-run: tz-firmware
	@command -v qemu-system-arm >/dev/null || { \
	   echo "$@: qemu-system-arm is not on PATH: install the Debian package qemu-system-arm"; exit 1; }
	@$(ARCH_OBJCOPY) -O binary $(TZ_DIR)/tz_s.elf $(TZ_DIR)/tz_s.bin
	@$(ARCH_OBJCOPY) -O binary $(TZ_DIR)/tz_ns.elf $(TZ_DIR)/tz_ns.bin
	@sym() { $(ARCH_NM) $(TZ_DIR)/$$1.elf | awk -v s="$$2" '$$3 == s { print "0x" $$1 }'; }; \
	 test/integration/cortex-m/qemu_tz_test.sh $(TZ_DIR) $(QEMU_MACHINE) \
	   "$$(sym tz_s __tz_load)" "$$(sym tz_ns __tz_load)" "$$(sym tz_ns __tz_s_ram)"

.PHONY: tz-guard tz-firmware tz-size-check integration-test-cortex-m-tz cortex-m-qemu-tz-run

# TF-M boards, whose profile.mk names TFM_PLATFORM (row #608): scripts/tfm-build.sh fetches TF-M at scripts/tfm-pins.sh's pins into TFM_WORK, which must be outside the tree, and builds BL2 and the secure image with the DICE partition (src/tz/tfm), then checks the secure image's symbols.
TFM_WORK ?= /tmp/tfm-build/$(BOARD)
# ALIAS_UCCS_V3=1 has the secure partition mint version 3's claims set for this board, the secure image as its
# layer "s", and writes the secure image's reference CoSWID beside it, TFM_WORK/build/bin/tfm_s.coswid (#1555).
TFM_SECURE_V3 = $(if $(filter 1,$(ALIAS_UCCS_V3)),--uccs-v3 "$(BOARD)")
tfm-secure tfm-secure-dev: export TFW_ALIAS_V3_VERSION = $(value VERSION)

# The non-secure images a board builds against the TF-M build just made, TFM_NS_ROWS in its profile.mk, a row's settings separated by commas as in BOARD_ROWS: nothing for a board that names none.
# What they take from the secure side, TFM_NS_NEEDS, is checked first (scripts/tfm-ns-needs.py), then make tfm-ns-image builds, size-checks and signs each row in a directory of its own, TFM_WORK/tfw-ns-<row>: TFM_NS_OUT holds the image the bench flashes.
# A recipe names this variable and not $(MAKE), so make -n prints it and does not run it without a TF-M build.
TFM_NS_ROWS_BUILD = set -e; if [ -n "$(strip $(TFM_NS_ROWS))" ]; then \
  python3 -B scripts/tfm-ns-needs.py "$(TFM_PLATFORM)" "$(TFM_WORK)" $(TFM_NS_NEEDS); \
  for r in $(TFM_NS_ROWS); do \
    echo "$@: the non-secure image with $$r"; \
    $(MAKE) --no-print-directory tfm-ns-image BOARD=$(BOARD) TFM_WORK="$(TFM_WORK)" $${r//,/ } TFM_NS_OUT="$(TFM_WORK)/tfw-ns-$$r"; \
  done; fi

## tfm-secure: never run, generated names and the dead-code link assumption unverified; TF-M boards (stm32h573i-dk): TF-M v2.3.1's BL2 and secure image with the DICE partition, Initial Attestation closed to the non-secure side and no dummy provisioning data, built in TFM_WORK (default /tmp/tfm-build/BOARD), then the board's TFM_NS_ROWS, each built, size-checked and signed in TFM_WORK/tfw-ns-<row>; needs the network
tfm-secure:
	@if [ -z "$(TFM_PLATFORM)" ]; then \
	   echo "tfm-secure: $(BOARD) has no TFM_PLATFORM in its profile.mk (stm32h573i-dk has)"; exit 1; fi
	@scripts/tfm-build.sh $(TFM_SECURE_V3) "$(TFM_PLATFORM)" "$(TFM_WORK)"
	@$(TFM_NS_ROWS_BUILD)

## tfm-secure-dev: never run, generated names and the dead-code link assumption unverified; as tfm-secure, but a development image, never for a shipped board, where the DICE partition runs on fixed test inputs and TF-M on its dummy provisioning data (scripts/tfm-build.sh --dev-inputs)
tfm-secure-dev:
	@if [ -z "$(TFM_PLATFORM)" ]; then \
	   echo "tfm-secure-dev: $(BOARD) has no TFM_PLATFORM in its profile.mk (stm32h573i-dk has)"; exit 1; fi
	@scripts/tfm-build.sh --dev-inputs $(TFM_SECURE_V3) "$(TFM_PLATFORM)" "$(TFM_WORK)"
	@$(TFM_NS_ROWS_BUILD)

# Our firmware as TF-M's non-secure image (#608 slice 9), from the TF-M build make tfm-secure left in TFM_WORK: the application links with TFM_NS=1 at the build's non-secure region (scripts/tfm-ns-layout.sh), against its installed interface (TFM_API_NS) and psa_call, and is signed for BL2's non-secure slot by TF-M's own wrapper with the checkout's non-secure key, the arguments test/tfm/ns_dice_smoke signs with. That key is TF-M's public development key (plan Q8): never a provisioned one.
TFM_API_NS          ?= $(TFM_WORK)/build/api_ns
TFM_NS_OUT          ?= $(TFM_WORK)/tfw-ns
TFM_NS_API_SRCS     ?= $(TFM_API_NS)/interface/src/tfm_tz_psa_ns_api.c \
                       $(TFM_API_NS)/interface/src/os_wrapper/tfm_ns_interface_bare_metal.c
TFM_NS_VENEERS      ?= $(TFM_API_NS)/interface/lib/s_veneers.o
TFM_PYTHON          ?= $(TFM_WORK)/venv/bin/python

# Under ALIAS_UCCS_V3=1 each signed non-secure image has a reference CoSWID of its own (#1555): its tag-id and version from
# the header its build wrote ($(TFM_NS_ID_H), beside the unsigned image), "fw" the hash MCUboot's signer put in it, and "app"
# the digest the application names. $(call TFM_NS_REFERENCE,DIR,SIGNED,OUT): shell, DIR holding that header; no other build writes one.
TFM_NS_ID_H = tfw_ns_id.h
TFM_NS_REFERENCE = $(if $(filter 1,$(ALIAS_UCCS_V3)),$(REF_COSWID) --from-header "$(1)/$(TFM_NS_ID_H)" --signed-image "fw=$(2)" \
  $(if $(APP_NAME),--layer "app=$$TFW_APP_EVIDENCE_REF") --out "$(3)",:)
tfm-ns-image tfm-ota-image: export TFW_APP_EVIDENCE_REF = $(APP_EVIDENCE_REF)

# The unsigned non-secure image, $(TFM_NS_OUT)/tfw_ns.bin: what tfm-ns-image signs to be flashed and tfm-ota-image signs to be downloaded.
tfm-ns-bin:
	@[ -n "$(TFM_IDENTITY_SRCS)" ] || { echo "$@: $(BOARD) has no TFM_IDENTITY_SRCS in its profile.mk (mps2-an505 has)"; exit 1; }
	@$(if $(and $(filter 1,$(ALIAS_UCCS_V3)),$(APP_NAME),$(if $(strip $(APP_EVIDENCE_REF)),,1)),echo "$@: $(APP_NAME) names no APP_EVIDENCE_REF in its app.mk: no reference for its app layer"; exit 1,:)
	@set -e; layout=$$(scripts/tfm-ns-layout.sh "$(TFM_WORK)"); \
	 for kv in $$layout; do case "$$kv" in NS_*=0x*) eval "$$kv" ;; *) echo "$@: $$kv"; exit 1 ;; esac; done; \
	 if [ $$(( NS_CODE_SIZE )) -lt $(FLASH_BUDGET) ]; then \
	   echo "$@: TF-M's non-secure code region ($$NS_CODE_SIZE) is smaller than FLASH_BUDGET ($(FLASH_BUDGET))"; exit 1; fi; \
	 echo "$@: non-secure code at $$NS_CODE_START ($$NS_CODE_SIZE), data at $$NS_DATA_START ($$NS_DATA_SIZE)"; \
	 mkdir -p "$(TFM_NS_OUT)"; libs="$(TFM_NS_VENEERS)"; \
	 for s in $(TFM_NS_API_SRCS); do o="$(TFM_NS_OUT)/$$(basename "$$s" .c).o"; \
	   $(ARCH_CC) $(ARCH_MACH_CFLAGS) -Os -I"$(TFM_API_NS)/interface/include" -c "$$s" -o "$$o"; libs="$$libs $$o"; done; \
	 set -- BOARD=$(BOARD) TFM_NS=1 TFM_NS_INCLUDE="$(TFM_API_NS)/interface/include" TFM_NS_LIBS="$$libs" \
	   TFM_NS_CODE_START=$$NS_CODE_START TFM_NS_CODE_SIZE=$$NS_CODE_SIZE \
	   TFM_NS_DATA_START=$$NS_DATA_START TFM_NS_DATA_SIZE=$$NS_DATA_SIZE; \
	 $(MAKE) --no-print-directory firmware "$$@"; \
	 target=$$($(MAKE) -s --no-print-directory tfm-ns-target "$$@"); \
	 $(if $(filter 1,$(ALIAS_UCCS_V3)),cp "$$(dirname "$$target")/alias-v3/alias_v3_id.h" "$(TFM_NS_OUT)/$(TFM_NS_ID_H)";) \
	 $(ARCH_OBJCOPY) -O binary "$$target.elf" "$(TFM_NS_OUT)/tfw_ns.bin"

TFM_NS_SIGN = TFM_PYTHON="$(TFM_PYTHON)" IMAGE_VERSION="$(IMAGE_VERSION)" scripts/tfm-ns-sign.sh

## tfm-ns-image: never run; mps2-an505: our firmware linked (TFM_NS=1) at TFM_WORK's TF-M build's non-secure region and signed for BL2's non-secure slot with TF-M's development key, written to TFM_WORK/tfw-ns/tfw_ns_signed.bin; IMAGE_VERSION=<n> is its version and security counter, by default the TF-M build's
tfm-ns-image: tfm-ns-bin
	@set -e; out="$(TFM_NS_OUT)"; rm -f "$${out:?}/tfw_ns.coswid"; \
	 $(TFM_NS_SIGN) "$(TFM_WORK)" "$(TFM_NS_OUT)/tfw_ns.bin" "$(TFM_NS_OUT)/tfw_ns_signed.bin"; \
	 $(call TFM_NS_REFERENCE,$(TFM_NS_OUT),$(TFM_NS_OUT)/tfw_ns_signed.bin,$(TFM_NS_OUT)/tfw_ns.coswid); \
	 echo "tfm-ns-image: $(TFM_NS_OUT)/tfw_ns_signed.bin (signed with the build's development non-secure key, scripts/tfm-ns-sign.sh)"; \
	 sha256sum "$(TFM_NS_OUT)/tfw_ns_signed.bin"

# The image's path without its suffix, for tfm-ns-image: mk/firmware.mk's TARGET under the same variables.
tfm-ns-target:
	@echo "$(TARGET)"

# The update image of a board that names TFM_OTA_SRCS: MCUboot's signed image as the image of an ordinary OTA stream, with the SUIT envelope and trailer v1 over all of it (mk/suit.mk's tools).
# Two runs, because the signatures are made elsewhere. The first builds and signs the image and writes the two spans; the second, given both signatures, seals that same image.
# It is not built or signed again there: neither is known to give the same bytes twice, and a signature covers one image. The second run makes both spans again from the image
# and IMAGE_VERSION and stops if either differs from the first run's.
# Each run works in a directory of its own, so another run in this TFM_WORK changes nothing under it. The first run removes the published set before it builds and links each file
# into place only where there is none (the trailer's span last): two first runs at once end with one refused, and a set mixed from two runs is refused by the second run's comparison.
# The spans end in .tbs, so `make bench-sign SUIT_OUT=<span without .tbs>` signs each (development only).
TFM_OTA_UPDATE = $(TFM_NS_OUT)/tfw_ns_update

# Shell: d, this run's own directory, removed when the run ends.
TFM_OTA_PRIVATE = d=$$(mktemp -d "$(TFM_NS_OUT)/.update.XXXXXX"); \
  trap 'rm -rf "$${d:?}"' EXIT; trap 'exit 1' INT TERM HUP

# Shell: the manifest and both spans of $$d/bin.
TFM_OTA_SPANS = \
  $(SUIT_EMIT_BIN) tbs "$$d/bin" "$(IMAGE_VERSION)" "$$d/suit-manifest" "$$d/suit.tbs"; \
  $(IMAGE_SEAL_BIN) tbs "$$d/bin" "$(IMAGE_VERSION)" $(IMAGE_FLAGS) "$$d/tbs"

tfm-ota-row:
	@[ -n "$(TFM_OTA_SRCS)" ] || { echo "tfm-ota-image: $(BOARD) names no TFM_OTA_SRCS in its profile.mk: no image on it takes an update through TF-M"; exit 1; }
	@[ -n "$(IMAGE_VERSION)" ] || { \
	  echo "tfm-ota-image: name the image version: IMAGE_VERSION=<n>, at or above the device's floor."; \
	  echo "  It is the trailer's image_version, the manifest's sequence number and MCUboot's security counter."; exit 1; }
# scripts/tfm-ns-sign.sh has one key, the TF-M build's development key, and image_flags bit 0 marks a development image (docs/ota/adr-ota-image-format-and-trust.md): both runs need it.
	@[ $$(( ($(or $(strip $(IMAGE_FLAGS)),0)) & 1 )) -eq 1 ] || { \
	  echo "tfm-ota-image: the image is signed for BL2 with the TF-M build's development key, so its trailer must mark a"; \
	  echo "  development image, which a production key never signs: name IMAGE_FLAGS=0x01 in both runs (it is $(IMAGE_FLAGS))"; exit 1; }
	@[ -n "$(SUIT_SIG)" ] && [ -n "$(IMAGE_SIG)" ] || [ -z "$(SUIT_SIG)$(IMAGE_SIG)" ] || { \
	  echo "tfm-ota-image: name both signatures, SUIT_SIG=<file> and IMAGE_SIG=<file>, or neither to build the image they sign"; exit 1; }

## tfm-ota-image: never run; boards that name TFM_OTA_SRCS: the development update image TFM_WORK's TF-M build and our application both accept, IMAGE_VERSION=<n> IMAGE_FLAGS=0x01: TFM_WORK/tfw-ns/tfw_ns_update.bin and the two spans to sign, then with SUIT_SIG=<file> IMAGE_SIG=<file> its OTA stream, tfw_ns_update.stream
tfm-ota-image: tfm-ota-row $(SUIT_EMIT_BIN) $(IMAGE_SEAL_BIN)
ifeq ($(SUIT_SIG)$(IMAGE_SIG),)
	@out="$(TFM_NS_OUT)"; mkdir -p "$${out:?}" && \
	 for f in tbs suit.tbs suit-manifest bin coswid suit stream; do rm -f "$${out:?}/tfw_ns_update.$$f" || exit 1; done
	@set -e; $(TFM_OTA_PRIVATE); \
	 $(MAKE) --no-print-directory tfm-ns-bin TFM_NS_OUT="$$d"; \
	 $(TFM_NS_SIGN) --update "$(TFM_WORK)" "$$d/tfw_ns.bin" "$$d/bin"; \
	 $(call TFM_NS_REFERENCE,$$d,$$d/bin,$$d/coswid); \
	 $(TFM_OTA_SPANS); \
	 for f in bin $(if $(filter 1,$(ALIAS_UCCS_V3)),coswid) suit-manifest suit.tbs tbs; do \
	   ln "$$d/$$f" "$(TFM_OTA_UPDATE).$$f" || { \
	     echo "tfm-ota-image: $(TFM_OTA_UPDATE).$$f is not this run's: another run wrote it while this one built. Sign nothing there; run this again alone"; exit 1; }; \
	 done
	@echo "  $(TFM_OTA_UPDATE).bin, signed for BL2 with the TF-M build's development key: a development image"
	@echo "  $(TFM_OTA_UPDATE).suit.tbs, to sign for SUIT_SIG"
	@echo "  $(TFM_OTA_UPDATE).tbs, to sign for IMAGE_SIG"
	@echo "  then: this command again with SUIT_SIG=<file> IMAGE_SIG=<file>"
else
	@[ -f "$(TFM_OTA_UPDATE).tbs" ] || { \
	  echo "tfm-ota-image: there is no $(TFM_OTA_UPDATE).tbs: run this first without SUIT_SIG and IMAGE_SIG"; exit 1; }
	@set -e; $(TFM_OTA_PRIVATE); \
	 cp "$(TFM_OTA_UPDATE).bin" "$$d/bin"; \
	 $(TFM_OTA_SPANS); \
	 for f in suit.tbs tbs; do cmp -s "$(TFM_OTA_UPDATE).$$f" "$$d/$$f" || { \
	   echo "tfm-ota-image: $(TFM_OTA_UPDATE).$$f, the span that was signed, is not this image's at IMAGE_VERSION=$(IMAGE_VERSION)"; \
	   echo "  IMAGE_FLAGS=$(IMAGE_FLAGS): name the first run's, or run it again without SUIT_SIG and IMAGE_SIG and sign what it writes"; exit 1; }; done; \
	 $(SUIT_EMIT_BIN) envelope "$$d/suit-manifest" "$(SUIT_SIG)" "$$d/suit"; \
	 $(IMAGE_SEAL_BIN) seal "$$d/bin" "$$d/tbs" "$(IMAGE_SIG)" "$$d/stream" - "$$d/suit"; \
	 for f in suit stream; do out="$(TFM_NS_OUT)"; mv -f "$$d/$$f" "$${out:?}/tfw_ns_update.$$f"; done
	@echo "  $(TFM_OTA_UPDATE).stream"
endif

# The bench set (slice 9): BL2 and the secure image from TFM_WORK's build, and the non-secure firmware, MCUboot-signed for that build's non-secure slot with TF-M's
# default test key (plan Q8), named by TFM_NS_IMAGE. tfm-image-set gathers them in TFM_SET_DIR with the addresses scripts/tfm-flash-layout.sh reads from the
# build's flash_layout.h, and a SHA-256 list over all four files: that list is what makes them one build, and tfm-flash writes nothing it does not match.
TFM_BIN      = $(TFM_WORK)/build/bin
TFM_SET_DIR  = $(TFM_WORK)/flash
TFM_NS_IMAGE ?=
TFM_SET      := bl2.bin s.bin ns.bin layout.env

# The one place the layout's arguments are written: scripts/tfm-flash-layout.sh on TFM_WORK's checkout and build with the board's flash aliases, its output
# checked by scripts/tfm-layout-check.sh (each address once, distinct, inside the part's FLASH_TOTAL; BL2_SETS_OB and BL2_PROTECTED once, 0 or 1). tfm-layout and tfm-image-set both run it; a missing
# macro or a bad address fails either with the script's message.
TFM_LAYOUT_CMD = layout=$$(scripts/tfm-flash-layout.sh "$(TFM_PLATFORM)" "$(TFM_WORK)" $(TFM_FLASH_S_BASE) $(TFM_FLASH_NS_BASE)) && \
  printf '%s\n' "$$layout" | scripts/tfm-layout-check.sh $(TFM_FLASH_S_BASE) $(TFM_FLASH_NS_BASE) $(FLASH_TOTAL)

# Printed beside a set whose BL2_PROTECTED is not 1. A note, never a refusal: it is the only BL2 this tree builds for a board (scripts/tfm-build.sh).
TFM_DEV_BL2_NOTE = echo "$@: DEVELOPMENT BL2 (BL2_PROTECTED=0): its build does not show WRP and HDP on its own pages; never for a shipped board"

## tfm-layout: on a board with TF-M, print BL2_AT, S_AT, NS_AT, BL2_SETS_OB and BL2_PROTECTED, checked, from TFM_WORK's TF-M checkout and build (make tfm-secure-dev first, or make tfm-secure); no board, no image
tfm-layout:
	@if [ -z "$(TFM_PLATFORM)" ]; then \
	   echo "$@: $(BOARD) has no TFM_PLATFORM in its profile.mk (stm32h573i-dk has)" >&2; exit 1; fi
	@out=$$($(TFM_LAYOUT_CMD)) || exit 1; printf '%s\n' "$$out"; \
	 got=; for kv in $$out; do case "$$kv" in BL2_SETS_OB=*) got=$${kv#*=};; esac; done; \
	 case "$(TFM_BL2_SETS_OB)" in \
	   '') echo "$@: $(BOARD)'s profile.mk states no TFM_BL2_SETS_OB: the build's answer ($$got) is not compared" >&2;; \
	   "$$got") ;; \
	   *) echo "$@: the build answers BL2_SETS_OB=$$got, but $(BOARD)'s profile.mk expects TFM_BL2_SETS_OB=$(TFM_BL2_SETS_OB) at the pinned TF-M (scripts/tfm-pins.sh): the build's configuration is not the one this board was checked with" >&2; exit 1;; esac

## tfm-image-set: never run; TF-M boards: BL2 and the secure image of TFM_WORK's build with the signed non-secure firmware TFM_NS_IMAGE, and their addresses from the build's flash_layout.h, as one set in TFM_WORK/flash; no board
tfm-image-set:
	@if [ -z "$(TFM_PLATFORM)" ]; then \
	   echo "$@: $(BOARD) has no TFM_PLATFORM in its profile.mk (stm32h573i-dk has)"; exit 1; fi
	@if [ -z "$(TFM_NS_IMAGE)" ]; then \
	   echo "$@: REFUSED. Name the non-secure firmware, signed for this build's non-secure slot: TFM_NS_IMAGE=<file>" >&2; exit 1; fi
	@for f in $(TFM_BIN)/bl2.bin $(TFM_BIN)/tfm_s_signed.bin $(TFM_NS_IMAGE); do [ -f "$$f" ] || { \
	   echo "$@: REFUSED. No $$f: run make tfm-secure-dev BOARD=$(BOARD) TFM_WORK=$(TFM_WORK) and sign the firmware first" >&2; exit 1; }; done
	@if [ $(TFM_NS_IMAGE) -ot $(TFM_BIN)/tfm_s_signed.bin ]; then \
	   echo "$@: REFUSED. $(TFM_NS_IMAGE) is older than $(TFM_BIN)/tfm_s_signed.bin: not signed against this build" >&2; exit 1; fi
	@# Only the development build is made of TF-M's dummy provisioning data; its secure image carries the marker of src/tz/tfm/dice_inputs_dev.c.
	@if grep -qaF tfw-dice-dev-inputs $(TFM_BIN)/tfm_s_signed.bin; then \
	   echo "$@: DEVELOPMENT SET: fixed test DICE inputs and TF-M's dummy provisioning data; never for a shipped board"; \
	 else \
	   python3 -B scripts/tfm-dummy-data.py $(TFM_WORK)/build $(TFM_BIN)/bl2.bin $(TFM_BIN)/tfm_s_signed.bin || { \
	   echo "$@: REFUSED. A release set holds TF-M's dummy provisioning data, or could not be checked for it" >&2; exit 1; }; \
	 fi
	@rm -rf $(TFM_SET_DIR) && mkdir -p $(TFM_SET_DIR)
	@$(TFM_LAYOUT_CMD) > $(TFM_SET_DIR)/layout.env
	@cp $(TFM_BIN)/bl2.bin $(TFM_SET_DIR)/bl2.bin && cp $(TFM_BIN)/tfm_s_signed.bin $(TFM_SET_DIR)/s.bin && \
	 cp $(TFM_NS_IMAGE) $(TFM_SET_DIR)/ns.bin
	@cd $(TFM_SET_DIR) && sha256sum $(TFM_SET) > images.sha256
	@echo "$@: $(BOARD) set in $(TFM_SET_DIR):"; cat $(TFM_SET_DIR)/layout.env
	@grep -qx BL2_PROTECTED=1 $(TFM_SET_DIR)/layout.env || $(TFM_DEV_BL2_NOTE)

# The newest whole record's option bytes, as board-record read them (cm_extra_<tool>): TZEN must read TFM_TZEN_ON, once. Only a record that shows TFM_TZEN_OFF sends the reader to the
# setting; for no value, two or another one the state is unknown, and the answer is a new record. Nothing here reads or writes the board's option bytes.
TFM_TZEN_GUARD = \
  ob=$${rec%.flash.bin}.$(CM_EXTRA_NAME); \
  tzen=$$(sed -n 's/^.*TZEN[[:space:]]*:[[:space:]]*\(0x[0-9A-Fa-f]*\).*$$/\1/p' "$$ob" 2>/dev/null); \
  case "$$tzen" in \
    $(TFM_TZEN_ON)) ;; \
    $(TFM_TZEN_OFF)) \
      echo "$@: REFUSED. $$ob does not show TZEN $(TFM_TZEN_ON) (TrustZone on): it shows $(TFM_TZEN_OFF), off. A lane may set it on this development board (company ruling 1881): docs/boards/$(BOARD).md, TF-M bench run, step 2; then take a new record:" >&2; \
      echo "  $(call cm_record_cmd,$(CM_FLASH_TOOL))" >&2; exit 1;; \
    *) \
      echo "$@: REFUSED. $$ob gives no single TZEN value of $(TFM_TZEN_ON) (on) or $(TFM_TZEN_OFF) (off), so the board's state is unknown. Take a new record, which only reads the board:" >&2; \
      echo "  $(call cm_record_cmd,$(CM_FLASH_TOOL))" >&2; exit 1;; esac; \
  echo "$@: $$ob shows TZEN $(TFM_TZEN_ON)"

# The record's SECBOOTR_CUR against the set's BL2_AT ($$bl2_at): bits 31 to 8 are SECBOOTADD, the address the board starts at, and the low byte is the boot lock, which is not compared. At
# another address the board does not start BL2, and BL2 itself stops. The line is one of CM_PYOCD_OB_REGS, so a pyOCD record has it.
TFM_BOOT_GUARD = \
  need="$$(printf '0x%06Xxx (SECBOOTADD 0x%X)' $$(( bl2_at >> 8 )) $$(( bl2_at >> 8 )))"; \
  boot=$$(sed -n 's/^[[:space:]]*SECBOOTR_CUR[[:space:]]*:[[:space:]]*\([^[:space:]]*\)[[:space:]]*$$/\1/p' "$$ob" 2>/dev/null); \
  if ! printf '%s\n' "$$boot" | tr '\n' ' ' | grep -Eq '^0x[0-9A-Fa-f]{8} $$'; then \
    echo "$@: REFUSED. $$ob gives no single readable SECBOOTR_CUR (read: '$$boot'), and this set's BL2 at $$bl2_at needs $$need: docs/boards/$(BOARD).md, TF-M bench run, step 2. Take a new record, which only reads the board, and name the same CM_FLASH_TOOL here:" >&2; \
    echo "  $(call cm_record_cmd,pyocd)" >&2; exit 1; fi; \
  if [ $$(( boot & 0xFFFFFF00 )) -ne $$(( bl2_at )) ]; then \
    echo "$@: REFUSED. $$ob shows SECBOOTR_CUR $$boot, so the board does not start this set's BL2: at $$bl2_at it needs $$need. docs/boards/$(BOARD).md, TF-M bench run, step 2, says who sets it and how it goes back; then take a new record:" >&2; \
    echo "  $(call cm_record_cmd,$(CM_FLASH_TOOL))" >&2; exit 1; fi; \
  echo "$@: $$ob shows SECBOOTR_CUR $$boot, the address of this set's BL2"

## tfm-flash: never run; TF-M boards (stm32h573i-dk): write tfm-image-set's BL2, secure image and non-secure firmware at the build's addresses through the debug probe, each read back; after board-record, only when the record shows TZEN on and the secure boot address of the set's BL2, and never a set whose BL2 programs option bytes (BL2_SETS_OB=1)
tfm-flash:
	@if [ -z "$(TFM_PLATFORM)" ] || [ -z "$(TFM_TZEN_ON)" ]; then \
	   echo "$@: $(BOARD) has no TFM_PLATFORM and TFM_TZEN_ON in its profile.mk (stm32h573i-dk has)"; exit 1; fi
	@$(CM_PROBE_CHECK); \
	 $(CM_RECORD_GUARD); \
	 $(TFM_TZEN_GUARD); \
	 d=$$(mktemp -d "$(TFM_WORK)/flash-run.XXXXXX") || { \
	   echo "$@: REFUSED. Cannot create a directory of this run's own in $(TFM_WORK)" >&2; exit 1; }; \
	 trap 'rm -rf "$$d"' EXIT; \
	 { cp $(addprefix $(TFM_SET_DIR)/,images.sha256 $(TFM_SET)) "$$d/" 2>/dev/null && \
	   ( cd "$$d" && sha256sum -c --status images.sha256 ); } || { \
	   echo "$@: REFUSED. $(TFM_SET_DIR) is not one build: its images.sha256 is missing or does not match. Run make tfm-image-set BOARD=$(BOARD) TFM_WORK=$(TFM_WORK)" >&2; exit 1; }; \
	 while IFS= read -r l; do n=$${l#* }; n=$${n# }; n=$${n#\*}; case " $(TFM_SET) " in *" $$n "*) ;; \
	   *) echo "$@: REFUSED. images.sha256 names '$$n', which is not one of the set's files ($(TFM_SET))" >&2; exit 1;; esac; done < "$$d/images.sha256"; \
	 for f in $(TFM_SET); do case " $$(tr -s ' ' ' ' < "$$d/images.sha256" | cut -d' ' -f2 | tr -d '*' | tr '\n' ' ') " in \
	   *" $$f "*) ;; *) echo "$@: REFUSED. images.sha256 does not cover $$f" >&2; exit 1;; esac; done; \
	 layout=$$(scripts/tfm-layout-check.sh $(TFM_FLASH_S_BASE) $(TFM_FLASH_NS_BASE) $(FLASH_TOTAL) < "$$d/layout.env") || { \
	   echo "$@: REFUSED. This set's layout.env fails scripts/tfm-layout-check.sh (above): each of BL2_AT, S_AT, NS_AT, BL2_SETS_OB and BL2_PROTECTED once, nothing else. A set without one BL2_SETS_OB of 0 may hold a BL2 that programs option bytes on its first boot. Run make tfm-image-set BOARD=$(BOARD) TFM_WORK=$(TFM_WORK)" >&2; exit 1; }; \
	 bl2_at= s_at= ns_at= sets_ob= protected=; \
	 for kv in $$layout; do case "$$kv" in \
	   BL2_AT=*) bl2_at=$${kv#*=};; S_AT=*) s_at=$${kv#*=};; NS_AT=*) ns_at=$${kv#*=};; BL2_SETS_OB=*) sets_ob=$${kv#*=};; BL2_PROTECTED=*) protected=$${kv#*=};; esac; done; \
	 if [ "$$sets_ob" != 0 ]; then \
	   echo "$@: REFUSED. This set's BL2 programs option bytes on its first boot (layout.env BL2_SETS_OB='$$sets_ob': its build defines TFM_ENABLE_SET_OB, or left no record that it does not): the secure watermarks, WRP and HDP, which no recipe here may write (docs/plans/608.md, slice 9). make tfm-secure-dev BOARD=$(BOARD) TFM_WORK=$(TFM_WORK) builds a BL2 that programs none" >&2; exit 1; fi; \
	 $(TFM_BOOT_GUARD); \
	 [ "$$protected" = 1 ] || $(TFM_DEV_BL2_NOTE); \
	 for p in "bl2.bin $$bl2_at" "s.bin $$s_at" "ns.bin $$ns_at"; do set -- $$p; \
	   case "$$2" in 0x[0-9A-Fa-f]*) ;; *) echo "$@: layout.env gives no address for $$1" >&2; exit 1;; esac; \
	   f=$$d/$$1; $(call cm_write_verify,$$f,$$2); echo "$@: $$1 at $$2, read back equal"; done; \
	 echo "$@: $(BOARD) has BL2, the secure image and the non-secure firmware of one build"

.PHONY: tfm-secure tfm-secure-dev tfm-layout tfm-image-set tfm-flash tfm-ns-bin tfm-ns-image tfm-ns-target tfm-ota-row tfm-ota-image

# Our firmware answering the tfwctl wire suite as TF-M's non-secure image (#608 slice 9e): BL2, the secure image and make tfm-ns-image's signed image, from the TF-M build in TFM_WORK, on one QEMU mps2-an521 (test/integration/cortex-m/qemu_tfm_wire_test.sh), with the values make tfm-image-expected derives on the host from the partition's development inputs and the signed image's hash. The load addresses are the an521's primary slots as BL2 reads them, slice 9a's.
# Then scripts/tfm-wire-layers.sh builds both images with ALIAS_UCCS_V3=1 in TFM_WORK/v3 and runs this target on them, once as built and once with one byte of the secure image changed; under ALIAS_UCCS_V3=1 the target is that one boot and its version-3 rows.
TFM_WIRE_S_AT  ?= 0x10080000
TFM_WIRE_NS_AT ?= 0x10100000

## integration-test-tfm-wire: never run; mps2-an505 under TF-M: CAPS, ATTEST, ATTEST_CERT and ATTEST_CSR over the wire from our non-secure image on QEMU mps2-an521, after make tfm-secure-dev and make tfm-ns-image in TFM_WORK; then version 3's claims set, from both images built again in TFM_WORK/v3
integration-test-tfm-wire: TFM_SIGNED = $(TFM_NS_OUT)/tfw_ns_signed.bin
integration-test-tfm-wire: tfm-image-expected
	@TFM_WIRE_EXPECTED="$(TFM_NS_OUT)/$(TFM_IMAGE_EXPECTED)" test/integration/cortex-m/qemu_tfm_wire_test.sh \
	   "$(TFM_WORK)/build/bin/bl2.axf" "$(TFM_WORK)/build/bin/tfm_s_signed.bin@$(TFM_WIRE_S_AT)" \
	   "$(TFM_NS_OUT)/tfw_ns_signed.bin@$(TFM_WIRE_NS_AT)"$(if $(filter 1,$(ALIAS_UCCS_V3)), v3)
	$(if $(filter 1,$(ALIAS_UCCS_V3)),,@scripts/tfm-wire-layers.sh "$(TFM_WORK)" "$(TFM_NS_OUT)")

.PHONY: integration-test-tfm-wire

.PHONY: integration-test-cortex-m cortex-m-qemu-run cortex-m-qemu-image \
        integration-test-cortex-m-wire cortex-m-qemu-wire-run cortex-m-qemu-pulse-wire cortex-m-qemu-store-wire cortex-m-qemu-ab-wire \
        cortex-m-qemu-spi-wire cortex-m-qemu-i2c-wire cortex-m-qemu-tone-wire cortex-m-qemu-onewire-wire cortex-m-qemu-pwm-wire cortex-m-qemu-v3-wire \
        cortex-m-qemu-cycle cortex-m-dk-image cortex-m-dk-sign cm-dk-set cm-dk-verify cm-dk-pack-test bench-flash \
        $(addprefix integration-test-cortex-m-,$(CM_QEMU_BOARDS)) \
        $(addprefix integration-test-cortex-m-wire-,$(CM_QEMU_BOARDS))
