# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The Cortex-M architecture: the GNU Arm Embedded toolchain, newlib-nano, and one linker script, mk/arch/cortex-m/image.ld, for every SoC but those whose profile.mk names their own (the i.MX 95 M7's imx95.ld, which includes it; rp2350.ld and nrf54l.ld, which place sections image.ld refuses).

# Toolchain
CM_PREFIX := arm-none-eabi-
cm_tool = $(if $(shell command -v $(CM_PREFIX)$(1) 2>/dev/null),$(CM_PREFIX)$(1),$(error \
  $(CM_PREFIX)$(1) is not on PATH: $(BOARD) is a Cortex-M board and needs the \
  Debian packages gcc-arm-none-eabi binutils-arm-none-eabi libnewlib-arm-none-eabi \
  (docker/packages.txt; the CI image has them)))

ARCH_CC      = $(call cm_tool,gcc)
ARCH_OBJCOPY = $(call cm_tool,objcopy)
ARCH_SIZE    = $(call cm_tool,size)
ARCH_NM      = $(call cm_tool,nm)
ARCH_LIBC    := newlib-nano

# Static RAM an image occupies: every section the ELF places in the SRAM bank, read from the section table by address, as mk/arch/avr.mk does and for its reason.
CM_RAM_LO := $(shell printf '%d' $$(( $(RAM_BASE) )))
CM_RAM_HI := $(shell printf '%d' $$(( $(RAM_END) + 1 )))
ARCH_RAM_USED = $(call SIZE_RAM_IN,$(1),$(CM_RAM_LO),$(CM_RAM_HI))

# Soft float on every core: no image here uses floating point, and the FPU's lazy-stacking state would be one more thing tfw-boot hands across.
ARCH_MACH_CFLAGS := -mcpu=$(CPU) -mthumb -mfloat-abi=soft

# The stack frame bound the MPU's stack guard rests on (src/hal/cortex-m/hal_mpu.h, TFW_CM_FRAME_MAX, row 482): no function's frame may exceed CM_FRAME_MAX bytes and no frame may grow at run time (no VLA, no alloca), so a call that overflows the stack lands in the guard, which is larger than any frame, and faults before it reaches .noinit, .bss or .data.
CM_FRAME_MAX    := 1024
CM_FRAME_CFLAGS := -Werror=frame-larger-than=$(CM_FRAME_MAX) \
                   -Werror=vla -Werror=alloca -DTFW_CM_FRAME_MAX_BUILD=$(CM_FRAME_MAX)
ARCH_OPT_CFLAGS  := -Os -flto -ffunction-sections -fdata-sections \
                    -fno-fat-lto-objects $(CM_FRAME_CFLAGS)

# nostartfiles: the vector table and the reset handler are the HAL's (src/hal/cortex-m/hal_early.c), shared by both images, not the crt's. nosys.specs supplies the system calls newlib-nano names and nothing here calls; nano.specs is the small newlib.
ARCH_LDFLAGS := -mcpu=$(CPU) -mthumb -mfloat-abi=soft -Os -flto \
                -specs=nano.specs -specs=nosys.specs -nostartfiles \
                -Wl,--gc-sections $(CM_FRAME_CFLAGS)

ARCH_BOOT_OPT_CFLAGS :=

# micro-ecc for BOOT_SIG=p256-soft (mk/boot.mk): portable C on a 32-bit word.
ARCH_UECC_CFLAGS := -DuECC_PLATFORM=uECC_arch_other -DuECC_WORD_SIZE=4

# Placement
CM_LDSCRIPT ?= mk/arch/cortex-m/image.ld
ifneq ($(RAM_END),)
CM_HANDOFF_AT  := $(shell printf '0x%x' $$(( $(RAM_END) - 111 )))
CM_RESETMARK_AT := $(shell printf '0x%x' $$(( $(RAM_END) - 115 )))
CM_FAULTFRAME_AT := $(shell printf '0x%x' $$(( $(RAM_END) - 127 )))
CM_STACK_TOP   := $(shell printf '0x%x' $$(( ($(RAM_END) - 127) & ~7 )))
endif
CM_PLACEMENT = -Wl,-T,$(CM_LDSCRIPT) \
               -Wl,--defsym=__tfw_text_base=$(1) -Wl,--defsym=__tfw_text_size=$(2) \
               -Wl,--defsym=__tfw_ram_base=$(RAM_BASE) \
               -Wl,--defsym=__tfw_handoff=$(CM_HANDOFF_AT) \
               -Wl,--defsym=__tfw_resetmark=$(CM_RESETMARK_AT) \
               -Wl,--defsym=__tfw_faultframe=$(CM_FAULTFRAME_AT) \
               -Wl,--defsym=__stack=$(CM_STACK_TOP)

