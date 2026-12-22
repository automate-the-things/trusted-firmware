# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The SUIT manifest's to-be-signed bytes.

SUIT_EMIT_BIN  := $(BUILD_DIR)/tools/suit-emit-$(BOARD)
SUIT_EMIT_SRCS := tools/suit-emit/main.c tools/suit-emit/emit.c src/crypto/sha256.c
# The release files of this image (mk/release.mk's REL_NAME): a version 3 image's are its variant's
# own, so two variants never sign one another's .bin (review #1645 round 7).
SUIT_OUT       := $(REL_DIR)/$(REL_NAME)

$(SUIT_EMIT_BIN): $(SUIT_EMIT_SRCS) tools/suit-emit/emit.h $(BOARD_DIR)/board_profile.h include/tfw/config.h
	@mkdir -p $(dir $@) || { $(SUIT_SIGN_DROP); exit 1; }
	@$(HOST_CC) -std=c11 -O1 -Wall -Wextra -Werror -Wconversion \
	   -Iinclude -Isrc/crypto -Itools/suit-emit -I$(BOARD_DIR) \
	   -DTFW_BOARD_HEADER='"board_profile.h"' -o $@ $(SUIT_EMIT_SRCS) || { $(SUIT_SIGN_DROP); exit 1; }

# Under ALIAS_UCCS_V3=1, outside the image's lock, suit-tbs and image-tbs run again under it
# (mk/firmware.mk): the release .bin provenance-one writes and the bytes they sign are one build's.
# The release name's lock (mk/release.mk's provenance-one) is another lock: two builds with two
# BUILD_DIRs but one REL_DIR hold two image locks, and one can publish its .bin between the
# other's provenance-one and its signing step (review #1659). A version 1 or 2 build holds no
# image lock at all, so another build with other flags can replace the HEX itself in that
# interval (review #1659 round 13): an image read again from the HEX would be the other
# build's. So provenance-one, run for a signing step, keeps a copy of the bytes it measured and
# published under a name of this make's own (SUIT_SIGN_IMAGE, the make's process id: two
# concurrent makes never share one), and the step takes the release name's lock and signs only
# while the published .bin is those bytes; one another build published since fails the step,
# which writes nothing. The lock is held until the step's outputs are written, so no
# publication lands between the check and them; the copy is removed when the step ends.
# Each step has a copy of its own (SUIT_SIGN_IMAGE of the step's name, review #1659 round 14):
# provenance-one runs once in a make, so `make suit-tbs image-tbs` keeps one copy for each
# step it was asked for, and the first step to end removes only its own. A step that fails
# removes every copy this make kept, since make runs no further step; so does a
# prerequisite of a step that fails after provenance-one kept them (review
# #1685): the signing tools' compiles and image-seal-row inherit the step's
# REL_SIGN_KEEP and drop every copy when they fail, and provenance-one drops
# those it kept when a later copy fails.
SUIT_MAKE_PID      := $(shell echo $$PPID)
SUIT_SIGN_IMAGE     = $(TARGET).sign-$(SUIT_MAKE_PID)-$(1).bin
SUIT_SIGN_KEEP      = $(foreach g,$(sort $(1) $(filter suit-tbs image-tbs,$(MAKECMDGOALS))),$(call SUIT_SIGN_IMAGE,$(g)))
suit-tbs: REL_SIGN_KEEP = $(call SUIT_SIGN_KEEP,suit-tbs)
image-tbs: REL_SIGN_KEEP = $(call SUIT_SIGN_KEEP,image-tbs)
# A make asked for a signing step keeps its images wherever provenance-one runs first (review
# #1669): `make provenance-one suit-tbs` runs provenance-one as a goal of its own, before the
# step whose variables it would inherit, so the goals themselves name the images to keep.
ifneq ($(filter suit-tbs image-tbs,$(MAKECMDGOALS)),)
provenance-one: REL_SIGN_KEEP = $(call SUIT_SIGN_KEEP,)
endif
SUIT_SIGN_DROP      = rm -f $(foreach f,$(REL_SIGN_KEEP),'$(f)')
SUIT_REL_BIN_LOCKED = set -e; tb='$(call SUIT_SIGN_IMAGE,$@)'; \
  trap 'rc=$$?; rm -f "$$tb"; [ "$$rc" = 0 ] || $(SUIT_SIGN_DROP)' EXIT; \
  [ -f "$$tb" ] || { echo "$@: provenance-one kept no image for this step (was it a goal of its own?): run make $@ alone"; exit 1; }; \
  exec 9>>"$(REL_DIR)/.$(REL_NAME).lock"; python3 -B -c 'import fcntl; fcntl.flock(9, fcntl.LOCK_EX)'; \
  cmp -s "$$tb" "$(SUIT_OUT).bin" || { echo "$@: $(SUIT_OUT).bin is not this build's image: another build published it after this one; run make $@ again"; exit 1; }
