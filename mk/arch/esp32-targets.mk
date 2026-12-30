# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The ESP32 port's targets.

ESP_ROOT      := $(BUILD_DIR)/esp32
# A version-3 image (ALIAS_UCCS_V3=1) has a directory of its own, as mk/firmware.mk's FW_DIR gives it.
ESP_OUT        = $(ESP_ROOT)/$(BOARD)-$(ESP_TARGET)-$(CRYPTO)$(if $(filter 1,$(ALIAS_UCCS_V3)),-uccs-v3)$(if $(filter 1,$(PROVISION)),-prov)$(APP_SUFFIX)
# An application (APP_DIR, mk/app.mk) is its own list, compiled with mk/firmware.mk's APP_FW_CFLAGS and not the firmware's: include/, the HAL's app/ (its hal_types.h alone) and the board only, never src/.
ESP_APP_SRCS   = $(addprefix $(APP_ABS)/,$(APP_SRCS))
ESP_APP_CFLAGS = $(foreach f,$(filter-out -Iinclude -I$(APP_HAL_DIR) -I$(BOARD_DIR) -DTFW_BOARD_HEADER=%,$(APP_FW_CFLAGS)),$(if $(filter -I%,$(f)),-I$(abspath $(f:-I%=%)),$(f)))
# Generated on first build, never committed, shared by every ESP32 image this build directory holds.
ESP_SIGN_KEY  := $(ESP_ROOT)/keys/secure_boot_signing_key.pem
# Layer 0's ES256 image key (docs/esp32-p4/architecture.md section 2.2). With none given, the
# development-only key in test/testdata/keys (plan 48 slice 0): public by being in this repository,
# for tests and the bench only. A named key that does not exist stops the build: none is generated.
ESP_DEV_KEY_DIR   := test/testdata/keys
ESP_DEV_IMAGE_KEY := $(ESP_DEV_KEY_DIR)/DEVELOPMENT-ONLY-esp32-l0-image-key-p256.pem
ESP_IMAGE_KEY     ?= $(ESP_DEV_IMAGE_KEY)
# A production build (ESP_PRODUCTION=1, which every release build sets) refuses the development
# key: the SHA-256 of the given key's public key (DER SubjectPublicKeyInfo) against the one
# recorded beside the development key. Computed only for a production build. A production build
# whose recorded digest is missing or empty cannot tell the development key from another: it
# refuses every key (fail closed). ESP_DEV_IMAGE_KEY_DIGEST is a variable so the tests can name
# a missing one; the key path goes to the shell single-quoted with its own quotes escaped.
ESP_PRODUCTION    ?= 0
ESP_DEV_IMAGE_KEY_DIGEST := $(ESP_DEV_KEY_DIR)/DEVELOPMENT-ONLY-esp32-l0-image-key-p256.pub.sha256
esp_shq                   = '$(subst ','\'',$(1))'
ESP_DEV_IMAGE_KEY_SHA256 = $(firstword $(shell cat $(call esp_shq,$(ESP_DEV_IMAGE_KEY_DIGEST)) 2>/dev/null))
ESP_IMAGE_KEY_SHA256     = $(firstword $(shell openssl pkey -in $(call esp_shq,$(ESP_IMAGE_KEY)) -noout 2>/dev/null && openssl pkey -in $(call esp_shq,$(ESP_IMAGE_KEY)) -pubout -outform DER 2>/dev/null | sha256sum))
ESP_IMAGE_KEY_REFUSED    = $(if $(filter 1,$(ESP_PRODUCTION)),$(if $(ESP_DEV_IMAGE_KEY_SHA256),$(if $(ESP_IMAGE_KEY_SHA256),$(if $(filter $(ESP_DEV_IMAGE_KEY_SHA256),$(ESP_IMAGE_KEY_SHA256)),the development-only key; a production image needs its own,),no public key could be read from it with openssl),the development key's digest $(ESP_DEV_IMAGE_KEY_DIGEST) is missing or empty: no key can be told apart from the development key))
ESP_L0_SEAL   := boot/hal/esp32/l0_seal.py
ESP_L0_GEN     = $(ESP_OUT)/tfw_l0
# Trailer v1's image_version, the anti-rollback number the gate holds against the floor in tfw_floor. 0 is refused, and so is one past its 32-bit field.
ESP_IMAGE_VERSION ?= 1
ESP_IMAGE_VERSION_MAX := 4294967295
# ESP-IDF's secure_version, the number held against the eFuse where the target has ESP-IDF's anti-rollback. Each step burns one of ESP_SEC_VER_MAX bits for good, so only a release that closes a security hole raises it; it never passes ESP_IMAGE_VERSION.
ESP_SECURE_VERSION ?= 1
# Non-empty where boards/<board>/profile.mk lists this target for ESP-IDF's anti-rollback.
ESP_ANTI_ROLLBACK   = $(filter $(ESP_TARGET),$(ESP_ANTI_ROLLBACK_TARGETS))
ESP_SEC_VER_MAX    := 16
# $(call esp_not_decimal,VALUE): non-empty unless VALUE is one decimal number with no leading zero,
# which C reads as octal. Make checks the form itself, so no shell sees a value before it passes;
# the Makefile pins both versions to their literal text, so make runs no function in one either.
esp_non_digits    = $(subst 0,,$(subst 1,,$(subst 2,,$(subst 3,,$(subst 4,,$(subst 5,,$(subst 6,,$(subst 7,,$(subst 8,,$(subst 9,,$(1)))))))))))
esp_not_decimal   = $(if $(1),$(call esp_non_digits,$(1))$(filter-out 0,$(filter 0%,$(1))),empty)
ESP_NOT_DECIMAL   = is not a number in decimal digits with no leading zero
# Why each version is refused; empty when it is not. The recipe checks the image version first.
ESP_IMAGE_VERSION_REFUSED  = $(if $(call esp_not_decimal,$(ESP_IMAGE_VERSION)),$(ESP_NOT_DECIMAL),$(shell if ! [ $(ESP_IMAGE_VERSION) -le $(ESP_IMAGE_VERSION_MAX) ] 2>/dev/null; then echo "is past the trailer's 32-bit version field"; fi))
ESP_SECURE_VERSION_REFUSED = $(if $(call esp_not_decimal,$(ESP_SECURE_VERSION)),$(ESP_NOT_DECIMAL),$(shell if ! [ $(ESP_SECURE_VERSION) -le $(ESP_SEC_VER_MAX) ] 2>/dev/null; then echo "is past the $(ESP_SEC_VER_MAX)-bit secure-version eFuse"; elif ! [ $(ESP_SECURE_VERSION) -le $(ESP_IMAGE_VERSION) ] 2>/dev/null; then echo "is above ESP_IMAGE_VERSION $(ESP_IMAGE_VERSION)"; fi))
# Layer 0 holds image_version against the record in tfw_floor; where ESP-IDF's anti-rollback is on (the esp32c3 QEMU target) it also holds secure_version against the eFuse. Off on every other target and on both boards (boot/hal/esp32/l0_floor.h).
ESP_L0_FUSE_FLOOR   = $(if $(ESP_ANTI_ROLLBACK),1,0)
# esp32-build also builds the example application's image beside the one with none, unless ESP_APP_EXAMPLE=0, APP_DIR is set (that build is the example's) or PROVISION=1; esp32-qemu-test keeps it for the esp32c3 image only, whose example image it boots.
ESP_APP_EXAMPLE    ?= 1
ESP_APP_EXAMPLE_RUN = $(and $(filter 1,$(ESP_APP_EXAMPLE)),$(if $(strip $(APP_DIR)),,1),$(if $(filter 1,$(PROVISION)),,1))
ESP_PROJECT   := mk/arch/esp32
ESP32_BOARDS  := $(notdir $(patsubst %/profile.mk,%,$(shell grep -l '^ARCH[[:space:]]*:\?=[[:space:]]*esp32[[:space:]]*$$' boards/*/profile.mk)))

esp_empty :=
esp_space := $(esp_empty) $(esp_empty)
esp_list   = $(subst $(esp_space),;,$(strip $(1)))
# ESP_SDKCONFIG_EXTRA is a space-separated list of overlays, each its own SDKCONFIG_DEFAULTS entry in the order given, so a later file wins.
ESP_SDKCONFIG_MISSING = $(strip $(foreach f,$(ESP_SDKCONFIG_EXTRA),$(if $(wildcard $(f)),,$(f))))

# ESP-IDF's command line, once for every step it is run for.
ESP_IDF_RUN = idf.py -C $(ESP_PROJECT) -B $(abspath $(ESP_OUT))/idf -DIDF_TARGET=$(ESP_TARGET) \
	   -DSDKCONFIG=$(abspath $(ESP_OUT))/sdkconfig \
	   -DSDKCONFIG_DEFAULTS="$(abspath $(ESP_PROJECT)/sdkconfig.defaults);$(abspath $(BOARD_DIR)/sdkconfig.defaults);$(if $(ESP_SDKCONFIG_EXTRA),$(call esp_list,$(abspath $(ESP_SDKCONFIG_EXTRA)));)$(abspath $(ESP_OUT))/sdkconfig.build" \
	   -DTFW_ROOT=$(CURDIR) -DTFW_BOARD_DIR=$(abspath $(BOARD_DIR)) \
	   -DTFW_SRCS="$(call esp_list,$(abspath $(FW_SRCS) $(ARCH_EXTRA_SRCS)))" \
	   -DTFW_DEFS="$(call esp_list,$(PROV_DEFS) $(ALIAS_DEFS) $(ESP_V3_DEFS) $(AUTH_DEFS) $(STAGE_DEFS) $(APP_DEFS) -DTFW_L0_FUSE_FLOOR=$(ESP_L0_FUSE_FLOOR))" \
	   $(ESP_V3_DIR_ARG)-DTFW_APP_SRCS="$(call esp_list,$(ESP_APP_SRCS))" \
	   -DTFW_APP_CFLAGS="$(call esp_list,$(ESP_APP_CFLAGS))"
ESP_IDF_FAILED = { tail -n 40 $(ESP_OUT)/build.log; \
	   echo "esp32-build: FAILED, full log in $(ESP_OUT)/build.log"; exit 1; }

# Version 3 of the claims set (ALIAS_UCCS_V3=1, mk/firmware.mk, which refuses a tier that mints no
# certificate). The template header reaches the component through TFW_DEFS, and the two generated
# headers' directory through TFW_ALIAS_V3_DIR; every other image is given neither. The tag-id is
# drawn over the build's inputs before alias_tmpl_v3.c, the one source that reads it, compiles:
# idf.py's reconfigure writes the sdkconfig, the compile commands and the link's flags, and
# ref_coswid.py --esp-idf-build digests those, the sources and headers they name, ESP-IDF's
# components and the toolchain, each path named by its root and never by where it lies. "fw" is the
# SHA-256 layer 0 measures and hands over, read back from the sealed image, and an application is
# held to the APP_EVIDENCE_REF its app.mk names before anything is built. A reference left from an
# earlier build goes first, so a build that fails leaves none.
ifeq ($(ALIAS_UCCS_V3),1)
ESP_V3_DIR     = $(ESP_OUT)/alias-v3
ESP_V3_ID_H    = $(ESP_V3_DIR)/alias_v3_id.h
ESP_V3_DEFS    = -DTFW_ALIAS_TMPL_HEADER=\"$(ALIAS_V3_TMPL_H)\"
ESP_V3_DIR_ARG = -DTFW_ALIAS_V3_DIR=$(abspath $(ESP_V3_DIR)) $(esp_empty)
ESP_V3_SET     = $(if $(APP_NAME),--app) $(if $(HSM_DEFS),--hsm)
ESP_REF_COSWID = python -B scripts/ref_coswid.py
define ESP_V3_BEFORE_BUILD
@$(if $(and $(APP_NAME),$(if $(strip $(APP_EVIDENCE_REF)),,1)),echo "esp32-build: $(APP_NAME) names no APP_EVIDENCE_REF in its app.mk: no reference for its app layer"; exit 1,true)
@rm -f $(ESP_OUT)/trusted-firmware.coswid && mkdir -p $(ESP_V3_DIR)
@$(ESP_REF_COSWID) --layout-header $(ESP_V3_DIR)/alias_v3_layout.h --version-env TFW_ALIAS_V3_VERSION $(ESP_V3_SET)
@$(ESP_IDF_RUN) \
   reconfigure > $(ESP_OUT)/build.log 2>&1 || $(ESP_IDF_FAILED)
@$(ESP_REF_COSWID) --id-header $(ESP_V3_ID_H) --tag-name-env TFW_ALIAS_V3_NAME \
   --version-env TFW_ALIAS_V3_VERSION $(ESP_V3_SET) --identity-env TFW_ALIAS_V3_IDENTITY \
   --esp-idf-build $(ESP_OUT)/idf --sdkconfig $(ESP_OUT)/sdkconfig \
   --input-tree include --input-tree src --input-tree boot --input-tree $(BOARD_DIR) \
   $(if $(APP_NAME),--input-tree $(APP_ABS) --input-root app=$(APP_ABS)) \
   --input-root build=$(BUILD_DIR) --input-root idf="$$IDF_PATH"
endef
define ESP_V3_AFTER_SEAL
@$(ESP_REF_COSWID) --from-header $(ESP_V3_ID_H) --sealed-image $(ESP_OUT)/trusted-firmware.bin \
   $(if $(APP_NAME),--layer "app=$$TFW_APP_EVIDENCE_REF") --out $(ESP_OUT)/trusted-firmware.coswid
@echo "built $(ESP_OUT)/trusted-firmware.coswid, the image's reference CoSWID"
endef
endif

## esp32-build: build an ESP32 board's ESP-IDF image (BOARD=esp32-qemu|esp32p4-poe, ESP_TARGET for QEMU, ESP_SDKCONFIG_EXTRA="<file> ..." for a deployment's overlays in order, e.g. HIL-0 and a static address, ESP_IMAGE_VERSION, ESP_SECURE_VERSION, SERIAL and OPERATOR_PUBKEY for tfw_plat)
esp32-build: $(TFWPROV_BIN) $(SUIT_EMIT_BIN)
	@$(if $(ESP_SDKCONFIG_MISSING),$(error esp32-build: ESP_SDKCONFIG_EXTRA names no such file: $(ESP_SDKCONFIG_MISSING)))
	@$(if $(ESP_IMAGE_VERSION_REFUSED),$(error esp32-build: ESP_IMAGE_VERSION $(ESP_IMAGE_VERSION) $(ESP_IMAGE_VERSION_REFUSED)))
	@$(if $(ESP_SECURE_VERSION_REFUSED),$(error esp32-build: ESP_SECURE_VERSION $(ESP_SECURE_VERSION) $(ESP_SECURE_VERSION_REFUSED)))
	@$(if $(wildcard $(ESP_IMAGE_KEY)),,$(error esp32-build: ESP_IMAGE_KEY names no such file: $(ESP_IMAGE_KEY); none is generated: name a key that exists, or none for the development-only key in $(ESP_DEV_KEY_DIR)))
	@$(if $(ESP_IMAGE_KEY_REFUSED),$(error esp32-build: ESP_PRODUCTION=1 refuses ESP_IMAGE_KEY $(ESP_IMAGE_KEY): $(ESP_IMAGE_KEY_REFUSED)))
	@if [ "$(ARCH)" != esp32 ]; then \
	   echo "esp32-build: $(BOARD) is ARCH $(ARCH); the ESP32 boards are: $(ESP32_BOARDS)"; exit 1; fi
	@if [ -z "$(filter $(ESP_TARGET),$(ESP_TARGETS))" ]; then \
	   echo "esp32-build: $(BOARD) runs on $(ESP_TARGETS), not ESP_TARGET=$(ESP_TARGET)"; exit 1; fi
	@case "$(ESP_L0_VERIFY)" in p256-rom|p256-soft) ;; \
	   *) echo "esp32-build: $(BOARD) sets ESP_L0_VERIFY '$(ESP_L0_VERIFY)', not p256-rom or p256-soft"; exit 1;; esac
	@case "$(ESP_PULSE)" in poll|rmt) ;; \
	   *) echo "esp32-build: $(BOARD) sets ESP_PULSE '$(ESP_PULSE)', not poll or rmt"; exit 1;; esac
	@if [ "$(ESP_PULSE)" = rmt ] && [ "$(ESP_TARGET)" = esp32 ]; then \
	   echo "esp32-build: ESP_PULSE=rmt needs RX ping-pong, which the esp32 has not; it polls"; exit 1; fi
	@if [ "$(PROVISION)" = 1 ] && [ -z "$(ARCH_PROV_SRCS_$(CRYPTO))" ]; then \
	   echo "esp32-build: no provisioning image for the $(CRYPTO) tier -- only $(ARCH_CRYPTO_TIERS) burns a UDS"; exit 1; fi
	@command -v idf.py >/dev/null || { \
	   echo "esp32-build: idf.py not found. Export ESP-IDF $(ESP_IDF_VERSION) first:"; \
	   echo "  . \$$IDF_PATH/export.sh    (see docs/multi-arch/adr-esp-idf-integration.md)"; exit 1; }
	@v=$$(idf.py --version 2>/dev/null); case "$$v" in *"$(ESP_IDF_VERSION)"*) ;; \
	   *) echo "esp32-build: ESP-IDF is '$$v'; this tree is pinned to $(ESP_IDF_VERSION)"; exit 1;; esac
	@mkdir -p $(ESP_OUT) $(dir $(ESP_SIGN_KEY))
	@[ -f $(ESP_SIGN_KEY) ] || espsecure.py generate_signing_key --version 2 --scheme rsa3072 \
	   $(ESP_SIGN_KEY) > /dev/null
	@# The bootloader component reads these beside the sdkconfig: the board's
	@# directory and layer 0's verify, and the key slot with the image key in it.
	@mkdir -p $(ESP_L0_GEN)
	@printf 'set(TFW_BOARD_DIR "%s")\nset(TFW_L0_VERIFY "%s")\nset(TFW_L0_FUSE_FLOOR "%s")\n' \
	   "$(abspath $(BOARD_DIR))" "$(ESP_L0_VERIFY)" "$(ESP_L0_FUSE_FLOOR)" > $(ESP_L0_GEN)/tfw_l0.cmake
	@python $(ESP_L0_SEAL) keyslot $(ESP_IMAGE_KEY) $(ESP_L0_GEN)/p256_key_slot.c > $(ESP_L0_GEN)/pin.hex
	@$(TFWPROV_BIN) --bake-eeprom --serial $(or $(SERIAL),$(PLATBAKE_CHECK_SERIAL)) \
	   --pubkey-hash $$(cat $(ESP_L0_GEN)/pin.hex) $(if $(OPERATOR_PUBKEY),--operator-pubkey $(OPERATOR_PUBKEY) )--out $(ESP_L0_GEN)/tfw_plat.eep > /dev/null
	@$(PLATBAKE_HEX2BIN) -I ihex -O binary $(ESP_L0_GEN)/tfw_plat.eep $(ESP_OUT)/tfw_plat.bin
	@printf 'CONFIG_SECURE_BOOT_SIGNING_KEY="%s"\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="%s"\n' \
	   "$(abspath $(ESP_SIGN_KEY))" "$(abspath $(BOARD_DIR)/partitions.csv)" > $(ESP_OUT)/sdkconfig.build
	@# Where the board turns anti-rollback on, layer 0 refuses an image whose
	@# secure version is above its trailer's image_version.
	@$(if $(ESP_ANTI_ROLLBACK),printf 'CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK=y\nCONFIG_BOOTLOADER_APP_SECURE_VERSION=%s\n' \
	   "$(ESP_SECURE_VERSION)" >> $(ESP_OUT)/sdkconfig.build,true)
	@# Regenerated from the defaults every time: a stale sdkconfig would keep
	@# a setting the defaults no longer say.
	@rm -f $(ESP_OUT)/sdkconfig $(ESP_OUT)/trusted-firmware.cdx.json
	$(ESP_V3_BEFORE_BUILD)
	@$(ESP_IDF_RUN) \
	   build > $(ESP_OUT)/build.log 2>&1 || $(ESP_IDF_FAILED)
	@python $(ESP_L0_SEAL) seal $(ESP_OUT)/idf/trusted-firmware.bin $(ESP_OUT)/trusted-firmware.bin \
	   --board-profile $(BOARD_DIR)/board_profile.h --version $(ESP_IMAGE_VERSION) \
	   --image-key $(ESP_IMAGE_KEY) --sign-key $(ESP_SIGN_KEY) --suit-emit $(SUIT_EMIT_BIN)
	$(ESP_V3_AFTER_SEAL)
	@# The SBOM: the archives the link's map names, and for libmain.a, our own component, the
	@# sources idf.py compiled into it. The esp32 image has no cyclonedx to validate it with.
	@cc=$$(sed -n 's/^ *"c_compiler": *"\(.*\)",*$$/\1/p' $(ESP_OUT)/idf/project_description.json); \
	   $(call sbom-write,$(ESP_OUT)/trusted-firmware.cdx.json,--name "$(REL_NAME)-$(ESP_TARGET)" --cc "$$cc" \
	   --build esp_idf --map "$(ESP_OUT)/idf/trusted-firmware.map" --own libmain.a \
	   $(addprefix --source ,$(abspath $(FW_SRCS) $(ARCH_EXTRA_SRCS)) $(ESP_APP_SRCS)),:)
	@echo "built $(ESP_OUT)/trusted-firmware.bin ($(BOARD) on $(ESP_TARGET), $(CRYPTO) tier) and $(ESP_OUT)/tfw_plat.bin"
	@echo "built $(ESP_OUT)/trusted-firmware.cdx.json, the image's SBOM"
	@# With no APP_DIR, the image above must hold none of an application's
	@# symbols, and the example application is then built and linked as well
	@# (app-firmware-check, mk/app.mk), into a build directory of its own
	@# (APP_SUFFIX), and its ELF must keep them: the ESP-IDF link with
	@# TFW_APP_SRCS set, which CI's ESP32 Build job runs only through here (#466).
	@# ESP_APP_EXAMPLE=0 skips both; a PROVISION=1 image is never checked. The
	@# shell text inside these $(if)s holds no comma: one would end the branch.
	@$(if $(ESP_APP_EXAMPLE_RUN), \
	   $(APP_SYMBOLS) $(ESP_OUT)/idf/trusted-firmware.elf '$(APP_OWN_SYMBOLS)' > /dev/null; rc=$$?; \
	   [ $$rc = 1 ] || { echo "esp32-build: $(ESP_OUT)/idf/trusted-firmware.elf holds application symbols with no APP_DIR (app_symbols.py rc=$$rc)"; exit 1; },true)
	@# A dry run (make -n) still runs a line that names $$(MAKE); this one only
	@# says what it would do, as esp32-overlay-selftest's dry run expects.
	@$(if $(ESP_APP_EXAMPLE_RUN),$(if $(findstring n,$(firstword -$(MAKEFLAGS))), \
	   echo "esp32-build: then app-firmware-check BOARD=$(BOARD)", \
	   start=$$(date +%s); $(MAKE) --no-print-directory app-firmware-check BOARD=$(BOARD) && \
	   echo "esp32-build: the example application's image took $$(( $$(date +%s) - start )) s"),true)

esp32-build: export TFW_REL_VERSION = $(value VERSION)

# What version 3's steps read from the environment, never through a shell's quotes.
ifeq ($(ALIAS_UCCS_V3),1)
esp32-build: export TFW_ALIAS_V3_VERSION = $(value VERSION)
esp32-build: export TFW_ALIAS_V3_NAME = $(ALIAS_V3_TAG_NAME)
esp32-build: export TFW_ALIAS_V3_IDENTITY = version=$(value VERSION) app=$(APP_NAME) \
  appref=$(if $(APP_NAME),$(APP_EVIDENCE_REF)) target=$(ESP_TARGET) idf=$(ESP_IDF_VERSION)
esp32-build: export TFW_APP_EVIDENCE_REF = $(APP_EVIDENCE_REF)
endif

## esp32-qemu-test: Espressif's QEMU: secure boot v2 and layer 0's ES256 gate, CDI and DeviceID across reboots, tampered and mis-sealed images and manifests refused, the wire over Ethernet
# The esp32c3 machine's run, then the esp32's: one at a time, so neither QEMU
# starves the other of CPU on a shared runner (#319), and the esp32 run still
# runs when the esp32c3's fails. CI runs each machine's targets as legs of one
# job (#1535), and ESP_QEMU_PART as more legs.
esp32-qemu-test:
	@rc=0; $(MAKE) --no-print-directory esp32-qemu-test-esp32c3 || rc=1; \
	 $(MAKE) --no-print-directory esp32-qemu-test-esp32 || rc=1; \
	 exit $$rc
	@echo "esp32-qemu-test: green"

# ESP_QEMU_PART: which of qemu_test.py's parts a run takes, comma-separated
# (ota, ota-rounds, ota-confirm, gate, prov; its --part); empty, every part. A leg builds only the
# images its parts boot: the example application's two for gate, the PROVISION=1
# image and the operator session's for prov.
ESP_QEMU_PART ?=
# The operator key of the provisioning image's platform block, test only: the P-256
# point of OPERATOR_KEY in qemu_test.py, which signs with it. The operator session is linked into
# an image of its own; the board's keeps the open gate (docs/esp32-p4/architecture.md 2.5).
ESP_QEMU_OPERATOR := fdd6b46e30588d1f893d18bc3af8f13d05508e1fbcb59a149a98221a8426c864bb771321afddc3a9fadf7fe24cd9adb5662f224384f8c8a431529c67d9a814b1
ESP_QEMU_OPSESS   := $(ESP_ROOT)/esp32-qemu-esp32c3-hmac-p256-auth_session
# The example application's image on the version-3 claims set and its reference
# CoSWID: qemu_test.py's step 7b reads the directory from the environment.
ESP_QEMU_UCCS_V3  := $(ESP_ROOT)/esp32-qemu-esp32c3-hmac-p256-uccs-v3-app-heartbeat
ESP_QEMU_V3_BUILD := app-firmware-check BOARD=esp32-qemu ESP_TARGET=esp32c3 ALIAS_UCCS_V3=1
esp_comma     := ,
esp_qemu_parts = $(subst $(esp_comma),$(esp_space),$(ESP_QEMU_PART))
esp_qemu_part  = $(if $(strip $(ESP_QEMU_PART)),$(filter $(1),$(esp_qemu_parts)),$(1))
esp_qemu_run   = export ESP_IMAGE_KEY='$(abspath $(ESP_IMAGE_KEY))'; python test/integration/esp32/qemu_test.py $(1)$(if $(strip $(ESP_QEMU_PART)), --part=$(ESP_QEMU_PART))

esp32-qemu-prep:
	@v=$$(qemu-system-riscv32 --version 2>/dev/null | head -n 1); case "$$v" in *"$(ESP_QEMU_VERSION)"*) ;; \
	   *) echo "esp32-qemu-test: QEMU is '$$v'; this tree is pinned to $(ESP_QEMU_VERSION)"; exit 1;; esac
	@mkdir -p $(ESP_ROOT)
	@cd test/integration/esp32 && $(GO) build$(call go-tags,-tags) -o $(abspath $(ESP_ROOT))/wirecheck ./wirecheck

## esp32-qemu-test-esp32c3: esp32-qemu-test's esp32c3 run alone (hmac-p256 tier, its PROVISION=1, operator session, example application and ALIAS_UCCS_V3=1 example images); ESP_QEMU_PART=ota|ota-rounds|ota-confirm|gate|prov for one part
esp32-qemu-test-esp32c3: esp32-qemu-prep
	@$(MAKE) --no-print-directory esp32-build BOARD=esp32-qemu ESP_TARGET=esp32c3$(if $(call esp_qemu_part,gate),, ESP_APP_EXAMPLE=0)
	@$(if $(call esp_qemu_part,prov),$(MAKE) --no-print-directory esp32-build BOARD=esp32-qemu ESP_TARGET=esp32c3 PROVISION=1 ESP_APP_EXAMPLE=0 OPERATOR_PUBKEY=$(ESP_QEMU_OPERATOR),true)
	@$(if $(call esp_qemu_part,prov),$(MAKE) --no-print-directory esp32-build BOARD=esp32-qemu ESP_TARGET=esp32c3 BOARD_FEATURES_ON=AUTH_SESSION ESP_APP_EXAMPLE=0 ESP_OUT=$(ESP_QEMU_OPSESS),true)
	@# A dry run says what it would do: app-firmware-check copies and removes files.
	@$(if $(call esp_qemu_part,gate),$(if $(findstring n,$(firstword -$(MAKEFLAGS))), \
	   echo "esp32-qemu-test: then $(ESP_QEMU_V3_BUILD)", \
	   $(MAKE) --no-print-directory $(ESP_QEMU_V3_BUILD)),true)
	@export ESP_QEMU_UCCS_V3='$(abspath $(ESP_QEMU_UCCS_V3))'; \
	   $(call esp_qemu_run,$(ESP_ROOT)/esp32-qemu-esp32c3-hmac-p256 esp32c3 $(ESP_ROOT)/wirecheck \
	   $(BUILD_DIR)/tools/suit-emit-esp32-qemu $(ESP_ROOT)/esp32-qemu-esp32c3-hmac-p256-prov \
	   $(ESP_ROOT)/esp32-qemu-esp32c3-hmac-p256-app-heartbeat $(ESP_QEMU_OPSESS))
	@echo "esp32-qemu-test-esp32c3: green"

## esp32-qemu-test-esp32: esp32-qemu-test's esp32 run alone (none tier); ESP_QEMU_PART=ota|ota-rounds|ota-confirm|gate for one part
esp32-qemu-test-esp32: esp32-qemu-prep
	@$(MAKE) --no-print-directory esp32-build BOARD=esp32-qemu ESP_TARGET=esp32 ESP_APP_EXAMPLE=0
	@$(call esp_qemu_run,$(ESP_ROOT)/esp32-qemu-esp32-none esp32 $(ESP_ROOT)/wirecheck \
	   $(BUILD_DIR)/tools/suit-emit-esp32-qemu)
	@echo "esp32-qemu-test-esp32: green"

## esp32-overlay-selftest: ESP_SDKCONFIG_EXTRA's files reach SDKCONFIG_DEFAULTS in order, and a missing one stops the build
esp32-overlay-selftest:
	@t=$$(mktemp -d) && trap 'rm -rf "$$t"' EXIT && touch $$t/a $$t/b && \
	defs='/boards/esp32p4-poe/sdkconfig.defaults;' && \
	build='$(abspath $(ESP_ROOT))/esp32p4-poe-esp32p4-none/sdkconfig.build"' && \
	for c in ":" "$$t/a:$$t/a;" "$$t/a $$t/b:$$t/a;$$t/b;" "$$t/b $$t/a:$$t/b;$$t/a;"; do \
	  out=$$($(MAKE) --no-print-directory -n esp32-build BOARD=esp32p4-poe CRYPTO=none \
	    ESP_SDKCONFIG_EXTRA="$${c%%:*}" 2>&1) || { echo "selftest: esp32-build refused '$${c%%:*}'"; exit 1; }; \
	  case $$out in *"$$defs$${c#*:}$$build"*) ;; \
	    *) echo "selftest: '$${c%%:*}' did not give SDKCONFIG_DEFAULTS ...$$defs$${c#*:}...sdkconfig.build"; exit 1 ;; esac; \
	done; \
	if out=$$($(MAKE) --no-print-directory -n esp32-build BOARD=esp32p4-poe CRYPTO=none \
	    ESP_SDKCONFIG_EXTRA="$$t/a $$t/missing" 2>&1); then \
	  echo "selftest: esp32-build took a missing overlay"; exit 1; fi; \
	case $$out in *"no such file: $$t/missing"*) ;; \
	  *) echo "selftest: esp32-build did not name the missing overlay"; exit 1 ;; esac
	@echo "esp32-overlay-selftest: green"

.PHONY: esp32-build esp32-qemu-test esp32-qemu-prep esp32-qemu-test-esp32c3 esp32-qemu-test-esp32 esp32-overlay-selftest
