# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The SUIT manifest's to-be-signed bytes.

SUIT_EMIT_BIN  := $(BUILD_DIR)/tools/suit-emit-$(BOARD)
SUIT_EMIT_SRCS := tools/suit-emit/main.c tools/suit-emit/emit.c src/crypto/sha256.c
# The release files of this image (mk/release.mk's REL_NAME): a version 3 image's are its variant's
# own, so two variants never sign one another's .bin.
SUIT_OUT       := $(REL_DIR)/$(REL_NAME)

$(SUIT_EMIT_BIN): $(SUIT_EMIT_SRCS) tools/suit-emit/emit.h src/core/suit.h \
                  $(BOARD_DIR)/board_profile.h include/tfw/config.h
	@mkdir -p $(dir $@)
	@$(HOST_CC) -std=c11 -O1 -Wall -Wextra -Werror -Wconversion \
	   -Iinclude -Isrc/core -Isrc/crypto -Itools/suit-emit -I$(BOARD_DIR) \
	   -DTFW_BOARD_HEADER='"board_profile.h"' -o $@ $(SUIT_EMIT_SRCS)
# The headers it read, written by mk/ccdeps.sh ($(HOST_CC)).
-include $(SUIT_EMIT_BIN).d

# Under ALIAS_UCCS_V3=1, outside the image's lock, suit-tbs and image-tbs run again under it
# (mk/firmware.mk): the release .bin provenance-one writes and the bytes they sign are one build's.
# The release name's lock (mk/release.mk's provenance-one) is another lock: two builds with two
# BUILD_DIRs but one REL_DIR hold two image locks, and one can publish its .bin between the
# other's provenance-one and its signing step. A version 1 or 2 build holds no
# image lock at all, so another build with other flags can replace the HEX itself in that
# interval: an image read again from the HEX would be the other
# build's. So each publication names the make that made it: provenance-one writes REL_MAKE_ID
# (mk/release.mk, a random id this make drew) to its publisher file, kept in the image's build
# directory and never in REL_DIR, under the release name's lock with the digest
# of the .bin it published, and a step takes that lock and
# signs the published .bin only while the file names this make and that digest; one another build published since fails the step, which writes
# nothing. The lock is held until the step's outputs are written, so no publication lands
# between the check and them. Nothing is copied for a step: no copy outlives
# a step that failed, never ran, or whose prerequisite failed, and no step removes what
# another step reads.
SUIT_REL_BIN_LOCKED = set -e; \
  exec 9>>"$(REL_DIR)/.$(REL_NAME).lock"; python3 -B -c 'import fcntl; fcntl.flock(9, fcntl.LOCK_EX)'; \
  pub=$$(cat -- "$(REL_PUBLISHER)" 2>/dev/null) || pub=; sum=$$(sha256sum < "$(SUIT_OUT).bin") || sum=; \
  [ -n '$(REL_MAKE_ID)' ] && [ "$$pub" = "$(REL_MAKE_ID) $${sum%% *}" ] || \
    { echo "$@: $(SUIT_OUT).bin is not this build's image: another build published or wrote it after this make's provenance-one, or provenance-one did not run in this make; run make $@ again"; exit 1; }
# Both signing steps asked for in one make run one after the other, in the order asked for, also
# under -j: each depends only on provenance-one and its tool, so in parallel the
# step whose tool built first would sign first. Serial, make takes its goals in order and -k
# still runs the second after the first failed.
ifeq ($(ALIAS_V3_OUTER),)
ifeq ($(words $(sort $(filter suit-tbs image-tbs,$(MAKECMDGOALS)))),2)
.NOTPARALLEL:
endif
# The tool is this board's, so it names the signature class: a hybrid board's writes the
# .suit-tbs-pq, and for a classical board the one an earlier hybrid build left is removed.
suit-tbs: provenance-one $(SUIT_EMIT_BIN)
	@if [ -z "$(IMAGE_VERSION)" ]; then \
	  echo "suit-tbs: name the image version: IMAGE_VERSION=<n>, the trailer's image_version."; \
	  echo "  The manifest's sequence number must equal it, or the device refuses the image."; \
	  exit 1; \
	fi
	@$(SUIT_REL_BIN_LOCKED); class=$$($(SUIT_EMIT_BIN) class); pq="$(SUIT_OUT).suit-tbs-pq"; \
	 if [ "$$class" != hybrid ]; then rm -f "$${pq:?}"; pq=; fi; \
	 $(SUIT_EMIT_BIN) tbs $(SUIT_OUT).bin $(IMAGE_VERSION) $(SUIT_OUT).suit-manifest $(SUIT_OUT).suit-tbs \
	   $${pq:+"$$pq"}
	@echo "  $(SUIT_OUT).suit-manifest"
	@echo "  $(SUIT_OUT).suit-tbs"
	@if [ -f "$(SUIT_OUT).suit-tbs-pq" ]; then echo "  $(SUIT_OUT).suit-tbs-pq"; fi