# The application in its slot, tfw-boot in its region.
ARCH_FW_PLACEMENT_LDFLAGS   = $(call CM_PLACEMENT,$(APP_BASE),$(FLASH_BUDGET))
ARCH_BOOT_PLACEMENT_LDFLAGS = $(call CM_PLACEMENT,$(BOOT_BASE),$(BOOT_SECTION))

# The boot region is not at the top of flash (mps2-an505's is at 0x10000000, mps2-an500's at 0), so mk/boot.mk's load-end check is against the region's end address rather than FLASH_TOTAL.
ifneq ($(BOOT_SECTION),)
ARCH_BOOT_LOAD_LIMIT := $(shell printf '0x%x' $$(( $(BOOT_BASE) + $(BOOT_SECTION) )))
ARCH_BOOT_STACK_TOP  := $(CM_STACK_TOP)
endif

# No assembly startup: the reset handler is C in hal_early.c, which both images link, so mk/boot.mk has no separate object to build.
ARCH_BOOT_START_SRC :=
ARCH_BOOT_START_LDFLAGS := -nostartfiles

# Tfw-boot's factory copies on a two-slot board (BOOT_AB=1, the MPS2 A/B rows in mk/boot.mk), an empty call on one slot: boot/hal/cortex-m/boot_factory.c says why QEMU needs them.
ARCH_BOOT_SRCS = $(BOOT_HAL_DIR)/boot_factory$(if $(filter 1,$(BOOT_AB)),,_none).c \
                 $(HAL_DIR)/hal_mpu.c

# The identity sources and the update request link as on AVR: the handoff block is a fixed SRAM address both images name (RAM_END above).

# The portable CRC update the host and the bootloaders link.
ARCH_FW_SRCS := src/proto/crc16_update.c

# The SBCon's and the PL022's register access, linked beside the SoC's hal_bus.c when a bus is on (mk/firmware.mk BUS_SRCS) and kept out of the HAL wildcard otherwise. A board whose bus needs neither names them in BOARD_HAL_OPTIONAL.
ARCH_BUS_SRCS      = $(filter-out $(BOARD_HAL_OPTIONAL),$(if $(HAL_SOC_DIR),$(wildcard $(HAL_SOC_DIR)/sbcon.c $(HAL_SOC_DIR)/pl022.c)))
ARCH_HAL_OPTIONAL  = $(ARCH_BUS_SRCS) $(BOARD_HAL_OPTIONAL)
# BOARD_HAL_OPTIONAL: SoC-directory sources a board's profile.mk leaves out of an image (frdm-imx95-m7: the resource table under IMX_BOOT=1; rp2350-pico2w: the PL022 without ETH=1); the profile is read before this file, so it names them there.

# Writing
CM_PROBE_SERIAL ?=
CM_PROBE_ARGS   ?=
# Where mk/arch/avr.mk also saves its EEPROM copy and factory record; the Makefile's `clean` keeps it.
CM_RECORD_DIR   ?= $(BUILD_DIR)/records

# The tools.
CM_TOOL_stm32cubeprog  := STM32_Programmer_CLI
CM_HOWTO_stm32cubeprog := install STM32CubeProgrammer from https://www.st.com/en/development-tools/stm32cubeprog.html and put its bin directory on PATH
CM_TOOL_picotool       := picotool
CM_HOWTO_picotool      := build and install picotool 2.0.0 or later from https://github.com/raspberrypi/picotool
CM_TOOL_jlink          := JLinkExe
CM_HOWTO_jlink          = install the J-Link Software and Documentation Pack from https://www.segger.com/downloads/jlink/ (a release whose device list names $(CM_PROBE_TARGET))
CM_TOOL_pyocd          := pyocd
CM_HOWTO_pyocd          = pip install pyocd and then run pyocd pack install $(CM_PROBE_TARGET)

# Each tool's three primitives. cm_read_<tool> addr,bytes,file reads memory to a raw file; cm_write_<tool> file,addr writes a raw file to memory, erasing only the sectors it covers; cm_extra_<tool> file records what the tool can read beside the flash.
cm_cubeprog = STM32_Programmer_CLI -c port=SWD sn=$(CM_PROBE_SERIAL) $(CM_PROBE_ARGS)
cm_read_stm32cubeprog  = $(cm_cubeprog) -u $(1) $(2) $(3)
cm_write_stm32cubeprog = $(cm_cubeprog) -d $(1) $(2) -v
cm_extra_stm32cubeprog = $(cm_cubeprog) -ob displ > $(1)
CM_EXTRA_NAME_stm32cubeprog := optionbytes.txt