ifeq ($(ALIAS_V3_OUTER),)
suit-tbs: provenance-one $(SUIT_EMIT_BIN)
	@if [ -z "$(IMAGE_VERSION)" ]; then \
	  echo "suit-tbs: name the image version: IMAGE_VERSION=<n>, the trailer's image_version."; \
	  echo "  The manifest's sequence number must equal it, or the device refuses the image."; \
	  $(SUIT_SIGN_DROP); exit 1; \
	fi
	@$(SUIT_REL_BIN_LOCKED); \
	 $(SUIT_EMIT_BIN) tbs $(SUIT_OUT).bin $(IMAGE_VERSION) $(SUIT_OUT).suit-manifest $(SUIT_OUT).suit-tbs
	@echo "  $(SUIT_OUT).suit-manifest"
	@echo "  $(SUIT_OUT).suit-tbs"
endif

suit-envelope: $(SUIT_EMIT_BIN)
	@if [ -z "$(SUIT_SIG)" ]; then \
	  echo "suit-envelope: name go-xkms's signature over $(SUIT_OUT).suit-tbs: SUIT_SIG=<file>"; \
	  exit 1; \
	fi
	@$(SUIT_EMIT_BIN) envelope $(SUIT_OUT).suit-manifest $(SUIT_SIG) $(SUIT_OUT).suit
	@echo "  $(SUIT_OUT).suit"

.PHONY: suit-tbs suit-envelope

# The trailer's to-be-signed bytes, and the signed images (row ota; ADR decision 2): what every tfw-boot row reads before it measures.
IMAGE_SEAL_BIN  := $(BUILD_DIR)/tools/image-seal-$(BOARD)
IMAGE_SEAL_SRCS := tools/image-seal/main.c tools/image-seal/seal.c \
                   boot/boot_image.c boot/boot_platform.c src/crypto/sha256.c \
                   src/proto/crc16.c src/proto/crc16_update.c
IMAGE_SEAL_ROW  := $(filter $(BOARD):%,$(BOOT_SUPPORTED))

$(IMAGE_SEAL_BIN): $(IMAGE_SEAL_SRCS) tools/image-seal/seal.h boot/boot_image.h include/tfw/boot.h \
                   src/core/suit.h $(BOARD_DIR)/board_profile.h include/tfw/config.h
	@mkdir -p $(dir $@) || { $(SUIT_SIGN_DROP); exit 1; }
	@$(HOST_CC) -std=c11 -O1 -Wall -Wextra -Werror -Wconversion \
	   -Iinclude -Iboot -Isrc/core -Isrc/crypto -Isrc/proto -Itools/image-seal -I$(BOARD_DIR) \
	   -DTFW_BOARD_HEADER='"board_profile.h"' -o $@ $(IMAGE_SEAL_SRCS) || { $(SUIT_SIGN_DROP); exit 1; }