endif

# SUIT_SIG_PQ=<file> is a hybrid board's second signature, over the .suit-tbs-pq. The tool refuses
# one that is missing on a hybrid board, and one that is given on a classical board.
suit-envelope: $(SUIT_EMIT_BIN)
	@if [ -z "$(SUIT_SIG)" ]; then \
	  echo "suit-envelope: name go-xkms's signature over $(SUIT_OUT).suit-tbs: SUIT_SIG=<file>"; \
	  exit 1; \
	fi
	@$(SUIT_EMIT_BIN) envelope $(SUIT_OUT).suit-manifest "$(SUIT_SIG)" $(SUIT_OUT).suit \
	   $(if $(SUIT_SIG_PQ),"$(SUIT_SIG_PQ)")
	@echo "  $(SUIT_OUT).suit"

.PHONY: suit-tbs suit-envelope

# The trailer's to-be-signed bytes, and the signed images (row ota; ADR decision 2): what every tfw-boot row reads before it measures,
# and what the application of a board that names TFM_OTA_SRCS in its profile.mk checks before MCUboot takes the image.
IMAGE_SEAL_BIN  := $(BUILD_DIR)/tools/image-seal-$(BOARD)
IMAGE_SEAL_SRCS := tools/image-seal/main.c tools/image-seal/seal.c tools/image-seal/classes.c src/core/suit.c \
                   boot/boot_image.c boot/boot_platform.c src/crypto/sha256.c \
                   src/proto/crc16.c src/proto/crc16_update.c
IMAGE_SEAL_CLASS_SRCS := src/core/suit_sig_classical.c src/core/suit_sig_hybrid.c
IMAGE_SEAL_ROW  := $(filter $(BOARD):%,$(BOOT_SUPPORTED))
# The bytes a board's stager takes: its store's staging area, or with no store the application region.
IMAGE_SEAL_STAGE := $(if $(OTA_STORE),TFW_OTA_STORE_STAGE_LEN,TFW_BOOT_APP_SIZE)
# Only a tfw-boot row is sealed here (image-seal-row): a board TF-M starts takes MCUboot's signed image, which make tfm-ota-image seals.
IMAGE_SEAL_REGION = $(SUIT_OUT).region
IMAGE_SEAL_SUIT   = $(MANIFEST_SRCS)

# One of the two class files is linked, as in the board's image: suit-emit, built for the board, names it.
$(IMAGE_SEAL_BIN): $(IMAGE_SEAL_SRCS) $(IMAGE_SEAL_CLASS_SRCS) $(SUIT_EMIT_BIN) \
                   tools/image-seal/seal.h tools/image-seal/classes.h boot/boot_image.h include/tfw/boot.h \
                   src/core/suit.h $(BOARD_DIR)/board_profile.h include/tfw/config.h
	@mkdir -p $(dir $@)
	@class=$$($(SUIT_EMIT_BIN) class) || exit 1; \
	 $(HOST_CC) -std=c11 -O1 -Wall -Wextra -Werror -Wconversion \
	   -Iinclude -Iboot -Isrc/core -Isrc/crypto -Isrc/proto -Itools/image-seal -I$(BOARD_DIR) \
	   -DTFW_BOARD_HEADER='"board_profile.h"' -DTFW_SEAL_STAGE_LEN=$(IMAGE_SEAL_STAGE) \
	   -o $@ $(IMAGE_SEAL_SRCS) src/core/suit_sig_$$class.c
# The headers it read, written by mk/ccdeps.sh ($(HOST_CC)).
-include $(IMAGE_SEAL_BIN).d

image-seal-row:
	@if [ -z "$(IMAGE_SEAL_ROW)" ]; then \
	  echo "image-seal: $(BOARD) has no tfw-boot row in mk/boot.mk's BOOT_SUPPORTED."; \
	  if [ -n "$(TFM_OTA_SRCS)" ]; then \
	    echo "  It takes its update through TF-M, whose BL2 refuses the raw image: run make tfm-ota-image."; \
	  else \
	    echo "  It names no TFM_OTA_SRCS in its profile.mk either; nothing on it reads a trailer, so no"; \
	    echo "  image is sealed for it."; \
	  fi; \
	  exit 1; \
	fi