# picotool 2.1.1 takes the device selection after the file and the options.
cm_picotool_dev    = --ser $(CM_PROBE_SERIAL) $(CM_PROBE_ARGS)
cm_read_picotool  = picotool save -r $(1) $$(printf '0x%x' $$(( $(1) + $(2) ))) $(3) -t bin $(cm_picotool_dev)
cm_write_picotool = picotool load -v $(1) -t bin -o $(2) $(cm_picotool_dev)
cm_extra_picotool = picotool otp dump $(cm_picotool_dev) > $(1)
CM_EXTRA_NAME_picotool := otp.txt

# J-Link Commander takes its commands from a file, written beside the data; its numbers are hexadecimal.
cm_jlink = JLinkExe -USB $(CM_PROBE_SERIAL) -device $(CM_PROBE_TARGET) -if SWD -speed 4000 \
           -autoconnect 1 -ExitOnError 1 -NoGui 1 $(CM_PROBE_ARGS) -CommandFile
cm_read_jlink  = printf 'savebin %s,%s,0x%x\nexit\n' $(3) $(1) $(2) > $(3).jlink && $(cm_jlink) $(3).jlink
cm_write_jlink = printf 'loadbin %s,%s\nverifybin %s,%s\nexit\n' $(1) $(2) $(1) $(2) > $(1).jlink && $(cm_jlink) $(1).jlink
cm_extra_jlink = $(call cm_read_jlink,$(CM_EXTRA_BASE),$(CM_EXTRA_BYTES),$(1))
CM_EXTRA_NAME_jlink := uicr.bin

cm_pyocd = -t $(CM_PROBE_TARGET) -u $(CM_PROBE_SERIAL) $(CM_PROBE_ARGS)
# savemem halts nothing, and a running STM32H573 image reads back as zeros, so the core is halted first; pyOCD resumes it on disconnect.
cm_read_pyocd  = pyocd cmd $(cm_pyocd) -c "halt" -c "savemem $(1) $(2) $(3)"
cm_write_pyocd = pyocd load $(cm_pyocd) --format bin --base-address $(2) $(1)
# A board whose option bytes are registers (STM32H5's FLASH_*_CUR) lists them, CM_PYOCD_OB_REGS (NAME=ADDR), and the bytes in them a recipe reads, CM_PYOCD_OB_BYTES
# (NAME=REG:SHIFT): pyOCD reads each register, read only, and the record has one "NAME : 0xVALUE" line for each, the form TFM_TZEN_GUARD reads.
# $(call cm_ob_pyocd,FILE,REGS,BYTES)
cm_ob_word = $(word $(2),$(subst =, ,$(subst :, ,$(1))))
cm_ob_pyocd = \
  pyocd cmd $(cm_pyocd) $(foreach r,$(2),-c "read32 $(call cm_ob_word,$(r),2)") > $(1).raw </dev/null || exit 1; \
  { $(foreach r,$(2),v=$$(grep -i '^$(patsubst 0x%,%,$(call cm_ob_word,$(r),2)):' $(1).raw | tr -s ' ' | cut -d' ' -f2); \
      [ -n "$$v" ] || { echo "$@: pyocd read no $(call cm_ob_word,$(r),1) at $(call cm_ob_word,$(r),2)" >&2; exit 1; }; \
      ob_$(call cm_ob_word,$(r),1)=$$v; echo "$(call cm_ob_word,$(r),1) : 0x$$v";) \
    $(foreach b,$(3),printf '%s : 0x%02X\n' $(call cm_ob_word,$(b),1) \
      $$(( (0x$$ob_$(call cm_ob_word,$(b),2) >> $(call cm_ob_word,$(b),3)) & 255 ));) } > $(1) || exit 1; \
  rm -f $(1).raw
cm_extra_pyocd = $(if $(CM_PYOCD_OB_REGS),$(call cm_ob_pyocd,$(1),$(CM_PYOCD_OB_REGS),$(CM_PYOCD_OB_BYTES)),echo '$(CM_NOEXTRA_WHY)' > $(1))
CM_EXTRA_NAME_pyocd := extra.txt

CM_EXTRA_NAME = $(CM_EXTRA_NAME_$(CM_FLASH_TOOL))

