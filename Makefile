# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The Makefile is the contract: CI runs the same targets a developer runs.

.DEFAULT_GOAL := help
.DELETE_ON_ERROR:
MAKEFLAGS += --no-builtin-rules
SHELL := /bin/bash

# APP_REFERENCE, DEVICEID and CRI_DIGEST (hw-test, hw-enroll; mk/go.mk) come from a provisioning
# record and are data. make exports a command-line variable to every $(shell) and recipe, and
# exporting a recursive one expands it, so a $(shell ...) inside it would run at the first $(shell)
# below. Pinned to its literal text here, before any $(shell), it is never expanded.
override APP_REFERENCE := $(value APP_REFERENCE)
override DEVICEID := $(value DEVICEID)
override CRI_DIGEST := $(value CRI_DIGEST)
override TFW_HW_APP_REFERENCE := $(value TFW_HW_APP_REFERENCE)
override TFW_HW_DEVICEID := $(value TFW_HW_DEVICEID)
override TFW_HW_CRI_DIGEST := $(value TFW_HW_CRI_DIGEST)

# BOOT_PUBKEY (boot-provision-uds; mk/boot.mk) is a file name, and data the same way. Exported: the
# recipe reads it from its environment, never as part of its own text.
override BOOT_PUBKEY := $(value BOOT_PUBKEY)
export BOOT_PUBKEY
# BENCH_KEY and BENCH_PUBKEY (mk/boot-bench.mk) and TMPDIR, where that file puts the image with the
# UDS in it, are paths and data the same way; ESP_IMAGE_VERSION and ESP_SECURE_VERSION are numbers
# mk/arch/esp32-targets.mk checks as text; LOCK_RECORD_KEY and LOCK_RECORD_PUBKEY (lock-check;
# mk/arch/cortex-m.mk) are paths. One that is not given stays unset, for its default.
# One that is given is exported by name: make exports a command-line variable, but not one an override has set again.
$(foreach v,BENCH_KEY BENCH_PUBKEY TMPDIR ESP_IMAGE_VERSION ESP_SECURE_VERSION LOCK_RECORD_KEY LOCK_RECORD_PUBKEY,$(if $(filter undefined,$(origin $(v))),,$(eval override $(v) := $$(value $(v)))$(eval export $(v))))

# VERSION and APP_EVIDENCE_REF (ALIAS_UCCS_V3=1's claims set and reference, #1555) are data the
# same way: one from the command line or the environment is pinned to its literal text here,
# before any $(shell) or export could expand it. VERSION from the environment is replaced by the
# file's, as before. VERSION is checked below, on every build; mk/firmware.mk checks
# APP_EVIDENCE_REF (64 hex digits) under ALIAS_UCCS_V3=1. A value from the command line outranks
# a plain assignment, so it is pinned with override (review #1655): without it the recursive value
# would stay and a $(shell ...) in it would expand. An environment value is pinned with a plain
# assignment (review #1661): it keeps make's normal precedence, so the application's app.mk, read
# later, still sets the digest its firmware reports. Only under make -e, where the environment
# outranks that assignment (it leaves the value recursive; GNU make 4.4 still names the origin
# "environment"), is it pinned with override.
ifeq ($(origin APP_EVIDENCE_REF),command line)
override APP_EVIDENCE_REF := $(value APP_EVIDENCE_REF)
else ifneq ($(filter environment,$(origin APP_EVIDENCE_REF)),)
APP_EVIDENCE_REF := $(value APP_EVIDENCE_REF)
ifeq ($(flavor APP_EVIDENCE_REF),recursive)
override APP_EVIDENCE_REF := $(value APP_EVIDENCE_REF)
endif
endif
ifeq ($(origin VERSION),command line)
override VERSION := $(value VERSION)
else
override VERSION := $(value VERSION)
override VERSION := $(shell cat VERSION)
endif
# Every build's VERSION, from the command line or the VERSION file, is checked here, while make
# parses and before any recipe sees it (review #1645 round 3: `make version` echoes it and
# mk/boot.mk names a file with it on the default build): letters, digits and . + _ - only, and
# not empty, so a quote, "*/", "$(", a space or a newline is refused. The check reads the raw
# text ($(value)), so a "$(" is not expanded away. ALIAS_UCCS_V3=1's limits on its length are
# scripts/ref_coswid.py's.
VERSION_CHARS := 0 1 2 3 4 5 6 7 8 9 a b c d e f g h i j k l m n o p q r s t u v w x y z \
  A B C D E F G H I J K L M N O P Q R S T U V W X Y Z . + _ -