ifeq ($(ALIAS_V3_OUTER),)
image-tbs: image-seal-row provenance-one $(IMAGE_SEAL_BIN)
	@if [ -z "$(IMAGE_VERSION)" ]; then \
	  echo "image-tbs: name the image version: IMAGE_VERSION=<n>, at or above the device's floor."; \
	  exit 1; \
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
	@if [ -n "$(IMAGE_SEAL_SUIT)" ] && [ ! -f "$(SUIT_OUT).suit" ]; then \
	  echo "image-seal: $(BOARD) $(CRYPTO) checks the SUIT manifest at OTA_ACTIVATE,"; \
	  echo "  and refuses a stream without one: make suit-tbs and suit-envelope first."; \
	  exit 1; \
	fi
# The record of an earlier stream goes before this one is written, so none is left beside a stream it does not describe.
	@rm -f "$(SUIT_OUT).signatures.json"
	@$(IMAGE_SEAL_BIN) seal $(SUIT_OUT).bin $(SUIT_OUT).tbs $(IMAGE_SIG) \
	   $(SUIT_OUT).stream $(IMAGE_SEAL_REGION) $(if $(IMAGE_SEAL_SUIT),$(SUIT_OUT).suit)
	@$(IMAGE_SEAL_BIN) classes $(SUIT_OUT).stream $(SUIT_OUT).signatures.json
	@echo "  $(SUIT_OUT).stream"
	@echo "  $(IMAGE_SEAL_REGION)"
	@echo "  $(SUIT_OUT).signatures.json"

# The sealer's test, test/unit/test_image_seal.c: its trailer, signed as go-xkms signs, through tfw-boot's own tfw_boot_evaluate with the p256-soft backend.
$(HOST_DIR)/test_image_seal: test/unit/test_image_seal.c tools/image-seal/seal.c \
        boot/boot_policy.c boot/boot_image.c boot/boot_platform.c boot/measure/measure_soft.c \
        boot/verify/verify_p256_soft.c src/crypto/sha256.c src/proto/crc16.c src/proto/crc16_update.c \
        test/mock/boot_hal_mock.c $(BOOT_TEST_DIR)/uecc.o $(HOST_DIR)/unity.o | $(HOST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) $(UECC_HOST_DEFS) -Itools/image-seal \
	   -Isrc/third_party/micro-ecc $(EXTRA_CFLAGS) -o $@ $^ $(EXTRA_LDFLAGS)

# The sealer's command line, test/unit/test_image_seal_cli.c, and its class record, test/unit/test_image_seal_classes.c: main.c as make image-tbs and make image-seal run it, included into the suite (its main renamed), so it is a prerequisite and not linked on its own. Each is built twice: for the 2560, and for it as a hybrid board, whose envelope holds two signatures.
IMAGE_SEAL_CLI_TESTS        := $(HOST_DIR)/test_image_seal_cli $(HOST_DIR)/test_image_seal_classes
IMAGE_SEAL_CLI_HYBRID_TESTS := $(IMAGE_SEAL_CLI_TESTS:%=%_hybrid)
$(IMAGE_SEAL_CLI_HYBRID_TESTS): IMAGE_SEAL_CLI_CLASS := -DTFW_SUIT_PQ_ALG=-46
$(IMAGE_SEAL_CLI_TESTS): $(HOST_DIR)/%: test/unit/%.c src/core/suit_sig_classical.c
$(IMAGE_SEAL_CLI_HYBRID_TESTS): $(HOST_DIR)/%_hybrid: test/unit/%.c src/core/suit_sig_hybrid.c
$(IMAGE_SEAL_CLI_TESTS) $(IMAGE_SEAL_CLI_HYBRID_TESTS): \
        tools/image-seal/main.c tools/image-seal/seal.c \
        tools/image-seal/classes.c src/core/suit.c \
        boot/boot_policy.c boot/boot_image.c boot/boot_platform.c boot/measure/measure_soft.c \
        boot/verify/verify_p256_soft.c src/crypto/sha256.c src/proto/crc16.c src/proto/crc16_update.c \
        test/mock/boot_hal_mock.c $(BOOT_TEST_DIR)/uecc.o $(HOST_DIR)/unity.o | $(HOST_DIR)
	@$(HOST_CC) $(BOOT_TEST_2560_CFLAGS) $(IMAGE_SEAL_CLI_CLASS) $(UECC_HOST_DEFS) -Itools/image-seal \
	   -DTFW_SEAL_STAGE_LEN=TFW_OTA_STORE_STAGE_LEN -Isrc/third_party/micro-ecc $(EXTRA_CFLAGS) -o $@ \
	   $(filter-out %image-seal/main.c,$^) $(EXTRA_LDFLAGS)

.PHONY: image-seal-row image-tbs image-seal