# Before any probe command: the probe named, nothing refused in its options, the tool on PATH.
CM_PROBE_CHECK = \
  case "$(CM_PROBE_SERIAL)" in \
    '') echo "$@: REFUSED. Name the probe: make $@ BOARD=$(BOARD) CM_PROBE_SERIAL=<serial>" >&2; exit 1;; \
    *[!A-Za-z0-9_-]*) echo "$@: REFUSED. CM_PROBE_SERIAL '$(CM_PROBE_SERIAL)' is not letters, digits, - and _" >&2; exit 1;; esac; \
  for w in $(CM_PROBE_ARGS) $(CM_PROBE_TARGET); do case "$$w" in \
    -e|-e=*|*erase*|*-ob*|*ption*|*lock*|*rdp*|*RDP*|*otp*|*OTP*|*seal*|*recover*|*protect*|*fuse*) \
      echo "$@: REFUSED. '$(CM_PROBE_ARGS) $(CM_PROBE_TARGET)' names an erase, option-byte, protection, lock, OTP or fuse operation" >&2; exit 1;; esac; done; \
  command -v $(CM_TOOL_$(CM_FLASH_TOOL)) >/dev/null || { \
    echo "$@: $(CM_TOOL_$(CM_FLASH_TOOL)) is not on PATH: $(BOARD) is written with it. To get it: $(CM_HOWTO_$(CM_FLASH_TOOL))" >&2; exit 1; }

# A record is whole and matches its SHA-256, or it is not one.
CM_RECORD_PREFIX = $(CM_RECORD_DIR)/$(BOARD)-$(CM_PROBE_SERIAL)-
cm_record_ok = [ -f "$(1)" ] && [ "$$(stat -c %s "$(1)")" -eq $(FLASH_TOTAL) ] && sha256sum -c --status "$(1).sha256"

# $(call cm_record_cmd,TOOL): the record to take next, with the tool and into the directory this run reads.
cm_record_cmd = make board-record BOARD=$(BOARD) CM_FLASH_TOOL=$(1) CM_PROBE_SERIAL=$(CM_PROBE_SERIAL) CM_RECORD_DIR=$(CM_RECORD_DIR)
CM_RECORD_GUARD = \
  rec=; for f in $(CM_RECORD_PREFIX)*.flash.bin; do \
    if $(call cm_record_ok,$$f); then rec=$$f; fi; done; \
  if [ -z "$$rec" ]; then \
    echo "$@: REFUSED. No whole factory record of $(BOARD) with probe $(CM_PROBE_SERIAL) in $(CM_RECORD_DIR)/. Take one first:" >&2; \
    echo "  $(call cm_record_cmd,$(CM_FLASH_TOOL))" >&2; exit 1; fi; \
  echo "$@: factory record $$rec"

# Write a raw file at an address, read the same length back and compare.
cm_write_verify = \
  $(call cm_write_$(CM_FLASH_TOOL),$(1),$(2)) || exit 1; \
  n=$$(stat -c %s $(1)); \
  $(call cm_read_$(CM_FLASH_TOOL),$(2),$$n,$(1).readback) || exit 1; \
  cmp $(1) $(1).readback || { echo "$@: READ-BACK MISMATCH at $(2): written $(1), read $(1).readback" >&2; exit 1; }; \
  rm -f $(1).readback

# `make flash` and `make boot-flash`: the image's .hex as raw bytes from its link address, which is the slot's (APP_BASE) or the boot region's (BOOT_BASE).
# $(call cm_write_image,BASE,SIZE): the raw bytes are scripts/fwhash.py's image, the one size-check and provenance-one take (review #1659 round 14): [BASE, BASE + image_len), a gap read as erased flash (0xFF), and a record outside [BASE, BASE + SIZE) refused in the same read that writes them, so the bytes programmed are the bytes this check held to the slot, never objcopy's (which starts at the lowest record and fills a gap with 0x00) nor a HEX read again after the check.
# The raw image, its read-back and a probe's command files are this run's own (mktemp, review #1682): two flashes of one image directory to two probes each program and compare their own, never the other's; they are removed when the run ends, whatever its result.
# `make flash` programs the image its own slot check held (reviews #1685, #1686): a version 1 or 2 build holds no lock on its image directory, so another build of it can replace the HEX at any time; a HEX read twice, once to check and once to program, can be two builds'. So the flash recipe makes one directory of its own (mktemp -d beside the HEX: two flashes, in one PID namespace or two, never share one), runs the slot check of size-check (SIZE_CHECK_RUN, mk/firmware.mk) on the HEX, which writes the image it read into that directory, and programs, reads back and compares those bytes there, with the probe's command files beside them; the directory is removed when the recipe ends, whatever its result, so no image outlives the flash that checked it. That check is the whole of size-check, and flash does not run size-check before it (review #1688): the HEX is read once, and the check made on that read is the one that admits the image. The slot check reads the HEX from FWHASH_BASE and flash writes at APP_BASE: the two are compared in cm_addr's one spelling, and a board where they differ is refused before any probe command. Not covered: a HEX another build wrote between this make's HEX rule and the check; under ALIAS_UCCS_V3=1 both run under the image directory's lock.
# The address is computed once, as cm_addr's canonical spelling (review #1688): the slot comparison, the write and the read-back all take that one value, never APP_BASE's own spelling, which a probe can read otherwise (J-Link Commander reads 32768 as 0x32768). $(call cm_write_held,ADDR,CHECKED,SPELT): ADDR and CHECKED are cm_addr of APP_BASE and FWHASH_BASE, SPELT APP_BASE as given, for the messages.
cm_write_held = \
  [ -n '$(1)' ] && [ '$(1)' = '$(2)' ] || \
    { echo "$@: REFUSED. $(BOARD) is written at $(3), but its slot check reads the image from FWHASH_BASE $(FWHASH_BASE): nothing written" >&2; exit 1; }; \
  d=$$(mktemp -d "$(TARGET).flash.XXXXXX") || { echo "$@: cannot create a directory beside $(TARGET).hex" >&2; exit 1; }; \
  trap 'rm -rf "$$d"' EXIT; \
  ( $(call SIZE_CHECK_RUN,$$d/image.bin) ) || { echo "$@: $(TARGET).hex failed its size check: nothing written" >&2; exit 1; }; \
  $(CM_PROBE_CHECK); \
  $(CM_RECORD_GUARD); \
  $(call cm_write_verify,"$$d/image.bin",$(1)); \
  echo "$@: $(BOARD) has the image of $(TARGET).hex its size check held at $(1), read back equal"