VERSION_DROP = $(if $(2),$(call VERSION_DROP,$(subst $(firstword $(2)),,$(1)),$(wordlist 2,99,$(2))),$(1))
ifeq ($(value VERSION),)
$(error VERSION is empty: it names the image's software version)
endif
ifneq ($(call VERSION_DROP,$(value VERSION),$(VERSION_CHARS)),)
$(error VERSION may hold only letters, digits and . + _ - (it reaches a shell and a C comment); it holds others)
endif

# The Go packages the unit, coverage and lint targets run, as repo-root-relative package paths
# (./sdk/go/cmd/tfwctl ./xkms/avr ...), space separated: the CI template passes the packages a
# change reaches. Each target runs the selected packages inside its own module, from that module,
# and none for a module the selection does not reach. Unset, or ./..., runs every package.
# GO_LINT_PKGS is lint's own selection; unset, lint takes GO_TEST_PKGS (mk/go.mk go-pkgs).
GO_TEST_PKGS ?=
GO_LINT_PKGS ?=

# First: host.mk and firmware.mk both name their outputs after APP_DIR's application, and link the empty runner, app_runner_none.c, when there is none.
include mk/app.mk
include mk/host.mk
include mk/go.mk
# mk/firmware.mk reads the board's profile.mk and includes mk/arch/$(ARCH).mk.
include mk/firmware.mk
# After mk/firmware.mk: tfw-boot is a second image built by the same toolchain, and it reuses ARCH_CC, ARCH_OBJCOPY, ARCH_SIZE, HAL_DIR and the board profile that file establishes.
include mk/boot.mk
# After mk/boot.mk: board-restore writes the stock bootloader through ARCH_BOOT_FLASH's EESAVE guard.
include mk/board-restore.mk
include mk/docker.mk
include mk/integration.mk
# After mk/firmware.mk: the benchmark image is the firmware's own object list with main.c exchanged, so it needs FW_SRCS, FW_CFLAGS and the board profile.
include mk/bench.mk
include mk/release.mk
# After mk/release.mk: the SUIT manifest's to-be-signed bytes are emitted beside the image provenance-one writes.
include mk/suit.mk
# After mk/boot.mk and mk/suit.mk, for BOOT_TARGET and SUIT_OUT: the bench Mega's development-only signing key, kept outside the tree.
include mk/boot-bench.mk
# After mk/firmware.mk, for FW_CFLAGS, HAL_DIR and the board profile.
include mk/wiznet-probe.mk
# After mk/firmware.mk and mk/go.mk: the bench bake image is built with the firmware's flags and HAL, around a block tfwprov writes.
include mk/platform-bake.mk
# An architecture's own targets, for any invocation whatever its BOARD: those whose image a different build system produces (mk/arch/esp32-targets.mk: ESP-IDF) and the emulator suites (mk/arch/cortex-m-targets.mk: QEMU).
include $(wildcard mk/arch/*-targets.mk)
# OP-TEE on QEMU virt for go-enclave's arm-trustzone backend: the upstream release pin and the targets that fetch, build and boot it, under a cache outside the checkout.
include mk/optee.mk
# Last: the five CI stages are made of the targets every file above defines.
include mk/stages.mk

## help: list every target with its description
help:
	@grep -h '^## [A-Za-z0-9_.-]*:' $(MAKEFILE_LIST) | sed 's/^## //' | sort | \
	  awk '{ i = index($$0, ": "); n = i ? i : length($$0); printf "  \033[36m%-22s\033[0m %s\n", substr($$0, 1, n - 1), i ? substr($$0, i + 2) : "" }'

## version: print the project version
version:
	@echo $(VERSION)

## clean: remove every build artefact
clean:
	@[ ! -d $(BUILD_DIR) ] || find $(BUILD_DIR) -mindepth 1 -maxdepth 1 ! -path $(BUILD_DIR)/docker ! -path $(BUILD_DIR)/records -exec rm -rf {} +
	@rm -rf coverage
	@echo "cleaned"

# The scaffold's names for targets this repository names otherwise.
## all: build every image and binary (make build); nothing is flashed
all: build

## fmt: rewrite the Go sources of every module with gofmt and list what changed; the C sources are left alone
fmt:
	$(call require-tools,gofmt)
	@gofmt -l -w $(GO_MODULES) $(XKMS_DIR)

## vet: gofmt check and go vet on the Go modules go-vet covers; sdk-lint vets sdk/go
vet: go-vet

## gosec: gosec on the Go modules go-gosec covers; xkms-security scans xkms/
gosec: go-gosec

## bench: measure one board's image under simavr and enforce its budget (bench-run); BOARD= picks it
bench: bench-run

# One after another, in a sub-make each: coverage starts with clean-host. All three run whatever
# fails, so every figure is printed; each target's own floor decides the exit status.
## coverage-report: print the coverage figures of the C sources, sdk/go and xkms/
coverage-report:
	@fail=0; for t in coverage sdk-coverage xkms-coverage; do \
	  echo "--- $$t"; $(MAKE) --no-print-directory $$t || fail=1; \
	done; exit $$fail

.PHONY: all fmt vet gosec bench coverage-report

## verify-vendor: check every vendored dependency against its recorded hash
verify-vendor:
	@fail=0; \
	while read -r want file; do \
	  [ -n "$$want" ] || continue; \
	  path=$$(find test/third_party src/third_party -name "$$file" 2>/dev/null | head -1); \
	  if [ -z "$$path" ]; then echo "MISSING: $$file"; fail=1; continue; fi; \
	  got=$$(sha256sum "$$path" | cut -d' ' -f1); \
	  if [ "$$got" != "$$want" ]; then echo "HASH MISMATCH: $$path"; fail=1; \
	  else echo "  ok  $$path"; fi; \
	done < <(grep -oE '^    [0-9a-f]{64}  [A-Za-z0-9_.-]+$$' test/third_party/MANIFEST.md | sed 's/^    //'); \
	listed=$$(grep -cE '^    [0-9a-f]{64}  ' test/third_party/MANIFEST.md); \
	present=$$(find test/third_party src/third_party -type f \( -name '*.c' -o -name '*.h' -o -name '*.inc' -o -name 'LICENSE*' \) 2>/dev/null | wc -l); \
	if [ "$$listed" -ne "$$present" ]; then \
	  echo "UNRECORDED: $$present vendored files present, $$listed recorded in MANIFEST.md"; fail=1; fi; \
	exit $$fail

## ci: everything the CI gate requires: the five stages, in order
ci:
	@$(MAKE) --no-print-directory build
	@$(MAKE) --no-print-directory test
	@$(MAKE) --no-print-directory integration-test-host
	@$(MAKE) --no-print-directory security
	@echo "CI gate: green"

.PHONY: help version clean verify-vendor ci firmware-attested releasability releasability-test release-alpha in-toolchain-image-test

## releasability: no private-fleet value in any file that would be published
releasability:
	@scripts/releasability.sh

## releasability-test: the releasability gate fails on a plant, and export-ignore holds
releasability-test:
	@scripts/releasability-test.sh

## in-toolchain-image-test: scripts/in-toolchain-image.sh caps the stage's CPU bound at the daemon's NCPU
in-toolchain-image-test:
	@bash scripts/in-toolchain-image-test.sh
scripts-test: in-toolchain-image-test

## release-alpha: cut and push the next -alpha tag (vX.Y.Z-alpha and sdk/go/vX.Y.Z-alpha) to dev; DRY_RUN=1 prints them
DRY_RUN ?=
release-alpha:
	@python3 -B scripts/release_alpha.py $(if $(filter 1,$(DRY_RUN)),--dry-run)

## firmware-attested: build the DICE-HW image, which is a different image
firmware-attested:
	@$(MAKE) --no-print-directory firmware CRYPTO=atecc608a
