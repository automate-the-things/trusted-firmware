# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# TF-M v2.3.1, the TrustZone-M secure world (#608 slice 2, ruling 1024 (a)):
# Profile Medium, BL2 on, Initial Attestation off (ruling 935: no PSA token),
# with our non-secure application (src/tz/tfm/ns), which writes the DICE
# partition's report for tfw-dice-check (xkms/cmd/tfw-dice-check). Included for every
# invocation (mk/arch/*-targets.mk), as the Cortex-M QEMU targets are.
#
# TF-M stays out of tree: scripts/tfm-build.sh fetches it at the pins
# scripts/tfm-measure.sh measured into TFM_WORK and builds there. Not in
# `make ci`, and no CI job yet (slice 2 is host-only).

# Our board name -> TF-M's platform. The QEMU target is TF-M's own an521 (an
# M33 QEMU emulates as mps2-an521), not a port of ours for AN505; the
# NUCLEO-H563ZI is a port derived from stm32h573i_dk in slice 4.
TFM_BOARDS := an521 stm32h573i-dk
TFM_BOARD  ?= an521

# Outside the checkout, as OPTEE_CACHE is: nothing TF-M builds enters the tree.
TFM_WORK ?= $(HOME)/.cache/trusted-firmware/tfm

# The last line our non-secure application prints (src/tz/tfm/ns/main.c),
# after the DICE report, whether the report ended in ok or a FAIL.
TFM_QEMU_NS_MARKER ?= tfw-ns: done

# The host checker of that report, against go-xkms's dice verifier.
TFM_DICE_CHECK := $(abspath $(TFM_WORK))/tfw-dice-check

## tfm-image: build TF-M v2.3.1 (BL2, secure with the DICE partition, our non-secure app; signed) for TFM_BOARD=an521|stm32h573i-dk, out of tree in TFM_WORK
tfm-image:
	@case " $(TFM_BOARDS) " in *" $(TFM_BOARD) "*) ;; *) \
	   echo "$@: TFM_BOARD=$(TFM_BOARD) is not one of: $(TFM_BOARDS)"; exit 1;; esac
	@case "$(abspath $(TFM_WORK))/" in "$(CURDIR)/"*) \
	   echo "$@: TFM_WORK=$(TFM_WORK) is inside the checkout: set it outside $(CURDIR)"; \
	   exit 1;; esac
	@scripts/tfm-build.sh $(TFM_BOARD) $(TFM_WORK)

## tfm-qemu-test: build TF-M for an521, boot BL2, the secure and our non-secure image on QEMU mps2-an521, and check the alias certificate the NS app read from the DICE partition with go-xkms's dice verifier
tfm-qemu-test: tfm-dice-check-bin
	@$(MAKE) --no-print-directory tfm-image TFM_BOARD=an521
	@test/integration/cortex-m/qemu_tfm_test.sh $(TFM_WORK)/out/an521 '$(TFM_QEMU_NS_MARKER)' $(TFM_DICE_CHECK)

tfm-dice-check-bin:
	@mkdir -p $(dir $(TFM_DICE_CHECK))
	@cd $(XKMS_DIR) && $(GO) build$(call go-tags,-tags,$(XKMS_TAGS)) -o $(TFM_DICE_CHECK) ./cmd/tfw-dice-check

## tfm-dice-host-check: the NS application's DICE report over the host build of the partition, checked by tfw-dice-check (no Arm toolchain or QEMU)
tfm-dice-host-check: $(HOST_DIR)/test_dice_partition
	@TFW_NS_REPORT_OUT=$(abspath $(HOST_DIR))/tfm-ns-report.log $(HOST_DIR)/test_dice_partition > $(HOST_DIR)/tfm-ns-report.run 2>&1 || \
	  { tail -n 20 $(HOST_DIR)/tfm-ns-report.run; exit 1; }
	@cd $(XKMS_DIR) && $(GO) run$(call go-tags,-tags,$(XKMS_TAGS)) ./cmd/tfw-dice-check $(abspath $(HOST_DIR))/tfm-ns-report.log

.PHONY: tfm-image tfm-qemu-test tfm-dice-check-bin tfm-dice-host-check