# $(call cm_addr,ADDR): ADDR, a C number (0x hex or decimal), as 0x and eight upper-case hex digits; empty if it is not a number.
cm_addr = $(shell a='$(strip $(1))'; case "$$a" in (''|*[!0-9A-Fa-fxX]*) exit 0;; esac; { printf '0x%08X' "$$(( a ))"; } 2>/dev/null)
cm_write_image = $(if $(CM_FLASH_HELD),$(call cm_write_held,$(call cm_addr,$(1)),$(call cm_addr,$(FWHASH_BASE)),$(1)),$(cm_write_image_hex))
# ARCH_FLASH_IMAGE is mk/boot.mk's: $<, or the patched HEX of boot-flash-uds.
cm_write_image_hex = \
  $(CM_PROBE_CHECK); \
  $(CM_RECORD_GUARD); \
  img=$$(mktemp --suffix=.bin "$(basename $(ARCH_FLASH_IMAGE)).flash.XXXXXX") || { echo "$@: cannot create the image file beside $(ARCH_FLASH_IMAGE)" >&2; exit 1; }; \
  trap 'rm -f "$$img" "$$img.jlink" "$$img.readback" "$$img.readback.jlink"' EXIT; \
  python3 -B scripts/fwhash.py --base $(1) --size $(2) --write-image "$$img" $(ARCH_FLASH_IMAGE) > /dev/null || \
    { echo "$@: $(ARCH_FLASH_IMAGE) does not fit [$(1), $(1) + $(2)) of $(BOARD): nothing written" >&2; exit 1; }; \
  $(call cm_write_verify,"$$img",$(1)); \
  echo "$@: $(BOARD) has the image of $(ARCH_FLASH_IMAGE) at $(1), read back equal"

CM_BOARD_RECORD = \
  $(CM_PROBE_CHECK); \
  mkdir -p $(CM_RECORD_DIR) || exit 1; \
  rec=$(CM_RECORD_PREFIX)$$(date -u +%Y%m%dT%H%M%SZ); \
  $(call cm_extra_$(CM_FLASH_TOOL),$$rec.$(CM_EXTRA_NAME)) || exit 1; \
  $(call cm_read_$(CM_FLASH_TOOL),$(CM_FLASH_BASE),$(FLASH_TOTAL),$$rec.flash.bin) || exit 1; \
  n=$$(stat -c %s $$rec.flash.bin); \
  if [ "$$n" -ne $(FLASH_TOTAL) ]; then \
    mv $$rec.flash.bin $$rec.flash.bin.short; \
    echo "$@: the read-out is $$n bytes, not the part's $(FLASH_TOTAL): kept as $$rec.flash.bin.short, NOT a record" >&2; exit 1; fi; \
  sha256sum $$rec.flash.bin > $$rec.flash.bin.sha256 || exit 1; \
  echo "$@: $(BOARD) recorded: $$rec.flash.bin ($(FLASH_TOTAL) bytes from $(CM_FLASH_BASE)) and $$rec.$(CM_EXTRA_NAME)"

# The record's file name must be this board's and this probe's, so one board's record is never written to another.
CM_BOARD_RESTORE = \
  $(CM_PROBE_CHECK); \
  case "$$(basename $<)" in $(BOARD)-$(CM_PROBE_SERIAL)-*.flash.bin) ;; \
    *) echo "$@: REFUSED. $< is not a record of $(BOARD) with probe $(CM_PROBE_SERIAL) ($(BOARD)-$(CM_PROBE_SERIAL)-<time>.flash.bin)" >&2; exit 1;; esac; \
  if ! { $(call cm_record_ok,$<); }; then \
    echo "$@: REFUSED. $< is not $(FLASH_TOTAL) bytes matching $<.sha256" >&2; exit 1; fi; \
  $(call cm_write_verify,$<,$(CM_FLASH_BASE)); \
  echo "$@: $(BOARD) has its record $< back over the whole flash, read back equal"