image-seal-row:
	@if [ -z "$(IMAGE_SEAL_ROW)" ]; then \
	  echo "image-seal: $(BOARD) has no tfw-boot row in mk/boot.mk's BOOT_SUPPORTED;"; \
	  echo "  nothing on it reads a trailer, so no image is sealed for it."; \
	  $(SUIT_SIGN_DROP); exit 1; \
	fi

ifeq ($(ALIAS_V3_OUTER),)
image-tbs: image-seal-row provenance-one $(IMAGE_SEAL_BIN)
	@if [ -z "$(IMAGE_VERSION)" ]; then \
	  echo "image-tbs: name the image version: IMAGE_VERSION=<n>, at or above the device's floor."; \
	  $(SUIT_SIGN_DROP); exit 1; \
	fi
	@$(SUIT_REL_BIN_LOCKED); \
	 $(IMAGE_SEAL_BIN) tbs $(SUIT_OUT).bin $(IMAGE_VERSION) $(IMAGE_FLAGS) $(SUIT_OUT).tbs
	@echo "  $(SUIT_OUT).tbs"
endif

image-seal: image-seal-row $(IMAGE_SEAL_BIN)
	@if [ -z "$(IMAGE_SIG)" ]; then \
	  echo "image-seal: name go-xkms's signature over $(SUIT_OUT).tbs: IMAGE_SIG=<file>"; \
	  exit 1; \
	fi
	@if [ -n "$(MANIFEST_SRCS)" ] && [ ! -f "$(SUIT_OUT).suit" ]; then \
	  echo "image-seal: $(BOARD) $(CRYPTO) checks the SUIT manifest at OTA_ACTIVATE (ruling 121),"; \
	  echo "  and refuses a stream without one: make suit-tbs and suit-envelope first."; \
	  exit 1; \
	fi
	@$(IMAGE_SEAL_BIN) seal $(SUIT_OUT).bin $(SUIT_OUT).tbs $(IMAGE_SIG) \
	   $(SUIT_OUT).stream $(SUIT_OUT).region $(if $(MANIFEST_SRCS),$(SUIT_OUT).suit)
	@echo "  $(SUIT_OUT).stream"
	@echo "  $(SUIT_OUT).region"

# The sealer's test, test/unit/test_image_seal.c: its trailer, signed as go-xkms signs, through tfw-boot's own tfw_boot_evaluate with the p256-soft backend.
$(HOST_DIR)/test_image_seal: test/unit/test_image_seal.c tools/image-seal/seal.c \
        boot/boot_policy.c boot/boot_image.c boot/boot_platform.c boot/measure/measure_soft.c \
        boot/verify/verify_p256_soft.c src/crypto/sha256.c src/proto/crc16.c src/proto/crc16_update.c \
        test/mock/boot_hal_mock.c $(BOOT_TEST_DIR)/uecc.o $(HOST_DIR)/unity.o | $(HOST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) $(UECC_HOST_DEFS) -Itools/image-seal \
	   -Isrc/third_party/micro-ecc $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The sealer's command line, test/unit/test_image_seal_cli.c: main.c as make image-tbs and make image-seal run it, included into the suite (its main renamed), so it is a prerequisite and not linked on its own.
$(HOST_DIR)/test_image_seal_cli: test/unit/test_image_seal_cli.c tools/image-seal/main.c tools/image-seal/seal.c \
        boot/boot_policy.c boot/boot_image.c boot/boot_platform.c boot/measure/measure_soft.c \
        boot/verify/verify_p256_soft.c src/crypto/sha256.c src/proto/crc16.c src/proto/crc16_update.c \
        test/mock/boot_hal_mock.c $(BOOT_TEST_DIR)/uecc.o $(HOST_DIR)/unity.o | $(HOST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) $(UECC_HOST_DEFS) -Itools/image-seal \
	   -Isrc/third_party/micro-ecc $(EXTRA_CFLAGS) -o $@ \
	   $(filter-out %image-seal/main.c,$^) $(EXTRA_LDFLAGS)

.PHONY: image-seal-row image-tbs image-seal
