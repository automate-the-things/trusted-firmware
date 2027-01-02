# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The device build, for whatever architecture the board says it is.

BOARD_DEFAULT := atmega328p
BOARD      ?= $(BOARD_DEFAULT)
BOARD_DIR  := boards/$(BOARD)
-include $(BOARD_DIR)/profile.mk

ifeq ($(wildcard $(BOARD_DIR)/profile.mk),)
$(error no such board "$(BOARD)" -- expected boards/$(BOARD)/profile.mk, one of: $(notdir $(wildcard boards/*)))
endif
ifeq ($(ARCH),)
$(error $(BOARD_DIR)/profile.mk does not set ARCH -- every board names its architecture, e.g. ARCH := avr)
endif
ifeq ($(wildcard mk/arch/$(ARCH).mk),)
$(error $(BOARD) says ARCH := $(ARCH) but mk/arch/$(ARCH).mk does not exist; known: $(basename $(notdir $(wildcard mk/arch/*.mk))))
endif
# The size readings size-check and provenance-one take (review #1661).
# Each parser checks what the size tool printed before it sums anything:
# SIZE_FLASH_USED wants berkeley's text/data header and one row of numbers;
# SIZE_RAM_IN (an ELF, the SRAM's first address, one past its last) wants
# the section/size/addr header, at least one section row of a name and two
# numbers, and the Total line, which must be the sum of every row (review
# #1659 round 12: a table missing a row is refused, not summed short), and
# the last nonblank line (a row after the Total is refused, review #1667).
# Anything else, a blank output included, exits
# non-zero and prints nothing, so a caller under pipefail refuses it instead
# of recording 0 or a sum of empty fields.
SIZE_FLASH_USED = $(ARCH_SIZE) --format=berkeley $(1) | awk 'NR == 1 { h = ($$1 == "text" && $$2 == "data") } NR == 2 { ok = h && $$1 ~ /^[0-9]+$$/ && $$2 ~ /^[0-9]+$$/; v = $$1 + $$2 } END { if (NR != 2 || !ok) exit 1; print v }'
SIZE_RAM_IN = $(ARCH_SIZE) -A -d $(1) | awk -v lo=$(2) -v hi=$(3) '$$1 == "section" && $$2 == "size" && $$3 == "addr" && !h { h = 1; next } h && !t && $$1 == "Total" { t = 1; if (NF != 2 || $$2 !~ /^[0-9]+$$/) bad = 1; tv = $$2; next } h && !t && NF { if (NF != 3 || $$2 !~ /^[0-9]+$$/ || $$3 !~ /^[0-9]+$$/) bad = 1; else { n++; a += $$2; if ($$3 + 0 >= lo + 0 && $$3 + 0 < hi + 0) s += $$2 } } t && NF { bad = 1 } END { if (bad || !h || !t || !n || a != tv + 0) exit 1; print s + 0 }'

include mk/arch/$(ARCH).mk

# These choose what an image links and where, and the board's profile.mk or its architecture sets them. One that neither sets would be taken from the caller's environment with no message, so it is refused here, after both and before the first use below. A file's own value has the origin "file", and a command-line one (OTA_MANIFEST=0) keeps "command line" in a sub-make: neither is refused.
BOARD_FACTS     := ARCH_OTA_SRCS BOARD_OTA_GATE_SRCS BOARD_REFUSED_TIERS BOOT_SECTION OTA_MANIFEST
BOARD_FACTS_ENV := $(strip $(foreach v,$(BOARD_FACTS),$(if $(filter environment,$(origin $(v))),$(v))))
ifneq ($(BOARD_FACTS_ENV),)
$(error $(or $(firstword $(MAKECMDGOALS)),make): REFUSED. $(BOARD_FACTS_ENV) came from the environment, and boards/$(BOARD)/profile.mk or mk/arch/$(ARCH).mk sets what a board links; unset it)
endif
# make exports a name it found in the environment with the value a file gave it, so this board's would reach the sub-make of another (firmware-matrix-list), which would refuse it and drop that board's rows. A command-line value still goes down, in MAKEFLAGS.
unexport $(BOARD_FACTS)

# Where this architecture's register-level code lives.
HAL_DIR := src/hal/$(ARCH)
# What an application gets of it: the architecture's hal_types.h and no other header.
APP_HAL_DIR := $(HAL_DIR)/app

# An architecture that spans more than one family of parts keeps its core in HAL_DIR and each SoC's peripherals in a directory under it, named by the profile's SOC (src/hal/cortex-m/mps2/).
HAL_SOC_DIR := $(if $(SOC),$(HAL_DIR)/$(SOC))
hal_src = $(or $(if $(HAL_SOC_DIR),$(wildcard $(HAL_SOC_DIR)/$(1))),$(HAL_DIR)/$(1))

# The crypto tier is part of the output path, not just the object list.
profile_says = $(shell grep -Eq '^[[:space:]]*#[[:space:]]*define[[:space:]]+$(1)[[:space:]]+$(2)[[:space:]]*(/\*.*)?$$' \
                       $(BOARD_DIR)/board_profile.h && echo 1)
#
# A board whose profile turns a feature on only for a named row (mps2-an505's I2C=1) lists it in BOARD_FEATURES_ON from profile.mk, beside the -D that board_profile.h tests; its #else still says 0, which the grep would read.
feature_off  = $(if $(filter $(1),$(BOARD_FEATURES_ON)),,$(call profile_says,TFW_FEATURE_$(1),0))

# sched.c asks tone.c and pwm.c which pins they drive, so the row without the feature links its stand-in.
TONE_SRCS := $(if $(call feature_off,TONE),src/caps/tone_none.c,src/caps/tone.c $(call hal_src,hal_tone.c))

# PWM.
PWM_SRCS := $(if $(call feature_off,PWM),src/caps/pwm_none.c,src/caps/pwm.c $(call hal_src,hal_pwm.c))

# EEPROM and pulse measurement, each its own command family over its own HAL entry points.
STORAGE_SRCS := $(if $(call feature_off,EEPROM),,src/caps/storage.c)

# The EEPROM HAL, one file on every board: hal_src picks the SoC's copy where the family is on and the SoC has one, else the architecture's.
SOC_EEPROM_SRCS_stm32h5 := src/hal/cortex-m/stm32h5/ee_flash.c src/hal/cortex-m/stm32h5/ee_flash_port.c \
                           boot/hal/cortex-m/stm32h5/h5_flash.c
SOC_EEPROM_SRCS_mcxn94x := boot/hal/cortex-m/mcxn94x/mcxn_flash.c
SOC_EEPROM_SRCS_rp2350  := boot/hal/cortex-m/rp2350/rp_flash.c boot/hal/cortex-m/rp2350/rp_flash_rom.c \
                           boot/hal/cortex-m/rp2350/rp_rom_lookup.c
EEPROM_HAL_SRCS := $(if $(call feature_off,EEPROM),$(wildcard $(HAL_DIR)/hal_eeprom.c),\
                     $(wildcard $(call hal_src,hal_eeprom.c)) \
                     $(if $(wildcard $(HAL_SOC_DIR)/hal_eeprom.c),$(SOC_EEPROM_SRCS_$(SOC))))
# The pulse timer is the HAL's hal_pulse.c (AVR, Cortex-M), compiled only where the feature is on; the ESP32 names its own of two (ARCH_PULSE_SRCS in mk/arch/esp32.mk), so a file the arch lists is left to the arch.
PULSE_SRCS   := $(if $(call feature_off,PULSE),,src/caps/pulse.c \
                  $(filter-out $(ARCH_HAL_OPTIONAL),$(wildcard $(call hal_src,hal_pulse.c))))

# The three buses, gated as one unit because they are one translation unit.
BUS_OFF  := $(and $(call feature_off,I2C),$(call feature_off,SPI),$(call feature_off,ONEWIRE))
# main.c calls tfw_bus_init unconditionally (no #if there, by the same rule as everywhere else): bus.c provides it when any bus is on, and bus_none.c, a no-op, provides the same symbol when BUS_OFF, so exactly one is always linked.
BUS_SRCS := $(if $(BUS_OFF),src/caps/bus_none.c,src/caps/bus.c $(call hal_src,hal_bus.c) $(ARCH_BUS_SRCS))
# bus.c asks tfw_bus_i2c_held which addresses a linked driver holds (src/caps/bus.h).
BUS_HELD_SRCS = $(if $(BUS_OFF),,$(if $(filter src/crypto/optiga/optiga_i2c.c,$(CRYPTO_SRCS)),,src/caps/bus_held_none.c))

# The byte link.
UART_SRCS := $(if $(call profile_says,TFW_UART_SOFT,1), \
                  $(call hal_src,hal_uart_soft.c),$(call hal_src,hal_uart.c))

# What the transport reads frames from: the UART alone, or the UART and a TCP connection through a WIZnet shield, issue, docs/ethernet-transport/.
ETH ?= 0
ifeq ($(ETH),1)
ifeq ($(ETH_CHIP),)
$(error ETH=1 but $(BOARD_DIR)/profile.mk names no ETH_CHIP -- this board has no Ethernet support)
endif
ETH_CHIPS := $(basename $(notdir $(filter-out src/net/w5x00.c src/net/netcfg.c src/net/dhcp.c src/net/dhcp_none.c,$(wildcard src/net/*.c))))
ifeq ($(filter $(ETH_CHIP),$(ETH_CHIPS)),)
$(error unknown ETH_CHIP "$(ETH_CHIP)" -- expected one of: $(ETH_CHIPS))
endif
LINK_SRCS := src/proto/link_eth.c src/net/w5x00.c src/net/netcfg.c src/net/$(ETH_CHIP).c
LINK_DEFS := -DTFW_FEATURE_ETHERNET=1
else
LINK_SRCS := src/proto/link_serial.c
LINK_DEFS :=
endif

# Where an Ethernet image's address comes from: DHCP=1 links the RFC 2131 client (src/net/dhcp.c) for a network block whose flags ask for a lease; otherwise dhcp_none.c takes the block's own addresses and refuses one that asks.
DHCP ?= 0
ifeq ($(DHCP),1)
ifneq ($(ETH),1)
$(error DHCP=1 needs ETH=1 -- the client runs on the Ethernet controller)
endif
LINK_SRCS += src/net/dhcp.c
else ifeq ($(ETH),1)
LINK_SRCS += src/net/dhcp_none.c
endif

# The SoC's own Ethernet MAC under lwIP NO_SYS: ETH_MAC=1 links the SoC's hal_eth_netif.c and lwIP's core, IPv4 and Ethernet sources (third_party/lwip, pinned in its VERSION), and the main loop polls the interface; the console prints "eth: dhcp bound" on a lease.
ETH_MAC ?= 0
LWIP_DIR := third_party/lwip/src

## lwip-check: the vendored lwIP is byte-identical to upstream at its VERSION's commit (third_party/lwip/SHA256SUMS)
.PHONY: lwip-check lwip-upstream-check
lwip-check: lwip-upstream-check
	@python3 -B scripts/vendor_sums.py third_party/lwip

## lwip-upstream-check: every vendored lwIP file (src/, COPYING, README) is byte-identical to the upstream release archive (SHA-256 checked) and to upstream git at LWIP_UPSTREAM_COMMIT
LWIP_ARCHIVE_URL     ?= https://github.com/lwip-tcpip/lwip/archive/refs/tags/STABLE-2_2_1_RELEASE.tar.gz
LWIP_ARCHIVE_SHA256  := ce0b7461c0ad9602c376f0bf07c5eb7253b48c7bf66f011c6bf3e2a96731c539
LWIP_UPSTREAM_URL    ?= https://github.com/lwip-tcpip/lwip
LWIP_UPSTREAM_COMMIT := 77dcd25a72509eb83f72b033d219b1d40cd8eb95
lwip-upstream-check:
	@python3 -I -B scripts/lwip_upstream_check.py --archive third_party/lwip $(LWIP_ARCHIVE_URL) $(LWIP_ARCHIVE_SHA256)
	@python3 -B scripts/lwip_upstream_check.py third_party/lwip $(LWIP_UPSTREAM_URL) $(LWIP_UPSTREAM_COMMIT)
ifeq ($(ETH_MAC),1)
ifeq ($(wildcard $(HAL_SOC_DIR)/hal_eth_netif.c),)
$(error ETH_MAC=1 but $(HAL_SOC_DIR) has no hal_eth_netif.c -- this SoC has no MAC driver)
endif
ifeq ($(ETH),1)
$(error ETH_MAC=1 and ETH=1 both name the image's link -- pick one)
endif
LINK_SRCS := $(HAL_SOC_DIR)/hal_eth_wire.c
ETH_MAC_SRCS := $(HAL_SOC_DIR)/hal_eth_netif.c $(HAL_SOC_DIR)/hal_eth_wire_tcp.c \
  $(HAL_SOC_DIR)/hal_eth_sign_yield.c src/net/netcfg.c \
  $(addprefix $(LWIP_DIR)/core/,init.c def.c inet_chksum.c ip.c mem.c memp.c netif.c \
    pbuf.c tcp.c tcp_in.c tcp_out.c timeouts.c udp.c) \
  $(addprefix $(LWIP_DIR)/core/ipv4/,acd.c dhcp.c etharp.c icmp.c ip4.c ip4_addr.c ip4_frag.c) \
  $(LWIP_DIR)/netif/ethernet.c
ETH_MAC_INC  := -I$(LWIP_DIR)/include -I$(HAL_SOC_DIR) -I$(HAL_SOC_DIR)/lwip-port
ETH_MAC_DEFS := -DTFW_CM_ETH_MAC=1
else
ETH_MAC_SRCS :=
ETH_MAC_DEFS :=
endif

# hal_eeprom.c is always present, but a SoC may have its own (nrf54l: the window is RRAM, which a plain store does not program).

# The HAL modules that are chosen rather than always present.
HAL_OPTIONAL := $(foreach d,$(HAL_DIR) $(HAL_SOC_DIR),$(d)/hal_tone.c $(d)/hal_pwm.c $(d)/hal_pulse.c \
                  $(d)/hal_bus.c $(d)/hal_uart.c $(d)/hal_uart_soft.c $(d)/hsm_port.c \
                  $(d)/hsm_intake.c $(d)/hal_eeprom.c $(d)/hal_eth_netif.c \
                  $(d)/hal_eth_wire.c $(d)/hal_eth_wire_tcp.c \
                  $(d)/hal_eth_sign_yield.c \
                  $(d)/hal_clock.c $(d)/hal_clock_tfm.c) $(ARCH_HAL_OPTIONAL) \
                $(SOC_EEPROM_SRCS_$(SOC))

# Provisioning commands are a JIG image, never a production one.
PROVISION ?= 0
# A tier with no provisioning backend says so here (PROV_BACKEND := none) beside the $(error) that refuses its PROVISION=1; provision-backend prints it, so prov-absent-check plans no jig image the build would refuse.
PROV_BACKEND :=
ifeq ($(PROVISION),1)
PROV_SRCS   = src/caps/provision.c $(or $(ARCH_PROV_SRCS_$(CRYPTO)),src/caps/provision_atecc.c)
PROV_DEFS  := -DTFW_FEATURE_PROVISION=1
else
PROV_SRCS  :=
PROV_DEFS  :=
endif

# The tier default is the BOARD'S, when the board has an opinion.
CRYPTO ?= soft

# A tier a board's profile refuses (BOARD_REFUSED_TIERS) is not built, not even on request: the ATmega328P is supported only with a secure element, so CRYPTO=soft there, or CRYPTO=auto with the soft root linked beside the element, is an image nobody supports.
ifneq ($(filter $(CRYPTO),$(BOARD_REFUSED_TIERS)),)
$(error CRYPTO=$(CRYPTO) is refused on $(BOARD) -- the board is supported only with a secure element, its $(BOARD_TIERS) tier)
endif

# MEASURE_SOFT_CSR=1 (the soft tier, below) measures the one soft AVR row left, the ATmega2560's.
MEASURE_SOFT_CSR       ?= 0
MEASURE_SOFT_CSR_BOARD := atmega2560
ifeq ($(MEASURE_SOFT_CSR),1)
ifneq ($(BOARD),$(MEASURE_SOFT_CSR_BOARD))
$(error MEASURE_SOFT_CSR=1 is refused on $(BOARD) -- it measures what ATTEST_CSR costs a soft image on the $(MEASURE_SOFT_CSR_BOARD)'s budget only)
endif
ifneq ($(CRYPTO),soft)
$(error MEASURE_SOFT_CSR=1 measures CRYPTO=soft, not CRYPTO=$(CRYPTO))
endif
endif

# The soft root's identity, linked by the soft and auto tiers: `p256` is the ES256 DeviceID, derived from the UDS (src/crypto/deviceid_p256.c) and signed with the vendored micro-ecc; `hmac` is the HMAC signer the soft root had before, kept for a board whose profile says the P-256 code does not fit (the ATmega328P, and the ATmega32U4 until its fit is measured).
SOFT_ID_DEFAULT   := $(or $(BOARD_SOFT_ID),p256)
SOFT_ID           ?= $(SOFT_ID_DEFAULT)
SOFT_ID_SRCS_p256 := src/crypto/soft/id_p256.c src/crypto/deviceid_p256.c \
                     src/third_party/micro-ecc/uECC.c
SOFT_ID_SRCS_hmac := src/crypto/soft/id_hmac.c
SOFT_ID_SRCS      := $(or $(SOFT_ID_SRCS_$(SOFT_ID)),$(error unknown SOFT_ID "$(SOFT_ID)" -- expected p256 or hmac))

ifeq ($(CRYPTO),soft)
CRYPTO_SRCS := src/crypto/sha256.c src/crypto/soft/provider.c src/crypto/soft/uds_flash.c $(SOFT_ID_SRCS)
ALIAS_SRCS  :=
ALIAS_DEFS  :=
# MEASURE_SOFT_CSR=1 is a measurement, never a row: it links the alias builder and ATTEST_CSR into a soft image only to read what they cost on the ATmega2560's budget (MEASURE_SOFT_CSR_BOARD above).
# A board that names ALIAS_CERT in BOARD_FEATURES_ON links both in every soft image it builds (#283, mps2-an505).
ifneq ($(filter 1,$(MEASURE_SOFT_CSR))$(filter ALIAS_CERT,$(BOARD_FEATURES_ON)),)
ALIAS_SRCS  := src/caps/alias.c src/caps/alias_tmpl_v1.c src/caps/tmpl.c src/caps/tmpl_digest.c src/caps/uccs.c src/caps/csr.c
ALIAS_DEFS  := -DTFW_FEATURE_ALIAS_CERT=1 -DTFW_FEATURE_ATTEST_CSR=1
endif
# No operator-signature session on this tier: see TFW_FEATURE_AUTH_SESSION in config.h and auth_session_none.c.
AUTH_SRCS   := src/core/auth_session_none.c
AUTH_DEFS   :=
else ifeq ($(CRYPTO),none)
# The unattested tier (src/crypto/none/provider.c).
CRYPTO_SRCS := src/crypto/none/provider.c
ALIAS_SRCS  :=
ALIAS_DEFS  :=
AUTH_SRCS   := src/core/auth_session_none.c
AUTH_DEFS   :=
else ifneq ($(filter $(CRYPTO),atecc608a auto),)
CRYPTO_SRCS := src/crypto/sha256.c src/crypto/atecc608a/atecc.c src/crypto/atecc608a/provider.c
# The Mega's runtime tier: everything the element image links, and the soft provider beside it, each renamed per object by CRYPTO_RENAME below; src/crypto/auto/provider.c chooses one at init, the element when one answers, else the soft root.
ifeq ($(CRYPTO),auto)
CRYPTO_SRCS += src/crypto/soft/provider.c src/crypto/soft/uds_flash.c src/crypto/auto/provider.c \
               $(SOFT_ID_SRCS)
endif
# The alias certificate rides with the tier that can sign one, and only on a board with room for it.
ALIAS_OFF   := $(call feature_off,ALIAS_CERT)
ifeq ($(ALIAS_OFF),1)
ALIAS_SRCS  :=
ALIAS_DEFS  :=
else
ALIAS_SRCS  := src/caps/alias.c src/caps/alias_tmpl_v1.c src/caps/tmpl.c src/caps/tmpl_digest.c src/caps/uccs.c
ALIAS_DEFS  := -DTFW_FEATURE_ALIAS_CERT=1
# ATTEST_CSR reads its fixed headers out of the alias template, so it is only ever selected beside it; a profile can still say no to it alone.
ifneq ($(call feature_off,ATTEST_CSR),1)
ALIAS_SRCS  += src/caps/csr.c
ALIAS_DEFS  += -DTFW_FEATURE_ATTEST_CSR=1
endif
endif
# The operator-signature auth session.
AUTH_OFF    := $(call feature_off,AUTH_SESSION)
ifeq ($(AUTH_OFF),1)
AUTH_SRCS   := src/core/auth_session_none.c
AUTH_DEFS   :=
else
AUTH_SRCS   := src/core/auth_session.c $(if $(filter auto,$(CRYPTO)),src/core/auth_session_auto.c)
AUTH_DEFS   := -DTFW_FEATURE_AUTH_SESSION=1
endif
else ifeq ($(CRYPTO),optiga)
# The OPTIGA Trust M tier (row optiga-trust-m, docs/multi-arch/adr-optiga-trust-m-onboarding.md): the I2C transport, the read-only command layer and the provider over them, with the shared software SHA-256.
CRYPTO_SRCS := src/crypto/sha256.c src/crypto/optiga/optiga_i2c.c src/crypto/optiga/optiga_cmd.c \
               src/crypto/optiga/optiga_crypto.c
# No alias certificate: its builder names the element's public key, which this provider cannot read (pubkey is TFW_ERR_UNSUPPORTED; the key is in the factory certificate, and X.509 is go-xkms's).
ALIAS_SRCS  :=
ALIAS_DEFS  :=
ifeq ($(call feature_off,AUTH_SESSION),1)
AUTH_SRCS   := src/core/auth_session_none.c
AUTH_DEFS   :=
else
AUTH_SRCS   := src/core/auth_session.c
AUTH_DEFS   := -DTFW_FEATURE_AUTH_SESSION=1
endif
# No provisioning image: every PROV_* backend writes the element, which the ADR's onboarding rule 6 forbids until question 4 is decided.
ifeq ($(call feature_off,I2C),1)
$(error CRYPTO=optiga needs the I2C bus -- $(BOARD) has it off (a board that turns it on per row, as mps2-an505 does, takes I2C=1))
endif
PROV_BACKEND := none
ifeq ($(PROVISION),1)
$(error PROVISION=1 has no backend on CRYPTO=optiga -- provisioning writes the element, which the OPTIGA ADR forbids until the owner rules)
endif
else ifneq ($(filter $(CRYPTO),$(ARCH_CRYPTO_TIERS)),)
# A tier the architecture provides, because its provider drives that architecture's own key hardware, the ESP32's HMAC peripheral, say.
CRYPTO_SRCS := $(ARCH_CRYPTO_SRCS_$(CRYPTO))
# ARCH_PROV_BACKEND_<tier> := none, in the profile: a tier with nothing to provision, so no jig image.
PROV_BACKEND := $(ARCH_PROV_BACKEND_$(CRYPTO))
ifeq ($(PROV_BACKEND)$(PROVISION),none1)
$(error PROVISION=1 has no backend on CRYPTO=$(CRYPTO) -- the $(BOARD) profile names none for it)
endif
# An architecture's tier signs ES256 with its DeviceID (the ESP32's hmac-p256), so it certifies an alias as the element does (docs/esp32-p4/architecture.md 2.1), unless the board's profile says no.
ifeq ($(call feature_off,ALIAS_CERT),1)
ALIAS_SRCS  :=
ALIAS_DEFS  :=
else
ALIAS_SRCS  := src/caps/alias.c src/caps/alias_tmpl_v1.c src/caps/tmpl.c src/caps/tmpl_digest.c src/caps/uccs.c
ALIAS_DEFS  := -DTFW_FEATURE_ALIAS_CERT=1
ifneq ($(call feature_off,ATTEST_CSR),1)
ALIAS_SRCS  += src/caps/csr.c
ALIAS_DEFS  += -DTFW_FEATURE_ATTEST_CSR=1
endif
endif
ifneq ($(filter AUTH_SESSION,$(BOARD_FEATURES_ON)),)
AUTH_SRCS   := src/core/auth_session.c
AUTH_DEFS   := -DTFW_FEATURE_AUTH_SESSION=1
else
AUTH_SRCS   := src/core/auth_session_none.c
AUTH_DEFS   :=
endif
else
$(error unknown CRYPTO tier "$(CRYPTO)" -- expected none, soft, atecc608a, auto or optiga$(if $(ARCH_CRYPTO_TIERS), or $(ARCH_CRYPTO_TIERS) on $(ARCH)))
endif

# The TF-M identity backend (#608 slice 5), by file selection: TFM_NS=1 on a board whose profile.mk names TFM_IDENTITY_SRCS links the non-secure client of the DICE partition (src/tz/dice_client_psa.c), which answers ATTEST, ATTEST_CERT and ATTEST_CSR through psa_call, and CAPS reports TFW_CRYPTO_TRUSTZONE (owner question 323).
# The soft builders stay linked, their three handlers renamed out of the dispatch's way, and the provider's tier is renamed under the client's, so commands.def and the C carry no conditional.
# TFM_NS_INCLUDE is the non-secure interface make tfm-secure installs (psa/client.h, psa_manifest/sid.h), TFM_NS_LIBS its psa_call; the TF-M image layout and signing are slice 9's.
TFM_NS ?= 0
ifeq ($(TFM_NS),1)
ifeq ($(strip $(TFM_IDENTITY_SRCS)),)
$(error TFM_NS=1: $(BOARD) has no TF-M identity backend (TFM_IDENTITY_SRCS in its profile.mk))
endif
ifeq ($(wildcard $(TFM_NS_INCLUDE)/psa/client.h),)
$(error TFM_NS=1 needs TFM_NS_INCLUDE, the interface/include directory make tfm-secure installs, with psa/client.h in it)
endif
TFM_NS_SRCS := $(TFM_IDENTITY_SRCS)
# The client answers ATTEST_CERT and ATTEST_CSR whatever CRYPTO links, so both are in the dispatch and in CAPS.
ALIAS_DEFS  := -DTFW_FEATURE_ALIAS_CERT=1 -DTFW_FEATURE_ATTEST_CSR=1
# TF-M's BL2 boots this image, not tfw-boot: no boot trailer in its slot (FW_SLOT_TRAILER, size-check below).
FW_SLOT_TFW_BOOT  =
else
TFM_NS_SRCS :=
TFM_NS_LIBS :=
FW_SLOT_TFW_BOOT  = $(filter $(BOARD):%,$(BOOT_SUPPORTED))
endif
# The SoC's core clock, on a SoC that has it apart (stm32h5): set by this image, or under TF-M left as its BL2 set it.
CLOCK_SRCS := $(if $(HAL_SOC_DIR),$(wildcard $(HAL_SOC_DIR)/$(if $(filter 1,$(TFM_NS)),hal_clock_tfm.c,hal_clock.c)))

# The SUIT manifest reader and activation gate, by file selection: on the element tier, whose stored image key verifies the manifest's ES256, and only on a board whose profile.mk opts in with OTA_MANIFEST := 1, the ATmega2560 today.
ifneq ($(filter $(BOARD),atmega328p atmega32u4),)
ifeq ($(OTA_MANIFEST),1)
$(error OTA_MANIFEST=1 is refused on $(BOARD) -- the ATmega328P and ATmega32U4 link no manifest reader: tfw-boot checks the signature in the image's trailer at every boot. See docs/ota/engineering.md)
endif
endif
ifneq ($(filter $(CRYPTO)$(OTA_MANIFEST),atecc608a1 auto1),)
MANIFEST_SRCS := src/core/suit.c src/core/suit_sig_classical.c
else
MANIFEST_SRCS :=
endif

# The application-side OTA stager, by file selection.
OTA_STAGE ?= $(if $(ARCH_OTA_SRCS),1,$(if $(OTA_STORE),$(ETH),0))
ifneq ($(and $(filter 1,$(OTA_STAGE)),$(ARCH_OTA_SRCS)),)
STAGE_SRCS := $(ARCH_OTA_SRCS) src/core/ota_auth.c boot/boot_image.c
# That file also answers tfw_update_slots, the update path an application's ota_slots is checked against (src/core/update_request.h); the architecture links update_request_arch.c (ARCH_UPDATE_REQUEST := arch), which leaves it out.
STAGE_DEFS := -DTFW_FEATURE_OTA_STAGE=1 -DTFW_FEATURE_OTA_INFO=1 -DTFW_FEATURE_OTA_ACTIVATE=1 \
              -DTFW_FEATURE_OTA_CTL=1 -DTFW_ARCH_OTA=1
else ifeq ($(OTA_STAGE),1)
ifeq ($(OTA_STORE),)
$(error OTA_STAGE=1 but $(BOARD_DIR)/profile.mk names no OTA_STORE -- this board has no external store)
endif
ifeq ($(wildcard src/store/$(OTA_STORE).c),)
$(error unknown OTA_STORE "$(OTA_STORE)" -- expected one of: $(basename $(notdir $(wildcard src/store/*.c))))
endif
STAGE_SRCS := src/core/ota_stage.c src/store/$(OTA_STORE).c src/crypto/sha256.c
# A store on a bus needs the bus; the memory store (OTA_STORE := mem, the MPS2 boards) has none, and its architecture no hal_bus.c to link.
ifneq ($(OTA_STORE),mem)
STAGE_SRCS += $(HAL_DIR)/hal_bus.c
endif
# OTA_BEGIN backs the running image up to PREV where the fallback is the store and tfw-boot restores from it; the 2560 falls back to its other slot, as an MPS2 board built with BOOT_AB=1 does.
ifneq ($(filter 1,$(BOOT_AB) $(OTA_NO_PREV)),)
STAGE_SRCS += src/core/ota_prev_none.c
else
STAGE_SRCS += src/core/ota_prev.c $(EEPROM_HAL_SRCS)
endif
# OTA_ACTIVATE is every stager's: OTA_END does not write the MARK, so a single-slot board without it could never install what it staged.
STAGE_SRCS += src/core/ota_activate.c src/core/ota_auth.c
# Its manifest check where the board links the SUIT reader; the stub where it does not, which leaves the image to tfw-boot's signature.
STAGE_SRCS += $(if $(MANIFEST_SRCS),src/core/ota_manifest.c boot/boot_image.c $(BOARD_OTA_GATE_SRCS),src/core/ota_manifest_none.c)
STAGE_DEFS := -DTFW_FEATURE_OTA_STAGE=1 -DTFW_FEATURE_OTA_ACTIVATE=1
else
STAGE_SRCS := src/core/ota_stage_none.c
STAGE_DEFS :=
endif
# The output path says so only where the choice is not ETH's default, so every image that existed before keeps its path; an ARCH_OTA_SRCS image always stages.
STAGE_SUFFIX := $(if $(ARCH_OTA_SRCS),,$(if $(filter 1,$(OTA_STAGE)),$(if $(filter 1,$(ETH)),,-stage),$(if $(and $(filter 1,$(ETH)),$(OTA_STORE)),-nostage,)))
# The application's micro-ecc optimisation level (#55), apart from the boot's (mk/boot.mk UECC_OPT, which stays 0 to fit the 2560's 8 KB boot section): the application's flash has room for level 2, which takes the soft root's ATTEST_CERT mint on the 2560 from 794 s to seconds (docs/ethernet-transport/engineering.md).
# mk/boot.mk sets UECC_OPT ?= 0 after this file is included: until then an unset UECC_OPT is that 0.
FW_UECC_OPT_BOARD   := $(if $(filter atmega2560,$(BOARD)),2,0)
FW_UECC_OPT_DEFAULT := $(if $(filter atmega2560,$(BOARD)),2,$(or $(UECC_OPT),0))
FW_UECC_OPT         ?= $(FW_UECC_OPT_DEFAULT)
FW_UECC_DEFS         = $(filter-out -DuECC_OPTIMIZATION_LEVEL=%,$(UECC_DEFS)) -DuECC_OPTIMIZATION_LEVEL=$(FW_UECC_OPT)
# The soft root's identity and micro-ecc's optimisation level (FW_UECC_OPT) change a soft or auto image's objects but not its tier; a level other than the board's own (FW_UECC_OPT_BOARD, whether UECC_OPT or FW_UECC_OPT set it) names the directory.
# An image links micro-ecc through its tier (CRYPTO_SRCS) or, on an HSM board at CRYPTO=soft, through the engine's signature check (HSM_SRCS below links uECC.c beside verify_p256.c): either way the level changes uECC.o.
FW_UECC_LINKED := $(or $(filter src/third_party/micro-ecc/uECC.c,$(CRYPTO_SRCS)),$(filter 1soft,$(HSM)$(CRYPTO)))
ID_SUFFIX := $(if $(filter $(SOFT_ID_SRCS),$(CRYPTO_SRCS)),$(if $(filter-out $(SOFT_ID_DEFAULT),$(SOFT_ID)),-$(SOFT_ID)))$(if $(and $(FW_UECC_LINKED),$(filter-out $(FW_UECC_OPT_BOARD),$(FW_UECC_OPT))),-uecc$(FW_UECC_OPT))

# Likewise -ab, only on a board where two slots are a choice (BOOT_AB_OPTIONAL in profile.mk, the MPS2 boards); the 2560 always has two and keeps its paths.
AB_SUFFIX := $(if $(BOOT_AB_OPTIONAL),$(if $(filter 1,$(BOOT_AB)),-ab))
# And a bus a board turns on only for a named row (BOARD_FEATURES_ON in profile.mk: the MPS2 boards' soft:I2C=1 and soft:SPI=1), as -i2c and -spi. ALIAS_CERT is no row's: its board's every soft image has it, so it names no directory.
ROW_FEATURES       := $(filter-out ALIAS_CERT,$(BOARD_FEATURES_ON))
ROW_FEATURE_SUFFIX := $(if $(ROW_FEATURES),-$(subst $() ,-,$(shell printf '%s' \
                      '$(ROW_FEATURES)' | tr A-Z a-z)))

# Every make variable that changes the image's objects names the directory, and only where it differs from its default, so every default image keeps its path.
# The alias claims set's version 3 (#1555), below, is a path component of its
# own (uccs-v3/ between the board and the variant), never a suffix a variant
# name could also end in: a v3 image and a v1 image never share a directory.
ALIAS_UCCS_V3 ?= 0
FW_CLAIMS  := $(if $(filter 1,$(ALIAS_UCCS_V3)),uccs-v3/)
# An application's name may itself hold a hyphen and a word a later suffix
# spells (demo-uecc0), so in a version 3 variant the application is the last
# component: everything after its -app- is its name, and every build option
# is named before it (review #1659). A version 1 variant keeps its path.
# A version 3 variant names the security-event record too (-hsm): the claims set
# with the record and the one without are two images of one board and tier. The
# engine that keeps the record is linked on CRYPTO=soft alone (HSM_SRCS below), so
# HSM=1 on another tier names nothing.
FW_HSM_SUFFIX := $(if $(filter 1soft,$(HSM)$(CRYPTO)),-hsm)
FW_VARIANT_POST := $(if $(filter 1,$(MEASURE_SOFT_CSR)),-csr,)$(ID_SUFFIX)
FW_VARIANT := $(CRYPTO)$(if $(filter 1,$(PROVISION)),-prov,)$(if $(filter 1,$(ETH)),-eth-$(ETH_CHIP),)$(if $(filter 1,$(DHCP)),-dhcp,)$(if $(filter 1,$(ETH_MAC)),-ethmac,)$(STAGE_SUFFIX)$(AB_SUFFIX)$(ROW_FEATURE_SUFFIX)$(if $(filter 1,$(ALIAS_UCCS_V3)),$(FW_HSM_SUFFIX)$(FW_VARIANT_POST)$(APP_SUFFIX),$(APP_SUFFIX)$(FW_VARIANT_POST))
FW_DIR     := $(BUILD_DIR)/$(BOARD)/$(FW_CLAIMS)$(FW_VARIANT)
TARGET     := $(FW_DIR)/trusted-firmware
# Version 3's build-written headers (below) and the name its tag-id is drawn
# from: the layout header every v3 object may include, and the id header only
# alias_tmpl_v3.c includes.
ALIAS_V3_ID_DIR   := $(FW_DIR)/alias-v3
ALIAS_V3_ID_H     := $(ALIAS_V3_ID_DIR)/alias_v3_id.h
ALIAS_V3_LAYOUT_H := $(ALIAS_V3_ID_DIR)/alias_v3_layout.h
# Under TFM_NS=1 the image mints nothing (TF-M's secure partition does), so no
# object of it includes the id header: that names the image's reference alone.
ALIAS_V3_ID_OBJ   := $(if $(filter 1,$(TFM_NS)),,$(FW_DIR)/src/caps/alias_tmpl_v3.o)
ALIAS_V3_TAG_NAME  = tfw:$(BOARD):$(CRYPTO):$(or $(APP_NAME),none):$(VERSION)

# The row, for the bench images that compile with FW_CFLAGS in a directory of their own (mk/bench.mk, mk/platform-bake.mk, mk/wiznet-probe.mk): FW_CFLAGS carries every row flag's defines, so a row flag reaches their objects too.
FW_ROW        := $(FW_CLAIMS)$(FW_VARIANT)
FW_ROW_FLAGS  := CRYPTO PROVISION ETH ETH_CHIP DHCP ETH_MAC OTA_STAGE MEASURE_SOFT_CSR SOFT_ID UECC_OPT FW_UECC_OPT APP_DIR SPI ALIAS_UCCS_V3
FW_ROW_SUFFIX := $(if $(filter command environment override,$(foreach v,$(FW_ROW_FLAGS),$(firstword $(origin $(v))))),-$(FW_ROW))

# The toolchain binaries and the flags that name a machine, an optimisation policy and a link placement are the architecture's (mk/arch/$(ARCH).mk).
FW_INCLUDES := -Iinclude -Isrc -Isrc/proto -Isrc/crypto -Iboot -I$(HAL_DIR) -I$(BOARD_DIR)

# The board's update path has two slots where tfw-boot runs two (tfw/config.h's default is one); the firmware and an application both count them.
OTA_SLOT_DEFS := $(if $(filter 1,$(BOOT_AB)),-DTFW_OTA_SLOTS=2u)

# The reproducibility flags are not optional.
FW_CFLAGS := -std=c11 $(ARCH_MACH_CFLAGS) $(ARCH_OPT_CFLAGS) \
             -Wall -Wextra -Werror -Wconversion -Wshadow \
             -Wpointer-arith -Wcast-qual -Wstrict-prototypes \
             -ffile-prefix-map=$(CURDIR)=. \
             $(FW_INCLUDES) \
             -DTFW_BOARD_HEADER='"board_profile.h"' $(PROV_DEFS) $(ALIAS_DEFS) $(AUTH_DEFS) \
             $(LINK_DEFS) $(STAGE_DEFS) $(APP_DEFS) $(BOARD_DEFS) $(ETH_MAC_DEFS) $(OTA_SLOT_DEFS)

# The CDI handoff block's placement is the architecture's: see ARCH_FW_PLACEMENT_LDFLAGS, which is empty on a board with no RAM_END.
FW_LDFLAGS := $(strip $(ARCH_LDFLAGS) $(ARCH_FW_PLACEMENT_LDFLAGS))

# The identity sources follow the same RAM_END gate, by file selection rather than a conditional in main.c, main.c is not one of the four places a target conditional is permitted.
ifneq ($(RAM_END)$(ARCH_HANDOFF),)
IDENTITY_SRCS := src/core/handoff.c src/core/platform_id.c \
                 $(if $(filter src/crypto/soft/id_p256.c,$(CRYPTO_SRCS)),src/core/handoff_seed.c,src/core/handoff_seed_none.c) \
                 $(if $(filter atecc608a optiga none,$(CRYPTO)),src/core/handoff_cdi_none.c,src/core/handoff_cdi.c) \
                 src/core/update_request.c \
                 boot/boot_handoff.c boot/boot_platform.c boot/boot_request.c
else
IDENTITY_SRCS := src/core/handoff_none.c src/core/platform_id_none.c \
                 src/core/update_request_none.c
endif
# A bootloader that hands off but opens no update session (ESP-IDF's, until its OTA is wired to the wire) takes no request either, so RESET(1) is refused rather than quietly behaving as a soft reset.
ifeq ($(BOOT_AB),1)
IDENTITY_SRCS += src/core/ota_trial.c src/core/ota_trial_block.c
else ifneq ($(ARCH_OTA_SRCS),)
IDENTITY_SRCS += src/core/ota_trial.c
else
IDENTITY_SRCS += src/core/ota_trial_none.c
endif
# OTA_INFO, OTA_AUTH and OTA_CONFIRM, by file selection: on every image whose tfw-boot runs the trial (BOOT_AB), whether the application stages the update or tfw-boot's own session installs it. OTA_ACTIVATE is the stager's (STAGE_SRCS above).
ifeq ($(BOOT_AB),1)
OTACTL_SRCS := src/core/ota_ctl.c src/core/ota_auth.c boot/boot_trial.c boot/boot_image.c
# The floor OTA_INFO reports is the one tfw-boot enforces, and this build does not know which tfw-boot is on the part: BOOT_TIER is the bootloader's, and a CRYPTO=soft image runs under an element boot. Where either can be there, the image links both floors and ota_floor_auto.c picks by the tier in tfw-boot's handoff, whatever CRYPTO is; a board with no element tier has the platform block's floor alone.
ifneq ($(filter atecc608a auto,$(BOARD_TIERS) $(CRYPTO)),)
OTACTL_SRCS += src/core/ota_floor_auto.c src/core/ota_floor_atecc.c src/core/ota_floor_eeprom.c \
               src/crypto/atecc608a/atecc.c $(call hal_src,hal_bus.c)
# Both define tfw_otactl_floor. Patterns, so that the benchmark's objects (mk/bench.mk) are renamed too; the same names as FLOOR_RENAME's for CRYPTO=auto below.
%/src/core/ota_floor_atecc.o:  FW_CFLAGS += -Dtfw_otactl_floor=tfw_otactl_floor_element
%/src/core/ota_floor_eeprom.o: FW_CFLAGS += -Dtfw_otactl_floor=tfw_otactl_floor_soft
else
OTACTL_SRCS += src/core/ota_floor_eeprom.c
endif
FW_CFLAGS   += -DTFW_FEATURE_OTA_CTL=1
else
OTACTL_SRCS :=
endif
# ARCH_UPDATE_REQUEST := arch is the same refusal with tfw_update_slots left to the architecture's OTA file (update_request_arch.c), by file, not by a conditional in the core file.
ifneq ($(filter none arch,$(ARCH_UPDATE_REQUEST)),)
IDENTITY_SRCS := $(filter-out src/core/update_request.c boot/boot_request.c,$(IDENTITY_SRCS)) \
                 src/core/update_request_$(ARCH_UPDATE_REQUEST).c
endif
# One update path per image on the A/B part, by file selection.
ifeq ($(BOOT_AB)$(OTA_STAGE),11)
ifneq ($(filter src/core/update_request.c,$(IDENTITY_SRCS)),)
IDENTITY_SRCS := $(filter-out src/core/update_request.c,$(IDENTITY_SRCS)) \
                 src/core/update_request_store.c
endif
endif
# The tamper-response engine, by file selection: a board whose profile.mk says HSM := 1 links the engine, its SUIT reader, the channel's commands (HSM_* in commands.def) and the loop main.c polls, behind the SoC's hsm_port.c (in HAL_SOC_DIR, HAL_OPTIONAL so it is linked here and nowhere else).
ifeq ($(HSM)$(CRYPTO),1soft)
HSM_SRCS := src/core/suit.c src/core/suit_sig_classical.c src/core/suit_integrated.c src/core/hsm_payload.c \
            src/core/hsm_engine.c src/core/hsm_cmd.c src/core/hsm_loop.c \
            src/core/hsm_notice.c src/core/crc32.c \
            src/core/hsm_record.c src/core/hsm_store_ram.c \
            src/crypto/soft/verify_p256.c src/third_party/micro-ecc/uECC.c \
            $(wildcard $(HAL_SOC_DIR)/hsm_port.c) $(wildcard $(HAL_SOC_DIR)/hsm_intake.c)
HSM_DEFS := -DTFW_FEATURE_HSM=1
$(FW_DIR)/src/crypto/soft/provider.o: FW_CFLAGS += -Dtfw_crypto_verify_operator=tfw_crypto_soft_verify_refused
$(FW_DIR)/src/crypto/soft/verify_p256.o: FW_CFLAGS += -Isrc/third_party/micro-ecc
else
HSM_SRCS := src/core/hsm_loop_none.c
HSM_DEFS :=
endif
FW_CFLAGS += $(HSM_DEFS)
# The alias claims set's version, by file (#283): an image that keeps the
# security-event record links alias_tmpl_v2.c, whose claims set carries the
# record's digest, and names its numbers' header to alias_tmpl.h; every other
# image keeps version 1 and the default in tfw/config.h. ALIAS_UCCS_V3=1
# (below) takes version 3 in place of either. HSM needs CRYPTO=soft,
# so two builds reach this rule: a board that names ALIAS_CERT (above), and the
# ATmega2560 measurement, MEASURE_SOFT_CSR=1 HSM=1.
ifneq ($(if $(filter 1,$(ALIAS_UCCS_V3)),,$(HSM_DEFS)),)
ifneq ($(filter src/caps/alias_tmpl_v1.c,$(ALIAS_SRCS)),)
ALIAS_SRCS := $(filter-out src/caps/alias_tmpl_v1.c,$(ALIAS_SRCS)) \
              src/caps/alias_tmpl_v2.c src/caps/uccs_v2.c src/core/hsm_digest.c
FW_CFLAGS += -DTFW_ALIAS_TMPL_HEADER='"alias_tmpl_v2.h"'
endif
endif
# Version 3 (#1555, the claims-layout ADR), chosen with ALIAS_UCCS_V3=1 (set
# above FW_DIR, which takes -v3 from it: v1 and v3 objects never share a
# directory, so a v3 build never links an object compiled for v1's claims
# buffer): the claims set names each layer and the board, and the alias
# builder is alias_tmpl_v3.c. The layer set is the image's (ADR decision 2): an
# image with an application (APP_NAME, mk/app.mk) carries "fw" and "app" and
# names alias_tmpl_v3_app.h, every other image "fw" alone and alias_tmpl_v3.h.
# An image that keeps the security-event record (HSM=1) carries its digest too:
# it names the same header's _hsm counterpart and links src/core/hsm_digest.c.
# Selection applies where the certificate is minted:
# an image that links no alias builder is refused, never quietly left on
# version 1. Under TFM_NS=1 the certificate is minted in TF-M's secure
# partition (make tfm-secure, src/tz/tfm/CMakeLists.txt), so this image keeps
# its sources and its bytes and gets its tag-id and version alone, for its own
# reference (make tfm-ns-image); a run of the TF-M goals alone links no image of
# its own, so no tier of the board is refused there. ESP-IDF's component takes the
# sources and the template header chosen here (make esp32-build,
# mk/arch/esp32-targets.mk); the headers, the tag-id and the reference are
# that build's own, since layer 0 measures a sealed binary and not a HEX.
ALIAS_V3_TMPL_H = alias_tmpl_v3$(if $(APP_NAME),_app)$(if $(HSM_DEFS),_hsm).h
ifeq ($(ALIAS_UCCS_V3),1)
# The version's characters are the Makefile's check, on every build (review
# #1645 round 3); it reaches the generator through the environment
# (TFW_ALIAS_V3_VERSION, below), never a shell's quotes, and
# scripts/ref_coswid.py checks the length version 3 can carry.
# The application's reference, whatever set it (app.mk, or the command line,
# where the Makefile pinned it to its text): 64 hex digits, or none (make
# coswid-ref refuses an application without one). The identity below takes it
# as checked here.
ALIAS_V3_HEX := 0 1 2 3 4 5 6 7 8 9 a b c d e f A B C D E F
ALIAS_V3_SPACED = $(if $(2),$(call ALIAS_V3_SPACED,$(subst $(firstword $(2)),$(firstword $(2)) ,$(1)),$(wordlist 2,99,$(2))),$(1))
ifneq ($(and $(APP_NAME),$(APP_EVIDENCE_REF)),)
ifneq ($(call VERSION_DROP,$(APP_EVIDENCE_REF),$(ALIAS_V3_HEX)),)
$(error ALIAS_UCCS_V3=1: APP_EVIDENCE_REF must be 64 hex digits (the application's evidence digest); it holds others)
endif
ifneq ($(words $(call ALIAS_V3_SPACED,$(APP_EVIDENCE_REF),$(ALIAS_V3_HEX))),64)
$(error ALIAS_UCCS_V3=1: APP_EVIDENCE_REF must be 64 hex digits (the application's evidence digest); it holds $(words $(call ALIAS_V3_SPACED,$(APP_EVIDENCE_REF),$(ALIAS_V3_HEX))))
endif
endif
ifeq ($(TZ),1)
$(error ALIAS_UCCS_V3=1: the TZ=1 split build (tz-firmware) does not measure its own secure and non-secure images yet, so its claims set would name a measurement and tag-id of no image it ships; build without TZ=1)
endif
ALIAS_V3_TFM_RUN := $(if $(MAKECMDGOALS),$(if $(filter-out tfm-% integration-test-tfm-wire,$(MAKECMDGOALS)),,1))
ifeq ($(filter 1,$(TFM_NS) $(ALIAS_V3_TFM_RUN)),)
ifeq ($(filter src/caps/alias_tmpl_v1.c,$(ALIAS_SRCS)),)
$(error ALIAS_UCCS_V3=1: $(BOARD) CRYPTO=$(CRYPTO) links no alias certificate builder, so it has no version-3 claims set to mint)
endif
ALIAS_SRCS := $(filter-out src/caps/alias_tmpl_v1.c,$(ALIAS_SRCS)) \
              src/caps/alias_tmpl_v3.c src/caps/uccs_v3.c src/core/writer16.c \
              $(if $(HSM_DEFS),src/core/hsm_digest.c)
FW_CFLAGS += -DTFW_ALIAS_TMPL_HEADER='"$(ALIAS_V3_TMPL_H)"' \
             -I$(ALIAS_V3_ID_DIR)
endif
# The software version's length and the DER length forms it decides are in a
# header the build writes from VERSION and the layer set alone
# (scripts/ref_coswid.py --layout-header, alias_v3_layout.h), which
# alias_tmpl_v3.h and its counterparts include, so alias.c, csr.c and
# dispatch.c see them. No layout number depends on the tag-id, a fixed 16
# bytes. The tag-id and the version's bytes are in a second header
# (--id-header, alias_v3_id.h) that alias_tmpl_v3.c alone includes (review
# #1645 decision (a)): a new tag-id recompiles that one object.
#
# The tag-id is the image's reference tag's (ADR decision 2, make coswid-ref,
# which reads it back from this header): a name-based UUID (RFC 9562 version
# 5) over the board, the tier, the application, the version and a digest of
# what is built, so every image with its own reference measurements has its
# own. The build has two steps (review #1645 item 1). First every object that
# does not include the id header compiles, each with its own flags (its
# stamp, below). Then the digest is taken over what is really built: those
# objects' bytes in link order (the firmware's, then the application's), the
# link scripts and link flags, every file a probe link of those objects opens
# by its bytes (the linker's --verbose list: the crt object, the toolchain's
# libraries and default script, -l and TFM_NS_LIBS archives, INCLUDE'd
# scripts; review #1645 round 3), the compiler's, linker's and objcopy's
# versions (the probe and the version queries run under LC_ALL=C, so a
# translated trace or banner neither breaks nor moves the tag-id; review #1645
# round 4) and the HEX's objcopy flags, alias_tmpl_v3.c's own inputs (the compiler's
# -MM list for it: the source and every header it reads but the id header)
# and its compile flags, the validated application digest (APP_EVIDENCE_REF,
# checked above) and VERSION. Then the header is written, alias_tmpl_v3.o
# compiles against it, and the image links. Each path is named relative to
# the checkout, the image directory (obj/) or the application (app/), and the
# flags lose those absolute paths, so two checkouts of one tree in two
# directories agree; the objects hold no path (-ffile-prefix-map). The header
# is rewritten only when its bytes change; a generator that fails fails the
# build (a recipe, never $(shell), whose status make discards). A response
# file (@file, -Wl,@file, -Xlinker @file, quoted or not) in a flag variable
# the compile, the link, the application or the identity reads is refused
# when the header is generated (review #1645 rounds 5 and 6): the compiler
# and the linker expand it, but the identity would see only its name, so a
# changed option in it (an AVR relaxation) would move the image and not its
# tag-id. Any "@" in such a variable is refused, with no parsing of quotes or
# words; ALIAS_V3_AT_VARS names the variables that carry one.
ALIAS_V3_COMMA    := ,
ALIAS_V3_FLAG_VARS := FW_CFLAGS FW_LDFLAGS TFM_NS_LIBS APP_FW_CFLAGS FW_HEX_FLAGS
ALIAS_V3_AT_VARS   = $(strip $(foreach v,$(ALIAS_V3_FLAG_VARS),$(if $(findstring @,$($(v))),$(v))))
ALIAS_V3_LD_FILES  = $(wildcard $(filter %.ld,$(subst $(ALIAS_V3_COMMA), ,$(FW_LDFLAGS))))
# The GCC specs files the compile and the link read (review #1645 round 7):
# the driver reads them before it runs the linker, so the probe link's trace
# never names them, yet a link-only spec (an AVR relaxation) changes the image.
# Each is the file the driver itself names as read (SPECS_READ, -###) in each
# invocation: the link's and every object's compile, as each object's flags
# stamp listed them (review #1661; review #1665: uECC.o's own flags, not only
# the template's FW_CFLAGS, and the application's), so a -B search directory, a %include inside a specs file and the
# driver's own device-specs are all covered, and each is digested by its bytes,
# named by its path under the toolchain's root (ref_coswid.toolchain_root of the
# driver's install directory, passed as --input-root toolchain=ROOT, review
# #1659), never by its install path: the same toolchain at two paths gives one
# tag-id (review #1661 round 9). A specs file outside every root is named by
# its position in the order the driver reads them (ref_coswid.file_key), so
# two of one name that swap their contents move the tag-id (review #1659).
# The identity's tools text holds, beside the --version texts, the digests of
# the driver, objcopy and the programs the driver runs (lto1, lto-wrapper,
# collect2, ld) by content, so one replaced in place with the same --version
# text moves the tag-id as it moves the image it measures (review #1661 round
# 9). The driver and objcopy are each every program their command names
# (TOOL_DIGESTS, review #1659): a launcher (ccache, env) and the tool it runs.
# The files objcopy reads through its command and FW_HEX_FLAGS (an
# --add-section or --update-section FILE; FILE_DIGESTS, review #1659 round
# 13) are in the tools text by their digests too, never their paths: an edit
# to one changes the image, so it moves the tag-id.
# Each program the driver runs is the one the link runs (review #1659): asked
# of the driver with every option the link passes it, FW_LDFLAGS and
# TFM_NS_LIBS (a -B prefix in either), a bare name it answers resolved through
# PATH; one the build runs that cannot be found
# (collect2 and ld always, lto1 and lto-wrapper under -flto) fails the build.
# A bare -specs or --specs, whose file is the next word, is refused.
ALIAS_V3_SPEC_FLAGS = $(FW_CFLAGS) $(FW_LDFLAGS) $(TFM_NS_LIBS) $(APP_FW_CFLAGS)
ALIAS_V3_SPECS_BARE = $(filter -specs --specs,$(ALIAS_V3_SPEC_FLAGS))
ALIAS_V3_PATHLESS  = $(subst $(CURDIR),.,$(subst $(abspath $(BUILD_DIR)),build,$(call ALIAS_V3_TFM_PATHLESS,$(if $(APP_ABS),$(subst $(APP_ABS),app,$(1)),$(1)))))
# Under TFM_NS=1 the link takes files of the TF-M build (its veneers) and of the
# directory tfm-ns-bin compiles into, which a run of tfm-ota-image draws at
# random: both are named by what they are, so one build has one tag-id.
ALIAS_V3_TFM_PATHLESS = $(if $(filter 1,$(TFM_NS)),$(subst $(TFM_WORK)/,tfm/,$(subst $(TFM_NS_OUT)/,tfm-ns/,$(1))),$(1))
# A tool's command is named by its program's file name (review #1659): the
# program itself is in the identity by its digest (the tools text), so the
# same toolchain named by two absolute paths, or by one and through PATH,
# gives one tag-id. The recipe names the rest of the text's paths under the
# toolchain's root as toolchain/... .
ALIAS_V3_TOOL      = $(notdir $(firstword $(1))) $(wordlist 2,$(words $(1)),$(1))
ALIAS_V3_IDENTITY  = version=$(value VERSION) app=$(APP_NAME) \
  appref=$(if $(APP_NAME),$(APP_EVIDENCE_REF)) \
  cflags=$(call ALIAS_V3_PATHLESS,$(call ALIAS_V3_TOOL,$(ARCH_CC)) $(filter-out -I$(ALIAS_V3_ID_DIR),$(FW_CFLAGS))) \
  ldflags=$(call ALIAS_V3_PATHLESS,$(call ALIAS_V3_TOOL,$(ARCH_CC)) $(FW_LDFLAGS) $(TFM_NS_LIBS)) \
  hex=$(call ALIAS_V3_TOOL,$(ARCH_OBJCOPY)) $(FW_HEX_FLAGS)
# The normal build produces the pair: the image and its reference (mk/release.mk).
# One image directory has one build at a time (review #1645 item 3): a build
# with another VERSION or APP_EVIDENCE_REF writes the same header, objects, HEX
# and reference, so `make firmware` and `make coswid-ref` run themselves again
# under the directory's lock (scripts/build_lock.py), held from the header
# through the publication of the HEX and its reference. The make that holds it
# says so with the lock's path (TFW_ALIAS_V3_LOCKED), so a make it starts for
# another image's directory takes that one's. flash, size-check and
# provenance-one, which read the image's files after they are built, run
# under the lock too (review #1645 round 5): another build cannot replace a
# file between their reads, so they flash and record one build's image. Every
# other target that reaches the image (bench-run, integration-test-simavr,
# the boot harness runs; review #1645 round 3) reaches it through its
# files: outside the lock, the ELF, the HEX, the reference and the id header
# have one rule, which runs `make firmware` under the lock, so they are built
# and published as a pair there and never beside it. Their own rules (below
# and mk/release.mk) are the locked make's alone. The bench images that
# compile with FW_CFLAGS (bench-run's, platform-bake's and wiznet-probe's:
# mk/bench.mk, mk/platform-bake.mk, mk/wiznet-probe.mk) include the layout
# header, so outside the lock their ELF and HEX are built by a make under this
# directory's lock too (review #1645 round 4): the header is written and read
# under it, never while the firmware's objects compile. Outside the lock the
# layout header itself is written by a make under the lock, so an object asked
# for by its file name, which compiles without the lock, never writes it.
ALIAS_V3_LOCK := $(FW_DIR)/build.lock
ALIAS_V3_LOCKED_MAKE = TFW_ALIAS_V3_LOCKED='$(ALIAS_V3_LOCK)' python3 -B scripts/build_lock.py \
  '$(ALIAS_V3_LOCK)' $(MAKE) --no-print-directory
ifneq ($(TFW_ALIAS_V3_LOCKED),$(ALIAS_V3_LOCK))
ALIAS_V3_OUTER := 1
.PHONY: firmware coswid-ref flash provenance-one size-check suit-tbs image-tbs
# The release goals asked for on the command line (provenance-one and the
# signing steps of mk/suit.mk) run in one make under the lock (review #1685),
# never one make each: provenance-one runs once there, so `make
# provenance-one suit-tbs` publishes once and the step signs that
# publication, never a second one a make of its own ran. The first of them
# asked for runs that make with all of them, in the order asked for; the
# others wait for it and run nothing of their own, so no goal is added that
# was not asked for (review #1686). Since they run together, they must be
# asked for together: a goal between two of them (`make provenance-one
# verify-vendor suit-tbs`) would run after both, so such a make is refused
# before anything runs (review #1686).
ALIAS_V3_REL := provenance-one suit-tbs image-tbs
alias_v3_from_rel = $(if $(1),$(if $(filter $(ALIAS_V3_REL),$(firstword $(1))),$(1),$(call alias_v3_from_rel,$(wordlist 2,$(words $(1)),$(1)))))
alias_v3_rev      = $(if $(1),$(call alias_v3_rev,$(wordlist 2,$(words $(1)),$(1))) $(firstword $(1)))
alias_v3_uniq     = $(if $(1),$(firstword $(1)) $(call alias_v3_uniq,$(filter-out $(firstword $(1)),$(1))))
ALIAS_V3_REL_SPAN  := $(call alias_v3_rev,$(call alias_v3_from_rel,$(call alias_v3_rev,$(call alias_v3_from_rel,$(MAKECMDGOALS)))))
ifneq ($(filter-out $(ALIAS_V3_REL),$(ALIAS_V3_REL_SPAN)),)
$(error ALIAS_UCCS_V3=1: the release goals $(ALIAS_V3_REL) run together in one make under the image directory's lock, so they are asked for next to one another; "$(strip $(ALIAS_V3_REL_SPAN))" has $(filter-out $(ALIAS_V3_REL),$(ALIAS_V3_REL_SPAN)) between them: run that as two makes)
endif
ALIAS_V3_REL_GOALS := $(strip $(call alias_v3_uniq,$(filter $(ALIAS_V3_REL),$(MAKECMDGOALS))))
$(filter-out $(ALIAS_V3_REL_GOALS),firmware coswid-ref flash provenance-one size-check suit-tbs image-tbs):
	@$(ALIAS_V3_LOCKED_MAKE) $@
# The outer make runs its goals one after the other when a release goal is
# asked for (review #1688), so a goal asked for before them has finished when
# they start and one after them starts when they are done, also under -j;
# the locked make keeps its own parallel jobs. The others run nothing of their
# own, but each fails unless the first one's make ran in this make (review
# #1688): with -o naming the first, the others would otherwise report success
# without their outputs.
ifneq ($(ALIAS_V3_REL_GOALS),)
.NOTPARALLEL:
$(firstword $(ALIAS_V3_REL_GOALS)):
	@$(eval ALIAS_V3_REL_RAN := 1)$(ALIAS_V3_LOCKED_MAKE) $(ALIAS_V3_REL_GOALS)
$(wordlist 2,$(words $(ALIAS_V3_REL_GOALS)),$(ALIAS_V3_REL_GOALS)): $(firstword $(ALIAS_V3_REL_GOALS))
	@$(if $(ALIAS_V3_REL_RAN),:,echo "$@: not made: it runs in the make of $(firstword $(ALIAS_V3_REL_GOALS)), which this make did not run (make -o?)" >&2; exit 1)
endif
$(TARGET).elf $(TARGET).hex $(if $(ALIAS_V3_ID_OBJ),$(TARGET).coswid) $(ALIAS_V3_ID_H) &: FORCE
	@$(ALIAS_V3_LOCKED_MAKE) firmware
$(ALIAS_V3_LAYOUT_H): FORCE
	@$(ALIAS_V3_LOCKED_MAKE) $@
else
# The image's readers under the lock publish the pair too, as firmware does:
# a HEX they rebuild never sits beside another build's reference.
# Under TFM_NS=1 the reference is the signed image's (make tfm-ns-image), so
# this build ends at the header that reference is made from.
firmware flash provenance-one size-check: $(if $(ALIAS_V3_ID_OBJ),$(TARGET).coswid,$(ALIAS_V3_ID_H))
$(ALIAS_V3_LAYOUT_H): export TFW_ALIAS_V3_VERSION = $(value VERSION)
$(ALIAS_V3_LAYOUT_H): FORCE
	@mkdir -p $(dir $@)
	@python3 -B scripts/ref_coswid.py --layout-header $@ --version-env TFW_ALIAS_V3_VERSION \
	   $(if $(APP_NAME),--app) $(if $(HSM_DEFS),--hsm)
endif
else ifneq ($(ALIAS_UCCS_V3),0)
$(error ALIAS_UCCS_V3 must be 0 or 1, not "$(ALIAS_UCCS_V3)")
endif

# Sorted, not wildcard-ordered. An SoC whose SCMI channel checks a CRC-32
# (scmi_mu.c) links crc32.c, with the tamper-response engine or without it.
FW_SRCS := $(sort \
  src/main.c \
  src/proto/crc16.c src/proto/frame.c src/proto/transport.c $(LINK_SRCS) \
  src/core/reader.c src/core/writer.c src/core/dispatch.c src/core/board_lookup.c \
  src/core/secure_zero.c $(IDENTITY_SRCS) \
  $(APP_RUNNER_SRCS) \
  src/caps/sys.c src/caps/gpio.c src/caps/sched.c \
  src/caps/analog.c $(STORAGE_SRCS) $(EEPROM_HAL_SRCS) src/caps/attest.c \
  $(PULSE_SRCS) $(PWM_SRCS) $(BUS_SRCS) $(BUS_HELD_SRCS) $(TONE_SRCS) $(PROV_SRCS) \
  $(CRYPTO_SRCS) $(ALIAS_SRCS) $(TFM_NS_SRCS) $(AUTH_SRCS) $(MANIFEST_SRCS) $(STAGE_SRCS) $(OTACTL_SRCS) $(HSM_SRCS) \
  $(BOARD_DIR)/board.c $(UART_SRCS) $(CLOCK_SRCS) $(ARCH_FW_SRCS) $(ETH_MAC_SRCS) \
  $(if $(HAL_SOC_DIR),$(if $(wildcard $(HAL_SOC_DIR)/scmi_mu.c),src/core/crc32.c)) \
  $(filter-out $(HAL_OPTIONAL),$(wildcard $(HAL_DIR)/*.c $(if $(HAL_SOC_DIR),$(HAL_SOC_DIR)/*.c))))

FW_OBJS := $(patsubst %.c,$(FW_DIR)/%.o,$(FW_SRCS))
# Version 3's headers before any object that may include them compiles (the
# layout header before every object, the id header before alias_tmpl_v3.o
# alone); after that, each object's .d names what it includes.
ifeq ($(ALIAS_UCCS_V3)$(ALIAS_V3_OUTER),1)
$(FW_OBJS): | $(ALIAS_V3_LAYOUT_H)
$(addsuffix : | $(ALIAS_V3_ID_H),$(ALIAS_V3_ID_OBJ))
endif

# LwIP is third-party code under its own warnings; the glue is ours and keeps the project's.
ifeq ($(ETH_MAC),1)
$(FW_DIR)/$(HAL_SOC_DIR)/hal_eth_netif.o $(FW_DIR)/$(HAL_SOC_DIR)/hal_eth_wire_tcp.o: FW_CFLAGS += $(ETH_MAC_INC)
$(FW_DIR)/$(LWIP_DIR)/%.o: FW_CFLAGS += $(ETH_MAC_INC) -w
endif

# CRYPTO=auto links two providers that define the same eleven tfw_crypto_* names.
CRYPTO_RENAME = $(foreach f,init tier algorithms random sha256 hmac sign pubkey counter \
                  verify_operator verify_image,-Dtfw_crypto_$(f)=tfw_crypto_$(1)_$(f))
FLOOR_RENAME = -Dtfw_otactl_floor=tfw_otactl_floor_$(1)
AUTH_RENAME = -Dtfw_auth_session_init=tfw_auth_element_session_init -Dtfw_auth_gate=tfw_auth_element_gate
# AUTO_RENAMES takes an object directory, so the firmware's objects and the benchmark's (mk/bench.mk, which compiles the same sources) get one list.
define AUTO_RENAMES
$(1)/src/crypto/soft/provider.o:      FW_CFLAGS += $(call CRYPTO_RENAME,soft)
$(1)/src/crypto/atecc608a/provider.o: FW_CFLAGS += $(call CRYPTO_RENAME,element)
# The auth session the same way: auth_session.c's gate is the element's, and
# src/core/auth_session_auto.c answers the public one on the dispatch's choice.
$(1)/src/core/auth_session.o:         FW_CFLAGS += $(AUTH_RENAME)
# And OTA_INFO's rollback floor: src/core/ota_floor_auto.c reads the element's
# counter or the platform block's floor on the dispatch's choice.
$(1)/src/core/ota_floor_atecc.o:      FW_CFLAGS += $(call FLOOR_RENAME,element)
$(1)/src/core/ota_floor_eeprom.o:     FW_CFLAGS += $(call FLOOR_RENAME,soft)
endef
# The soft root's P-256 objects (SOFT_ID=p256): the vendored micro-ecc is compiled with the boot's configuration (mk/boot.mk UECC_DEFS) at the application's level (FW_UECC_DEFS), without our warning set, an upstream's warnings are not ours to fix, and deviceid_p256.c finds uECC.h.
FW_UECC_CFLAGS = -std=gnu11 $(ARCH_MACH_CFLAGS) $(ARCH_OPT_CFLAGS) \
                 -ffile-prefix-map=$(CURDIR)=. $(FW_UECC_DEFS) $(ARCH_UECC_CFLAGS) \
                 -Isrc/third_party/micro-ecc
define SOFT_ID_RULES
$(1)/src/third_party/micro-ecc/uECC.o: FW_CFLAGS = $$(FW_UECC_CFLAGS)
$(1)/src/crypto/deviceid_p256.o:       FW_CFLAGS += -Isrc/third_party/micro-ecc
endef
$(eval $(call SOFT_ID_RULES,$(FW_DIR)))
ifeq ($(CRYPTO),auto)
$(eval $(call AUTO_RENAMES,$(FW_DIR)))
endif
# An architecture tier whose provider wraps the soft one links it renamed, as auto does.
ifneq ($(filter $(CRYPTO),$(ARCH_CRYPTO_WRAPS_SOFT)),)
$(FW_DIR)/src/crypto/soft/provider.o: FW_CFLAGS += $(call CRYPTO_RENAME,soft)
# The soft provider refuses verify_operator, so the wrapper falls back to src/crypto/soft/verify_p256.c's micro-ecc verify, linked renamed.
$(FW_DIR)/src/crypto/soft/verify_p256.o: FW_CFLAGS += -Isrc/third_party/micro-ecc \
                                         -Dtfw_crypto_verify_operator=tfw_crypto_soft_verify_p256
endif
# TFM_NS=1: the client answers the three attestation commands and the tier; the soft handlers and the provider's tier step aside under other names.
ifeq ($(TFM_NS),1)
$(patsubst %.c,$(FW_DIR)/%.o,$(TFM_NS_SRCS)): FW_CFLAGS += -I$(TFM_NS_INCLUDE) \
  -Dtfw_dice_client_attest_cmd=tfw_attest_cmd -Dtfw_dice_client_cert_cmd=tfw_alias_cmd \
  -Dtfw_dice_client_csr_cmd=tfw_csr_cmd -Dtfw_dice_client_tier=tfw_crypto_tier
$(FW_DIR)/src/caps/attest.o: FW_CFLAGS += -Dtfw_attest_cmd=tfw_attest_soft_cmd
$(FW_DIR)/src/caps/alias.o:  FW_CFLAGS += -Dtfw_alias_cmd=tfw_alias_soft_cmd
$(FW_DIR)/src/caps/csr.o:    FW_CFLAGS += -Dtfw_csr_cmd=tfw_csr_soft_cmd
$(patsubst %.c,$(FW_DIR)/%.o,$(CRYPTO_SRCS)): FW_CFLAGS += -Dtfw_crypto_tier=tfw_crypto_provider_tier
endif
# The STM32H5 provider turns the HASH, RNG and PKA clocks on through the SoC's RCC, named in the SoC's soc_regs.h, which it includes by its own name.
$(FW_DIR)/src/crypto/stm32h5/provider.o: FW_CFLAGS += -I$(HAL_DIR)/stm32h5
# The i.MX 95 enclave provider includes the SoC's enclave message layer, ele_mu.h, by its own name.
$(FW_DIR)/src/crypto/ele/provider.o: FW_CFLAGS += -I$(HAL_DIR)/imx95
# The RP2350's flash EEPROM includes tfw-boot's flash helper by its own name, as the boot's files do: a path through hal/reads to lint-arch-leak as ESP-IDF.
$(FW_DIR)/src/hal/cortex-m/rp2350/hal_eeprom.o: FW_CFLAGS += -Iboot/hal/cortex-m/rp2350
# The MCXN947's ELS provider reads tfw-boot's boot_els.h, which includes the SoC's ELS driver header, els.h, by its own name, as tfw-boot's build reaches it.
$(FW_DIR)/src/crypto/mcxn94x/provider_els.o: FW_CFLAGS += -I$(HAL_DIR)/mcxn94x

# Each object depends on a stamp of the flags it is really compiled with
# (#1555 review 3, item 2): the compiler and its FW_CFLAGS, the target-specific
# ones above included (a stamp is a prerequisite of its one object, so it sees
# that object's FW_CFLAGS: uECC.o's FW_UECC_CFLAGS, a rename's -D). The stamp is
# rewritten only when its text changes, and it is a normal prerequisite, so a
# changed flag (F_CPU, a micro-ecc option) recompiles the objects it reaches
# and an incremental build equals a clean one. The flags reach the stamp through
# the environment, never a shell's quotes. A stamp whose target sets
# STAMP_SPECS (the names of the flag variables its tool runs with) also holds
# the digest of every GCC specs file the driver reads with those flags (review
# #1661): a specs file edited in place (a -D in a *cpp spec) changes no flag's
# text, yet it changes what the objects compile to. Their paths, one per
# line in the order the driver reads them, are written beside the stamp as
# STAMP.specs (review #1665): the v3 identity reads each object's list, so a
# specs file only one object's own flags read (uECC.o's ARCH_UECC_CFLAGS)
# reaches the tag-id by its bytes, as the template's and the link's do.
# Only a version 3 build writes the list (STAMP_SPECS_LIST, review #1685): no
# other reads it, and a version 1 or 2 build, which holds no image lock, never
# writes a file the v3 identity reads under its lock.
# One whose target sets STAMP_TOOL (a command) also holds the digest of the file that command
# resolves to (review #1661), so a tool replaced in place at the same path
# (objcopy) rewrites the stamp; of a multiword command (a launcher such as
# ccache or env before the tool), every program it names (TOOL_DIGESTS). One
# that sets STAMP_FILES (the names of variables holding a tool's command and
# flags) holds the digest of every file those words name (FILE_DIGESTS,
# review #1659 round 12): objcopy reads --add-section NAME=FILE's FILE and an
# @FILE's options, which its flags' text does not change when they do.
STAMP_SPECS_LIST = $(and $(STAMP_SPECS),$(filter 1,$(ALIAS_UCCS_V3)))
define FLAGS_STAMP
@mkdir -p $(dir $@)
@t=$$(mktemp $@.XXXXXX) && \
 { { printf '%s\n' "$$TFW_STAMP_FLAGS" && \
     $(if $(STAMP_SPECS),sl=$$( $(call SPECS_READ,$(STAMP_SPECS)) ) && $(if $(STAMP_SPECS_LIST),printf '%s\n' "$$sl" > "$$t.specs" && )\
       ( [ -z "$$sl" ] || while IFS= read -r f; do sha256sum "$$f" || exit 1; done <<< "$$sl" ),:) && \
     $(if $(STAMP_TOOL),$(call TOOL_DIGESTS,tool,$(STAMP_TOOL)),:) && \
     $(if $(STAMP_FILES),$(call FILE_DIGESTS,$(foreach v,$(STAMP_FILES),$($(v)))),:); } > "$$t" || \
   { rm -f "$$t" "$$t.specs"; echo "$@: could not identify $(or $(STAMP_TOOL),the GCC driver's specs files)" >&2; exit 1; }; } && \
 $(if $(STAMP_SPECS_LIST),mv -f "$$t.specs" $@.specs && )if cmp -s "$$t" $@; then rm -f "$$t"; else mv -f "$$t" $@; fi
endef
# $(call SPECS_READ,VARS): a shell command printing, one per line, each GCC
# specs file the driver reads when it runs with the flags of the variables
# VARS: the -specs= and --specs files, those their %include lines name, and the
# driver's own (AVR's device-specs), each as the driver resolved it (-B, its
# prefixes, the working directory). The driver names them under -### (review
# #1661), which runs nothing; the command fails when the driver does (a specs
# file it cannot read).
define SPECS_READ
( o=$$(LC_ALL=C $(ARCH_CC) $(foreach v,$(1),$($(v))) -### -x c /dev/null -o /dev/null 2>&1) || { printf '%s\n' "$$o" >&2; exit 1; }; while IFS= read -r l; do case "$$l" in "Reading specs from "*) printf '%s\n' "$${l#Reading specs from }";; esac; done <<< "$$o" )
endef
# $(call TOOL_DIGESTS,LABEL,COMMAND): a shell command printing "LABEL DIGEST"
# for the file each word of COMMAND that names a program resolves to (review
# #1659): a multiword command's launcher (ccache, env) and the program it runs
# are both digested, never the launcher alone. A word that is an option or an
# assignment (VAR=value), or that names no file, is skipped; a command that
# names no program at all fails. Only the digest is printed, never the path.
# Each program is found by the PATH the command runs it with (review #1659
# round 12): a PATH=DIRS word before the first program, or among env's own
# words, sets it, as the shell and env do; env -i, env - and env -u PATH clear
# it, so a later program named without a slash is refused, and env -S and
# env -C, whose lookup the make cannot follow, are refused. An env option is
# read as one before a word is taken for an assignment (review #1659 round
# 13), so --chdir=DIR, --split-string=... and --unset=PATH are seen, short
# options are read letter by letter (-iC, -vuPATH), and the program env runs
# must resolve to a file: one it cannot find fails, never leaving env alone
# digested.
define TOOL_DIGESTS
( set -f; n=0; P=$$PATH; u=; e=; s=; q=; for w in $(2); do if [ -n "$$q" ]; then [ "$$q" != u ] || [ "$$w" != PATH ] || u=1; q=; continue; fi; case "$$w" in PATH=*) if [ -z "$$s" ] || [ -n "$$e" ]; then P=$${w#PATH=}; u=; fi; continue;; -*) [ -n "$$e" ] || continue; case "$$w" in -|-i|--ignore-environment|--unset=PATH) u=1;; --unset) q=u;; --argv0) q=a;; --chdir|--chdir=*|--split-string|--split-string=*) echo "cannot find the program of $(1): $(2): env's $$w is not followed" >&2; exit 1;; --*) ;; *) o=$${w#-}; while [ -n "$$o" ]; do c=$${o:0:1}; o=$${o:1}; case "$$c" in i) u=1;; u) if [ -n "$$o" ]; then [ "$$o" != PATH ] || u=1; else q=u; fi; o=;; a) [ -n "$$o" ] || q=a; o=;; C|S) echo "cannot find the program of $(1): $(2): env's $$w is not followed" >&2; exit 1;; esac; done;; esac; continue;; *=*) continue;; esac; case "$$w" in */*) ;; *) [ -z "$$u" ] || { echo "cannot find the program of $(1): $(2) runs $$w with no PATH" >&2; exit 1; };; esac; p=$$(PATH=$$P; command -v "$$w") || p=; case "$$p" in */*) [ -f "$$p" ] || p=;; *) p=;; esac; if [ -z "$$p" ]; then [ -z "$$e" ] || { echo "cannot find the program of $(1): $(2): env runs $$w, which names no program file" >&2; exit 1; }; continue; fi; s=1; case "$$w" in env|*/env) e=1;; *) e=;; esac; d=$$(sha256sum "$$p") || exit 1; printf '%s %s\n' '$(1)' "$${d%% *}"; n=$$((n+1)); done; [ "$$n" -gt 0 ] || { echo "cannot find the program of $(1): $(2)" >&2; exit 1; } )
endef
# $(call FILE_DIGESTS,WORDS): the sha256sum of each file objcopy reads
# through WORDS, read as objcopy reads its command line (scripts/file_digests.py,
# review #1659 round 14): an @FILE and the file of each option that reads one
# (--add-section and --update-section NAME=FILE, FILE after the first "=";
# --strip-symbols=FILE and its kin; either as --opt=VALUE or --opt VALUE).
# The words are WORDS' after objcopy's own name, past a launcher and its "--",
# and the argument of an option that reads no file is no option (review #1682);
# behind a wrapper of another name, whose words cannot be told from objcopy's,
# each word's file that exists is digested too (review #1705).
# A word that is no option (the program, a launcher, an operand), the file an
# option writes (--dump-section) and a value that is no file are never
# digested, so neither an executable path nor an earlier output is an input.
# An @FILE's own words are read likewise, eight files deep at most, split as
# the tool splits them (libiberty's buildargv; review #1659 round 13): quotes
# group and a backslash escapes, so a quoted name with a space is the one file
# objcopy reads. A file an option names that cannot be read fails the run.
define FILE_DIGESTS
( set -f; python3 -B scripts/file_digests.py $(1) )
endef
# Under ALIAS_UCCS_V3=1 outside the image directory's lock, the objects and
# every stamp are built by the rules below FW_LDFLAGS_STAMP's, under it.
ifeq ($(ALIAS_V3_OUTER),)
.PRECIOUS: $(FW_DIR)/%.cflags
# Under ALIAS_UCCS_V3=1 each object's own flags are held to the identity's
# refusal of a response file before it compiles (review #1645 round 7): the
# stamp sees the flags the object really compiles with (uECC.o's
# FW_UECC_CFLAGS, ARCH_UECC_CFLAGS among them), which the id header's check,
# in its own target's context, does not.
$(FW_DIR)/%.cflags: export TFW_STAMP_FLAGS = $(ARCH_CC) $(FW_CFLAGS)
$(FW_DIR)/%.cflags: STAMP_SPECS = FW_CFLAGS
$(FW_DIR)/%.cflags: FORCE
	$(if $(and $(filter 1,$(ALIAS_UCCS_V3)),$(findstring @,$(FW_CFLAGS))),$(error ALIAS_UCCS_V3=1: $(@:.cflags=.o): an "@" (a response file) in the flags it compiles with: a response file's options reach the compiler, but only its name reaches the tag-id, so two builds that differ in it would share one; pass the options themselves))
	$(FLAGS_STAMP)
endif

# An object holds no path (review #1645 item 1): -ffile-prefix-map maps the
# checkout in file names, but GCC's LTO streams its working directory raw into
# every object as it finds it (libiberty's getpwd), and that takes $PWD when
# $PWD names the working directory. /proc/self/cwd does, under one name in any
# checkout, so two checkouts compile the same objects; where it does not exist
# getpwd falls back to the real directory, which reaches no linked image.
FW_CC_PWD := PWD=/proc/self/cwd

# The compiler's identity (review #1645 round 5): the flag stamps name ARCH_CC
# by its command, so a toolchain upgraded in place, at the same path, would
# leave them as they are and keep objects of the old compiler beside new ones
# (a mixed image, or an LTO link that fails where a clean build passes). This
# stamp holds what the driver says of itself (-v, under LC_ALL=C) and the
# digests of the driver and of the programs it runs (cc1, lto1, lto-wrapper,
# collect2, where it names a file), of every program a multiword ARCH_CC
# names (TOOL_DIGESTS, review #1659 round 12: the driver behind env or
# ccache, not the launcher alone), and it is rewritten only when that text
# changes: every firmware and application object depends on it, so another
# compiler rebuilds them all and the same one rebuilds none.
FW_CC_ID := $(FW_DIR)/compiler.id
ifeq ($(ALIAS_V3_OUTER),)
$(FW_CC_ID): FORCE
	@mkdir -p $(dir $@)
	@t=$$(mktemp $@.XXXXXX) && \
	 { { LC_ALL=C $(ARCH_CC) -v 2>&1; \
	     $(call TOOL_DIGESTS,cc,$(ARCH_CC)) && \
	     for p in $$(for n in cc1 cc1plus lto1 lto-wrapper collect2; do \
	                 LC_ALL=C $(ARCH_CC) -print-prog-name=$$n 2>/dev/null; done); do \
	       if [ -f "$$p" ]; then sha256sum "$$p"; fi; \
	     done; } > "$$t" || { rm -f "$$t"; echo "$@: cannot find the compiler $(ARCH_CC) runs" >&2; exit 1; }; } && \
	 if cmp -s "$$t" $@; then rm -f "$$t"; else mv -f "$$t" $@; fi

$(FW_DIR)/%.o: %.c $(FW_DIR)/%.cflags $(FW_CC_ID)
	@mkdir -p $(dir $@)
	@$(FW_CC_PWD) $(ARCH_CC) $(FW_CFLAGS) -MMD -MP -frandom-seed=$(notdir $<) -c -o $@ $<
endif

# The headers each object read, written by -MMD beside it.
-include $(FW_OBJS:.o=.d)

# An application's sources (mk/app.mk), compiled with the firmware's machine, optimisation and warning flags and its reproducibility flags, but against include/ and the board only: src/ is the firmware's own, and an application that reached into it would break on the next refactor of a file it never named.
APP_FW_OBJS := $(patsubst %.c,$(FW_DIR)/app/%.o,$(APP_SRCS))
APP_FW_CFLAGS := -std=c11 $(ARCH_MACH_CFLAGS) $(ARCH_OPT_CFLAGS) $(APP_WARN_CFLAGS) \
                 -ffile-prefix-map=$(CURDIR)=. $(APP_PREFIX_MAP) \
                 -Iinclude -I$(APP_HAL_DIR) -I$(BOARD_DIR) \
                 -DTFW_BOARD_HEADER='"board_profile.h"' $(PROV_DEFS) $(ALIAS_DEFS) $(AUTH_DEFS) $(OTA_SLOT_DEFS) \
                 $(APP_CFLAGS)

# mk/app.mk's selection stamp: the ELF depends on it, so changing APP_COMMANDS
# relinks. Empty with no application.
APP_FW_CONFIG :=

ifneq ($(APP_SRCS),)
APP_FW_CONFIG := $(FW_DIR)/app/app-config.txt
APP_FW_CFLAGS_STAMP := $(FW_DIR)/app/cflags.txt
ifeq ($(ALIAS_V3_OUTER),)
$(APP_FW_CONFIG): FORCE
	$(APP_CONFIG_STAMP)

# The application's effective compile flags, in a stamp rewritten only when
# they change: the objects' path does not name APP_CFLAGS (app.mk's or the
# command line's), so without it a changed flag would keep the old objects.
# The compiler (ARCH_CC) is in it too, as in the firmware objects' stamps
# (review #1645 round 4). The flags reach the stamp through the environment,
# never a shell's quotes. Like the firmware objects' stamps, it holds the
# digests of the GCC specs files the driver reads with them (review #1661).
$(APP_FW_CFLAGS_STAMP): export TFW_STAMP_FLAGS = $(ARCH_CC) $(APP_FW_CFLAGS)
$(APP_FW_CFLAGS_STAMP): STAMP_SPECS = APP_FW_CFLAGS
# Under ALIAS_UCCS_V3=1 the application's flags are held to the identity's
# refusal of a response file here, before any application object compiles
# (review #1661), as each firmware object's are in its own stamp.
$(APP_FW_CFLAGS_STAMP): FORCE
	$(if $(and $(filter 1,$(ALIAS_UCCS_V3)),$(findstring @,$(APP_FW_CFLAGS))),$(error ALIAS_UCCS_V3=1: APP_FW_CFLAGS: an "@" (a response file) in the flags the application's objects compile with: a response file's options reach the compiler, but only its name reaches the tag-id, so two builds that differ in it would share one; pass the options themselves))
	$(FLAGS_STAMP)

$(APP_FW_OBJS): $(FW_DIR)/app/%.o: $(APP_ABS)/%.c $(APP_FW_CFLAGS_STAMP) $(FW_CC_ID)
	@mkdir -p $(dir $@)
	@$(FW_CC_PWD) $(ARCH_CC) $(APP_FW_CFLAGS) -MMD -MP -frandom-seed=$(notdir $<) -c -o $@ $<
endif

-include $(APP_FW_OBJS:.o=.d)
endif

# The link's own flags the same way: a changed link flag relinks.
FW_LDFLAGS_STAMP := $(FW_DIR)/link.flags
# And the HEX's conversion (review #1645 round 7): objcopy and its flags, on
# every claims version, so a changed FW_HEX_FLAGS converts the ELF again and
# `make flash` never programs the previous conversion. The stamp holds the
# digest of the objcopy executable too (review #1661), so one replaced in
# place at the same path converts it again.
FW_HEX_FLAGS_STAMP := $(FW_DIR)/hex.flags
# The conversion's command as this make's stamp expanded it, in the HEX's own
# context (a target-specific FW_HEX_FLAGS of the HEX reaches its prerequisite):
# the stamp's recipe, which every make that reads the HEX runs, records it, so
# provenance-one (mk/release.mk) names it without expanding the flags in its
# own context (review #1705).
FW_HEX_SEEN :=
FW_HEX_TEXT  = $(or $(FW_HEX_SEEN),$(ARCH_OBJCOPY) $(FW_HEX_FLAGS))
ifeq ($(ALIAS_V3_OUTER),)
$(FW_LDFLAGS_STAMP): export TFW_STAMP_FLAGS = $(ARCH_CC) $(FW_LDFLAGS) $(TFM_NS_LIBS)
$(FW_LDFLAGS_STAMP): STAMP_SPECS = FW_LDFLAGS TFM_NS_LIBS
$(FW_LDFLAGS_STAMP): FORCE
	$(FLAGS_STAMP)
$(FW_HEX_FLAGS_STAMP): export TFW_STAMP_FLAGS = $(ARCH_OBJCOPY) $(FW_HEX_FLAGS)
$(FW_HEX_FLAGS_STAMP): STAMP_SPECS =
$(FW_HEX_FLAGS_STAMP): STAMP_TOOL = $(ARCH_OBJCOPY)
$(FW_HEX_FLAGS_STAMP): STAMP_FILES = ARCH_OBJCOPY FW_HEX_FLAGS
$(FW_HEX_FLAGS_STAMP): FORCE
	@$(eval FW_HEX_SEEN := $$(ARCH_OBJCOPY) $$(FW_HEX_FLAGS)):
	$(FLAGS_STAMP)
else
# Outside the image directory's lock (review #1645 round 5), an object or a
# stamp asked for by its file name is built by a make under the lock, as the
# image is: a compile outside it could replace an object the identity has
# read before the link reads it, so the image would hold bytes its tag-id
# never covered. Their own rules (above) are the locked make's alone.
$(FW_DIR)/%.o: FORCE
	@$(ALIAS_V3_LOCKED_MAKE) $@
$(FW_DIR)/%.cflags: FORCE
	@$(ALIAS_V3_LOCKED_MAKE) $@
$(FW_CC_ID) $(FW_LDFLAGS_STAMP) $(FW_HEX_FLAGS_STAMP) $(APP_FW_CONFIG) $(APP_FW_CFLAGS_STAMP): FORCE
	@$(ALIAS_V3_LOCKED_MAKE) $@
endif

# Under ALIAS_UCCS_V3=1 outside the image directory's lock, the ELF, the HEX
# and the id header are built by the rule above, under it.
ifeq ($(ALIAS_V3_OUTER),)
$(TARGET).elf: $(FW_OBJS) $(APP_FW_OBJS) $(APP_FW_CONFIG) $(FW_LDFLAGS_STAMP)
	@$(ARCH_CC) $(FW_LDFLAGS) -o $@ $(FW_OBJS) $(APP_FW_OBJS) $(TFM_NS_LIBS)
endif

# Version 3's second step (above, ALIAS_V3_IDENTITY): the id header after
# every object it does not reach, from their bytes in link order.
ifeq ($(ALIAS_UCCS_V3)$(ALIAS_V3_OUTER),1)
ALIAS_V3_ID_OBJS := $(filter-out $(ALIAS_V3_ID_OBJ),$(FW_OBJS)) $(APP_FW_OBJS)
# The specs files each object's compile reads, as its flags stamp listed them
# (FLAGS_STAMP's STAMP.specs, review #1665): the template's, every firmware
# object's own (uECC.o's flags are not FW_CFLAGS) and the application's.
ALIAS_V3_SPECS_LISTS := $(patsubst %.o,%.cflags.specs,$(ALIAS_V3_ID_OBJ) $(filter-out $(ALIAS_V3_ID_OBJ),$(FW_OBJS))) \
                        $(if $(APP_FW_OBJS),$(APP_FW_CFLAGS_STAMP).specs)
$(ALIAS_V3_ID_H): export TFW_ALIAS_V3_IDENTITY = $(ALIAS_V3_IDENTITY)
$(ALIAS_V3_ID_H): export TFW_ALIAS_V3_VERSION = $(value VERSION)
$(ALIAS_V3_ID_H): export TFW_ALIAS_V3_TAG_NAME = $(ALIAS_V3_TAG_NAME)
$(ALIAS_V3_ID_H): $(ALIAS_V3_ID_OBJS) $(FW_LDFLAGS_STAMP) $(ALIAS_V3_ID_OBJ:.o=.cflags) FORCE \
                  | $(ALIAS_V3_LAYOUT_H)
	$(if $(ALIAS_V3_SPECS_BARE),$(error ALIAS_UCCS_V3=1: $(ALIAS_V3_SPECS_BARE) with its file as the next word: name the specs file in the same word (-specs=FILE), so the identity can digest it))
	$(if $(ALIAS_V3_AT_VARS),$(error ALIAS_UCCS_V3=1: $(ALIAS_V3_AT_VARS): an "@" (a response file) in these flags: a response file's options reach the compiler or the linker, but only its name reaches the tag-id, so two builds that differ in it would share one; pass the options themselves))
	@mkdir -p $(dir $@)
	@set -e; work=$$(mktemp -d $(ALIAS_V3_ID_DIR)/inputs.XXXXXX); trap 'rm -rf "$$work"' EXIT; \
	 $(if $(ALIAS_V3_ID_OBJ),$(ARCH_CC) $(FW_CFLAGS) -MM -MG $(ALIAS_V3_ID_OBJ:$(FW_DIR)/%.o=%.c),:) > "$$work/inputs"; \
	 mkdir "$$work/tmp"; \
	 LC_ALL=C TMPDIR="$$work/tmp" $(FW_CC_PWD) $(ARCH_CC) $(FW_LDFLAGS) -Wl,--verbose \
	   -Wl,--unresolved-symbols=ignore-all -Wl,--noinhibit-exec -o "$$work/probe.elf" \
	   $(ALIAS_V3_ID_OBJS) $(TFM_NS_LIBS) > "$$work/link" 2>&1 || \
	   { echo "the probe link of $(ALIAS_V3_ID_H) failed:" >&2; cat "$$work/link" >&2; exit 1; }; \
	 { LC_ALL=C $(ARCH_CC) --version; LC_ALL=C $(ARCH_OBJCOPY) --version; } > "$$work/tools"; \
	 { $(call TOOL_DIGESTS,cc,$(ARCH_CC)) && $(call TOOL_DIGESTS,objcopy,$(ARCH_OBJCOPY)); } >> "$$work/tools" || \
	   { echo "$@: cannot find the driver or the objcopy the build runs" >&2; exit 1; }; \
	 hexin=$$( $(call FILE_DIGESTS,$(ARCH_OBJCOPY) $(FW_HEX_FLAGS)) ) || \
	   { echo "$@: cannot digest the files objcopy reads through FW_HEX_FLAGS" >&2; exit 1; }; \
	 [ -z "$$hexin" ] || while read -r d _; do printf 'hexinput %s\n' "$${d#\\}"; done <<< "$$hexin" >> "$$work/tools"; \
	 for n in lto1 lto-wrapper collect2 ld; do \
	   p=$$(LC_ALL=C $(ARCH_CC) $(FW_LDFLAGS) $(TFM_NS_LIBS) -print-prog-name=$$n 2>/dev/null) || p=; \
	   case "$$p" in */*) ;; ?*) p=$$(command -v "$$p") || p=;; esac; \
	   if [ ! -f "$$p" ]; then \
	     case $$n in lto1|lto-wrapper) $(if $(findstring -flto,$(FW_LDFLAGS) $(TFM_NS_LIBS)),,continue);; esac; \
	     echo "$@: cannot find the $$n the build runs" >&2; exit 1; \
	   fi; \
	   d=$$(sha256sum "$$p") || exit 1; printf '%s %s\n' "$$n" "$${d%% *}" >> "$$work/tools"; \
	 done; \
	 tcinst=$$(LC_ALL=C $(ARCH_CC) -print-search-dirs) || exit 1; \
	 tcinst=$$(while IFS= read -r l; do case "$$l" in "install: "*) printf '%s' "$${l#install: }";; esac; done <<< "$$tcinst"); \
	 [ -n "$$tcinst" ] || { echo "$@: $(firstword $(ARCH_CC)) names no install directory" >&2; exit 1; }; \
	 tcroot=$$(python3 -B -c 'import sys; sys.path.insert(0, "scripts"); import ref_coswid; print(ref_coswid.toolchain_root(sys.argv[1]))' "$$tcinst") || exit 1; \
	 if [ "$$tcroot" != / ]; then export TFW_ALIAS_V3_IDENTITY="$${TFW_ALIAS_V3_IDENTITY//"$$tcroot"\//toolchain/}"; fi; \
	 list=$$( { $(call SPECS_READ,FW_LDFLAGS TFM_NS_LIBS) && cat -- $(ALIAS_V3_SPECS_LISTS); } ) || \
	   { echo "$@: $(firstword $(ARCH_CC)) could not read its specs files" >&2; exit 1; }; \
	 specs=(); while IFS= read -r f; do [ -z "$$f" ] || specs+=(--identity-file "$$f"); done <<< "$$list"; \
	 python3 -B scripts/ref_coswid.py --id-header $@ --tag-name-env TFW_ALIAS_V3_TAG_NAME \
	   --version-env TFW_ALIAS_V3_VERSION $(if $(APP_NAME),--app --input-root app=$(APP_ABS)) \
	   $(if $(HSM_DEFS),--hsm) \
	   --input-root obj=$(FW_DIR) --input-root toolchain="$$tcroot" \
	   $(if $(filter 1,$(TFM_NS)),--input-root "tfm=$(TFM_WORK)" --input-root "tfm-ns=$(TFM_NS_OUT)") \
	   --identity-env TFW_ALIAS_V3_IDENTITY --inputs "$$work/inputs" \
	   --link-trace "$$work/link" --link-tmp "$$work" --tools "$$work/tools" \
	   $(addprefix --object ,$(ALIAS_V3_ID_OBJS)) \
	   $(addprefix --identity-file ,$(ALIAS_V3_LD_FILES)) "$${specs[@]}"
endif

# objcopy -R .eeprom only: mk/handoff.ld makes `.handoff` NOLOAD, so it carries no bytes and no derived image includes it.
FW_HEX_FLAGS := -O ihex -R .eeprom
# The conversion binds its pair (review #1705): the ELF is copied, the copy is
# hashed and converted, and $(FW_HEX_PAIR) holds one line, the SHA-256 of that
# ELF, of the HEX it gave and of the conversion's command (FW_HEX_TEXT).
# provenance-one holds its snapshot to it and never converts again, so the
# flags are expanded and run once, here: a second run would write a
# --dump-section file again. The old record is removed before the HEX is
# replaced and the new one renamed last, so a run cut between them leaves a HEX
# with no record, which the next make converts again.
FW_HEX_PAIR := $(TARGET).pair
ifeq ($(ALIAS_V3_OUTER),)
$(TARGET).hex: export TFW_HEX_TEXT = $(FW_HEX_TEXT)
$(TARGET).hex: $(TARGET).elf $(FW_HEX_FLAGS_STAMP) $(if $(wildcard $(FW_HEX_PAIR)),,FORCE)
	@set -e -o pipefail; t=$$(mktemp -d "$@.XXXXXX"); trap 'rm -rf "$$t"' EXIT; \
	 cp -- $< "$$t/$(<F)"; \
	 e=$$(sha256sum < "$$t/$(<F)"); \
	 $(ARCH_OBJCOPY) $(FW_HEX_FLAGS) "$$t/$(<F)" "$$t/$(@F)"; \
	 h=$$(sha256sum < "$$t/$(@F)"); \
	 c=$$(printf '%s\n' "$$TFW_HEX_TEXT" | sha256sum); \
	 printf '%s %s %s\n' "$${e%% *}" "$${h%% *}" "$${c%% *}" > "$$t/pair"; \
	 rm -f -- $(FW_HEX_PAIR); mv -fT -- "$$t/$(@F)" $@; mv -fT -- "$$t/pair" $(FW_HEX_PAIR)
endif

## firmware-matrix: build EVERY board and crypto tier, as CI does
BOARD_TIERS     ?= soft atecc608a
# Rows a board builds besides its tiers at their defaults: "tier:VAR=value", more than one setting comma-separated ("soft:ETH=1,OTA_STAGE=0"), each a named configuration with the same size-check as the default rows.
BOARD_ROWS      ?=
# A board whose profile.mk sets IMAGE_TARGET is built by that target and not by `make firmware`, an ESP-IDF board is built by ESP-IDF's own toolchain, which the CI image does not carry.
OTHER_IMAGE_BOARDS := $(notdir $(patsubst %/profile.mk,%,$(shell grep -l '^IMAGE_TARGET[[:space:]]*:\?=' boards/*/profile.mk)))
FIRMWARE_BOARDS := $(filter-out $(OTHER_IMAGE_BOARDS),$(notdir $(wildcard boards/*)))

## board-tiers: print the crypto tiers BOARD supports (used by firmware-matrix)
board-tiers:
	@echo $(BOARD_TIERS)

## feature-defs: print the -D feature flags the BOARD/CRYPTO image compiles with (used by board-sweep)
feature-defs:
	@echo $(PROV_DEFS) $(ALIAS_DEFS) $(AUTH_DEFS) $(LINK_DEFS) $(STAGE_DEFS) $(APP_DEFS) $(HSM_DEFS) $(OTA_SLOT_DEFS)

## firmware-dir: print the directory `firmware` builds BOARD's image in, for the flags given (used by scripts/test_build_dirs.py)
firmware-dir:
	@echo $(FW_DIR)

## board-eth-chip: print the Ethernet controller BOARD names, or nothing (used by platform-bake-no-link-check)
board-eth-chip:
	@echo $(ETH_CHIP)

## firmware-srcs: print the object list `firmware` links for BOARD/CRYPTO/PROVISION/ETH/APP (used by platform-bake-no-link-check)
firmware-srcs:
	@echo $(FW_SRCS) $(APP_SRCS)

## firmware-includes: print the include path every firmware object compiles with (used by board-sweep)
firmware-includes:
	@echo $(FW_INCLUDES)

## board-ota-store: print the image store BOARD names, or nothing (used by board-sweep)
board-ota-store:
	@echo $(OTA_STORE)

## stage-srcs: print the stager's sources for BOARD/CRYPTO/OTA_STAGE (used by board-sweep)
stage-srcs:
	@echo $(STAGE_SRCS)

## provision-backend: print "none" when BOARD/CRYPTO has no provisioning backend, else "yes" (used by prov-absent-check and platform-bake-no-link-check)
provision-backend:
	@echo $(or $(PROV_BACKEND),yes)

## board-rows: print BOARD's extra "tier:VAR=value" rows (used by firmware-matrix-list)
board-rows:
	@echo $(BOARD_ROWS)

## firmware-matrix-list: print every "board tier [VAR=value]" row firmware-matrix builds
firmware-matrix-list:
	@for b in $(FIRMWARE_BOARDS); do \
	  for t in $$($(MAKE) -s --no-print-directory board-tiers BOARD=$$b); do \
	    echo "$$b $$t"; \
	  done; \
	  for r in $$($(MAKE) -s --no-print-directory board-rows BOARD=$$b); do \
	    v=$${r#*:}; echo "$$b $${r%%:*} $${v//,/ }"; \
	  done; \
	done

.PHONY: board-tiers board-rows board-eth-chip board-ota-store feature-defs firmware-dir \
        firmware-srcs firmware-includes stage-srcs firmware-matrix-list provision-backend

firmware-matrix:
	@fail=0; n=0; \
	while read -r b t v; do \
	  $(MAKE) --no-print-directory firmware BOARD=$$b CRYPTO=$$t $$v || fail=1; \
	  n=$$((n+1)); \
	done < <($(MAKE) -s --no-print-directory firmware-matrix-list); \
	[ "$$n" -gt 0 ] || { echo "firmware-matrix built nothing"; exit 1; }; \
	exit $$fail

.PHONY: firmware-matrix

## firmware: build the firmware for BOARD (default atmega328p)
ifeq ($(TZ),1)
firmware: tz-firmware
size-check: tz-size-check
else
ifeq ($(ALIAS_V3_OUTER),)
# A v1/v2 image has no reference and no v3 headers: a v1/v2 build removes
# any its image directory holds, so none sits beside its HEX as if it were
# this image's. It removes only what version 3's rules write (the reference,
# the id header and the layout header, review #1645 round 4), then their
# directory if nothing else is in it: a file the build did not make stays.
# The locked v3 make shares this rule and keeps its own. The headers'
# directory is entered only when it is a directory and not a symbolic link,
# and only a regular file is removed in it (review #1645 round 7): a link
# there would take the removal to files outside the image directory. Each
# removal that fails fails the build (review #1661), so it never says "built"
# beside a stale reference; only a headers directory left holding another
# file is let be.
firmware: $(TARGET).hex size-check
	$(if $(filter 1,$(ALIAS_UCCS_V3)),,@set -e; rm -f $(TARGET).coswid; \
	 d='$(ALIAS_V3_ID_DIR)'; if [ -d "$$d" ] && [ ! -L "$$d" ]; then \
	   for h in "$$d/alias_v3_id.h" "$$d/alias_v3_layout.h"; do \
	     if [ -f "$$h" ] && [ ! -L "$$h" ]; then rm -f "$$h"; fi; \
	   done; \
	   rmdir "$$d" 2>/dev/null || [ -n "$$(ls -A "$$d")" ] || \
	     { echo "firmware: cannot remove the empty $$d" >&2; exit 1; }; \
	 fi)
	@echo "built $(TARGET).hex"
endif

## size-check: fail the build when an image exceeds its board's budget
# The bytes of the application slot an image may fill, [FWHASH_BASE,
# FWHASH_BASE + FW_SLOT_SIZE), for size-check and the Cortex-M flash path
# (review #1659 round 14): on a board with a tfw-boot row (mk/boot.mk's
# BOOT_SUPPORTED) the slot less its last TFW_BOOT_TRAILER_LEN bytes, the
# trailer (include/tfw/boot.h: TFW_BOOT_TRAILER_ADDR, TFW_BOOT_MAX_IMAGE_LEN),
# read from the header that defines it; elsewhere FWHASH_SIZE. Under TFM_NS=1
# TF-M's BL2 boots the image, not tfw-boot, so it has no trailer and fills
# all of FWHASH_SIZE (review #1682).
BOOT_TRAILER_LEN = $(shell sed -n 's/^\#define TFW_BOOT_TRAILER_LEN[[:space:]]*\([0-9][0-9]*\)u$$/\1/p' include/tfw/boot.h)
# The exception is taken in the branch that selects TF-M (FW_SLOT_TFW_BOOT,
# empty in ifeq ($(TFM_NS),1) above; review #1688): any other TFM_NS, an
# empty one included, builds ordinary firmware, which keeps its trailer.
FW_SLOT_TRAILER  = $(if $(FW_SLOT_TFW_BOOT),$(or $(BOOT_TRAILER_LEN),$(error include/tfw/boot.h names no TFW_BOOT_TRAILER_LEN)),0)
FW_SLOT_SIZE     = $(shell echo $$(( $(FWHASH_SIZE) - $(FW_SLOT_TRAILER) )))
ifeq ($(ALIAS_V3_OUTER),)
# Each reading is checked on its own, and a size tool that fails fails it
# (pipefail, review #1645 round 7): a failed reading with no output beside
# digits from the other is refused, never compared as an empty operand.
# The HEX, the image flash programs and provenance-one measures, is held to
# the application slot (review #1659 round 12): its conversion can add or
# pad bytes the ELF's reading never counts, so scripts/fwhash.py (itself,
# never a FWHASH a release run substitutes) reads it over [FWHASH_BASE,
# FWHASH_BASE + FWHASH_SIZE) and refuses a byte outside it. On a board with
# a tfw-boot row the slot ends where the boot trailer begins (FW_SLOT_SIZE,
# review #1659 round 14): image-seal writes the trailer over the slot's last
# TFW_BOOT_TRAILER_LEN bytes and tfw-boot reads it there, so an application
# byte in them is refused.
# The flash budget holds the bytes the programmer writes (#1663): fwhash.py's
# image_len, [FWHASH_BASE, last byte the HEX names], the span flash programs
# and tfw-boot measures, gap and padding included. The ELF's text + data is
# held to it too, so a section the conversion drops still counts; the figure
# printed is the larger of the two.
# On a board whose profile.mk sets STACK_CHECK=1 (AVR, which has no stack
# guard: an overflow overwrites static data unseen), scripts/avr-stack-depth.py
# also reads the ELF's deepest stack path, the deepest interrupt added, and
# fails the check when the stack between __stack and the end of static data
# leaves fewer than STACK_MIN_LEFT bytes beside it.
# SIZE_CHECK_RUN is the check as one shell command: size-check runs it, and
# the Cortex-M flash recipe runs it too (mk/arch/cortex-m.mk's cm_write_held,
# review #1686), with $(1) a file in that recipe's own directory: fwhash.py
# writes the image it read there, held to the length it reported, and the
# recipe programs those bytes, never the HEX read again.
SIZE_CHECK_RUN = set -o pipefail; \
 img=$$(python3 -B scripts/fwhash.py --base $(FWHASH_BASE) --size $(FW_SLOT_SIZE) $(if $(1),--write-image "$(1)") $(TARGET).hex) || \
   { echo "size-check: $(TARGET).hex does not fit the application slot of $(BOARD)"; exit 1; }; \
 set -- $$img; hexlen=$${2-}; \
 case "$$hexlen" in ''|*[!0-9]*) echo "size-check: cannot measure the flash of $(TARGET).hex"; exit 1;; esac; \
 $(if $(1),[ "$$(stat -c %s "$(1)")" = "$$hexlen" ] || { echo "size-check: the image fwhash.py wrote is not the $$hexlen bytes it reported"; exit 1; };) \
 flash=$$($(call SIZE_FLASH_USED,$(TARGET).elf)) || flash=; \
 ram=$$($(call ARCH_RAM_USED,$(TARGET).elf)) || ram=; \
 case "$$flash" in ''|*[!0-9]*) echo "size-check: cannot measure the flash of $(TARGET).elf"; exit 1;; esac; \
 case "$$ram" in ''|*[!0-9]*) echo "size-check: cannot measure the RAM of $(TARGET).elf"; exit 1;; esac; \
 if [ "$$hexlen" -gt "$$flash" ]; then flash=$$hexlen; fi; \
 printf '%-12s flash %6s / %-6s (%2d%% of part)   ram %5s / %-5s (%2d%% of part)\n' \
   "$(BOARD)" "$$flash" "$(FLASH_BUDGET)" "$$((100*flash/$(FLASH_TOTAL)))" \
   "$$ram" "$(RAM_BUDGET)" "$$((100*ram/$(RAM_TOTAL)))"; \
 fail=0; \
 if [ "$$flash" -gt "$(FLASH_BUDGET)" ]; then echo "FLASH BUDGET EXCEEDED for $(BOARD)"; fail=1; fi; \
 if [ "$$ram"   -gt "$(RAM_BUDGET)"   ]; then echo "RAM BUDGET EXCEEDED for $(BOARD)";   fail=1; fi; \
 $(if $(filter 1,$(STACK_CHECK)),python3 -B scripts/avr-stack-depth.py --min-left $(STACK_MIN_LEFT) $(TARGET).elf || fail=1;) \
 exit $$fail
size-check: $(TARGET).elf $(TARGET).hex
	@$(call SIZE_CHECK_RUN,)
endif
endif

## reproducible-check: build twice from clean copies of HEAD and diff the image
reproducible-check:
	@python3 scripts/repro_build.py --make "$(MAKE)" --image $(TARGET).hex \
	   --dir /tmp/agrepro-a$(APP_SUFFIX) --dir /tmp/agrepro-b$(APP_SUFFIX) \
	   $(if $(strip $(APP_DIR)),--app-dir "$(APP_DIR)") -- \
	   BOARD=$(BOARD) CRYPTO=$(CRYPTO) $(TARGET).hex

## flash: write the firmware to a connected board
# Under ALIAS_UCCS_V3=1 outside the image directory's lock, mk/firmware.mk's
# rule runs this one again under it. flash and provenance-one (mk/release.mk)
# run size-check first (review #1645 round 6): an image over its board's
# budget is neither programmed nor published.
ifeq ($(ALIAS_V3_OUTER),)
# On Cortex-M, flash programs the image its own slot check held
# (mk/arch/cortex-m.mk's cm_write_held, reviews #1685, #1686), never the HEX
# read again; a TZ=1 build's images are tz-size-check's, not this check's.
# That check is the whole of size-check, made in flash's recipe on the one
# read of the HEX it programs, so flash does not run size-check first (review
# #1688): a check an earlier read passed is never what admits the image.
FLASH_HELD = $(if $(filter 1,$(TZ)),,$(filter cortex-m,$(ARCH)))
flash: CM_FLASH_HELD = $(FLASH_HELD)
flash: $(TARGET).hex $(if $(FLASH_HELD),$(TARGET).elf,size-check)
	$(ARCH_FLASH)
provenance-one: size-check
endif

.PHONY: firmware size-check reproducible-check flash