CM_NOFLASH_WHY   ?= $(if $(QEMU_MACHINE),is an emulated board: QEMU loads the image (make integration-test-cortex-m),has no write path yet: no debug-probe tool is wired)
CM_NORESTORE_WHY ?= $(if $(QEMU_MACHINE),is an emulated board: it has no factory state,has no factory record or restore yet)
ARCH_CM_NOFLASH   = echo "$@: $(BOARD) $(CM_NOFLASH_WHY)" >&2; exit 1
ARCH_CM_NORESTORE = echo "$@: $(BOARD) $(CM_NORESTORE_WHY)" >&2; exit 1
# CM_FLASH_GATED_WHY, a board's, names why the row being built is held back from a board (a row the SPEC has not lifted the gate for): `make flash` still builds the image, then refuses before any probe command.
CM_FLASH_GATED_WHY ?=
ARCH_CM_GATED      = echo "$@: REFUSED. $(BOARD) $(CM_FLASH_GATED_WHY)" >&2; exit 1
ARCH_FLASH         = $(if $(strip $(CM_FLASH_GATED_WHY)),$(ARCH_CM_GATED),$(if $(CM_FLASH_TOOL),$(call cm_write_image,$(APP_BASE),$(FW_SLOT_SIZE)),$(ARCH_CM_NOFLASH)))
# tfw-boot starts no application without a pinned key and the platform block, and boot-flash writes the boot region alone: on a board with a signed set, the last line says what the
# plain build lacks and names the set, so a silent board is no surprise. No comma in the text: it would end make's $(if) argument.
cm_boot_flash_note = $(if $(filter $(BOARD),$(CM_DK_BOARDS)),; \
  echo "$@: this wrote no platform block and the plain build's tfw-boot has no pinned key: it halts silently whatever make flash writes. The signed set that boots: make cortex-m-dk-image BOARD=$(BOARD)$(if \
    $(filter $(BOARD),$(CM_BENCH_BOARDS)), (make bench-flash BOARD=$(BOARD) writes it))")
ARCH_BOOT_FLASH    = $(if $(CM_FLASH_TOOL),$(call cm_write_image,$(BOOT_BASE),$(BOOT_SECTION))$(cm_boot_flash_note),$(ARCH_CM_NOFLASH))
ARCH_BOARD_RECORD  = $(if $(CM_FLASH_TOOL),$(CM_BOARD_RECORD),$(ARCH_CM_NORESTORE))
ARCH_BOARD_RESTORE = $(if $(CM_FLASH_TOOL),$(CM_BOARD_RESTORE),$(ARCH_CM_NORESTORE))
# make lock-check. A board that has one names in its profile, each value with its source:
#   CM_LOCK_PORT   REG=ADDR:OPEN:ALWAYS, a register access port 0 reads whatever the debug port's state: the OPEN bits are set while the core's port answers, the
#                  ALWAYS bits in every value the part can give, so a read of 0 is no answer;
#   CM_LOCK_PARTS  NAME=REG:MASK:LOCKED:OPEN for each protection, REG one of CM_PYOCD_OB_REGS. A value that is neither LOCKED nor OPEN is not scored;
#   CM_LOCK_UID    NAME=ADDR, the words of the unique id.
# Each comes from the profile alone, and so does what CM_LOCK_PARTS is worked out from: a value the caller gave is refused.
CM_LOCK_FIXED = CM_LOCK_PORT CM_LOCK_PARTS CM_LOCK_UID CM_PYOCD_OB_REGS CM_FLASH_BASE BOOT_BASE BOOT_SECTION
cm_lock_given = $(strip $(foreach v,$(CM_LOCK_FIXED),$(if $(filter command override,$(origin $(v))),$(v))))

# CM_LOCK_NONE_WHY is why nothing here can show that the board's UDS is locked, so make lock-check and make boot-provision-uds are refused (mk/boot.mk's BOOT_ARCH_GATE). A board whose soft row is a development row sets its own in its profile; no caller sets it.
ifneq ($(origin CM_LOCK_NONE_WHY),file)
override CM_LOCK_NONE_WHY = $(if $(QEMU_MACHINE),is an emulated board: it has nothing to lock,has no lock check yet)
endif
cm_lock_none            = $(BOARD) $(CM_LOCK_NONE_WHY). See docs/security/fuses-and-lockbits.md
ARCH_LOCK_CHECK_REFUSED = $(if $(filter file command override,$(origin CM_LOCK_PARTS)),$(if $(cm_lock_given),$(BOARD) takes $(cm_lock_given) from its profile alone: leave it out of the command and the environment,$(if \
  $(CM_LOCK_PARTS),$(if $(filter pyocd,$(CM_FLASH_TOOL)),,$(BOARD) is checked with CM_FLASH_TOOL=pyocd: it reads one register at a time, and the option-byte listing of another tool has no pinned format),$(cm_lock_none))),$(cm_lock_none))
# The lock check of a board that has one needs a signed record and a closed debug port, so it cannot stand ahead of the draw of a UDS.
ARCH_LOCK_OPEN_REFUSED  = $(if $(filter file,$(origin CM_LOCK_PARTS)),$(BOARD) has no lock check yet that can run ahead of the draw of a UDS. See docs/security/fuses-and-lockbits.md,$(cm_lock_none))
ARCH_LOCK_CHECK         = $(if $(ARCH_LOCK_CHECK_REFUSED),echo "$@: REFUSED. $(ARCH_LOCK_CHECK_REFUSED)" >&2; exit 1,$(cm_lock_check))

# pyOCD takes a second command (-c), a script and a project directory's Python from its options, so a lock check passes on the probe's clock rate and nothing else.
cm_lock_args = \
  args=$(call BOOT_SHQ,$(strip $(CM_PROBE_ARGS))); target=$(call BOOT_SHQ,$(CM_PROBE_TARGET)); \
  [[ $$args =~ ^((-f|--frequency)[=\ ]?[0-9]+[kKmM]?)?$$ ]] || no "CM_PROBE_ARGS takes only -f <rate> here"; \
  [[ $$target =~ ^[A-Za-z0-9_-]+$$ ]] || no "CM_PROBE_TARGET is not one target name"

# Before anything else, the debug port's state: with -N pyOCD opens no core and skips its own lock check. writeap puts the register's address in access port 0's
# address register (TAR, 0x04), which is in the debug port and not in the part's memory; readap reads the data register (DRW, 0x0C).
cm_lock_port_read = \
  sr=$$(pyocd cmd $(cm_pyocd) -N -c "initdp" -c "writeap 0 0x04 $(call cm_ob_word,$(CM_LOCK_PORT),2)" -c "readap 0 0x0C" </dev/null \
    | sed -n 's/^AP register 0x0*c = //p') || sr=; \
  { $(call cm_lock_is_word,$$sr) && (( (sr & $(call cm_ob_word,$(CM_LOCK_PORT),4)) == $(call cm_ob_word,$(CM_LOCK_PORT),4) )); } || \
    no "debug port state not verifiable: access port 0 gave no value of $(call cm_ob_word,$(CM_LOCK_PORT),1)"

# The state is one "NAME : 0xVALUE" line for each word of the unique id and each register, in $$t/state: as read, or as a record has it.
cm_lock_regs    = $(CM_LOCK_UID) $(foreach p,$(CM_LOCK_PARTS),$(filter $(call cm_ob_word,$(p),2)=%,$(CM_PYOCD_OB_REGS)))
cm_lock_field   = $$(sed -n 's/^$(1) : //p' "$$t/state")
cm_lock_is_word = [[ $(1) =~ ^0x[0-9a-fA-F]{8}$$ ]]
# $(call cm_lock_part,NAME,REG,MASK,LOCKED,OPEN)
cm_lock_part = \
  v=$(call cm_lock_field,$(2)); \
  if ! $(call cm_lock_is_word,$$v); then odd+=("$(2) reads $${v:-nothing}"); \
  elif (( (v & $(3)) == $(4) )); then :; \
  elif (( (v & $(3)) == $(5) )); then \
    open+=" $(1)"; short+=("$(1): $(2) reads $$v, asked for $$(printf '0x%08X in bits 0x%08X' $(4) $(3))"); \
  else odd+=("$(2) reads $$v"); fi;
# Three ways, as TFM_TZEN_GUARD: short has each part that is open, odd each value that says neither.
cm_lock_compare = \
  short=(); odd=(); open=; uid=; \
  $(foreach u,$(CM_LOCK_UID),v=$(call cm_lock_field,$(call cm_ob_word,$(u),1)); uid+=" $$v"; \
    $(call cm_lock_is_word,$$v) || odd+=("$(call cm_ob_word,$(u),1) reads $${v:-nothing}");) \
  $(foreach p,$(CM_LOCK_PARTS),$(call cm_lock_part,$(call cm_ob_word,$(p),1),$(call cm_ob_word,$(p),2),$(call cm_ob_word,$(p),3),$(call cm_ob_word,$(p),4),$(call cm_ob_word,$(p),5)))

# The record of a part whose debug port is open. LOCK_RECORD_KEY is a file name in the environment: only openssl opens it, and the key says which algorithm signs.
cm_lock_record = \
  { echo "BOARD : $(BOARD)"; echo "PROBE : $(CM_PROBE_SERIAL)"; echo "TIME : $$(date -u +%Y%m%dT%H%M%SZ)"; cat "$$t/state"; \
    echo "RESULT : debug port open; protections open:$${open:- none}"; } > "$$t/record"; \
  openssl pkeyutl -sign -rawin -inkey "$$LOCK_RECORD_KEY" -in "$$t/record" -out "$$t/sig" </dev/null || no "could not sign the record with LOCK_RECORD_KEY: none is kept"; \
  { mkdir -p "$${rec%/*}" && mv "$$t/record" "$${rec:?}" && mv "$$t/sig" "$${rec:?}.sig"; } || no "could not keep the record $$rec"; \
  echo "$@: record $$rec, signature $$rec.sig"

# The record a closed debug port is judged by: signed, of this board and probe. Its RESULT line is never read.
cm_lock_record_ok = \
  [ -n "$${LOCK_RECORD_PUBKEY:-}" ] || nv "name the public key of the record: LOCK_RECORD_PUBKEY=<pem>"; \
  { cp "$$rec" "$$t/state" && cp "$$rec.sig" "$$t/sig"; } 2>/dev/null || nv "no signed record of $(BOARD) with probe $(CM_PROBE_SERIAL) at $$rec"; \
  openssl pkeyutl -verify -rawin -pubin -inkey "$$LOCK_RECORD_PUBKEY" -in "$$t/state" -sigfile "$$t/sig" >/dev/null 2>&1 </dev/null || \
    nv "the record's signature does not verify with LOCK_RECORD_PUBKEY"; \
  [ "$(call cm_lock_field,BOARD)/$(call cm_lock_field,PROBE)" = "$(BOARD)/$(CM_PROBE_SERIAL)" ] || nv "the record is not of $(BOARD) with probe $(CM_PROBE_SERIAL)"

cm_lock_check = \
  set -o pipefail; \
  no() { echo "$@: REFUSED. $(BOARD): $$*" >&2; exit 1; }; \
  nv() { no "port closed, protections not verified: $$*"; }; \
  $(CM_PROBE_CHECK); \
  $(cm_lock_args); \
  rec=$(call BOOT_SHQ,$(CM_RECORD_PREFIX)lock.txt); \
  t=$$(mktemp -d) || no "no temporary directory"; trap 'rm -rf "$${t:?}"' EXIT; \
  $(cm_lock_port_read); \
  if (( (sr & $(call cm_ob_word,$(CM_LOCK_PORT),3)) == 0 )); then \
    $(cm_lock_record_ok); \
    $(cm_lock_compare) \
    [ -z "$${odd[*]}$${short[*]}" ] || { printf '  %s\n' "$${odd[@]}" "$${short[@]}" >&2; nv "the record does not show them set"; }; \
    echo "$@: $(BOARD): the debug port is closed and the record shows each protection set: the UDS is locked"; \
    echo "$@: the record is of the part with unique id$$uid. This run cannot compare that with the closed part: check that it is the same one"; \
    echo "$@: no register shows the hide level: the hide area keeps the UDS from the application only when tfw-boot raises it"; \
    exit 0; \
  fi; \
  rm -f "$${rec:?}" "$${rec:?}.sig" || no "could not remove the record $$rec"; \
  unread="the state is unreadable, so nothing is judged and no record is kept. A part with TrustZone on does not answer for each register: turn it off first"; \
  ( $(call cm_ob_pyocd,"$$t/state",$(cm_lock_regs),) ) || no "$$unread"; \
  $(cm_lock_compare) \
  [ -z "$${odd[*]}" ] || { printf '  %s\n' "$${odd[@]}" >&2; no "$$unread"; }; \
  if [ -n "$${LOCK_RECORD_KEY:-}" ]; then $(cm_lock_record); \
  else echo "$@: this run keeps no record, and a closed debug port does not pass without one: name the signing key, LOCK_RECORD_KEY=<pem>" >&2; fi; \
  printf '  %s\n' "$${short[@]}" "debug port: $(call cm_ob_word,$(CM_LOCK_PORT),1) reads $$sr, asked for $$(printf '0x%08X in bits 0x%08X' 0 $(call cm_ob_word,$(CM_LOCK_PORT),3))" >&2; \
  [ -n "$$open" ] || no "each protection is set and the debug port is open: closing the product state is the last step. Copy the record and its signature to another machine first"; \
  no "the UDS is not locked: each part above is open"
