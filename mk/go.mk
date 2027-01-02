# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# sdk/go is a real Go module and carries the FULL Go gate set, gofmt, vet, govulncheck, `go mod verify`.

GO       ?= go
SDK_DIR  := sdk/go

# GO_BUILD_TAGS is the CI template's tag set, space separated: ci.yml passes it to every stage it calls.
GO_BUILD_TAGS ?=
go_tags_empty :=
go_tags_space := $(go_tags_empty) $(go_tags_empty)
go_tags_comma := ,
go-tag-list = $(subst $(go_tags_space),$(go_tags_comma),$(sort $(1) $(GO_BUILD_TAGS)))
go-tags = $(if $(call go-tag-list,$(2)), $(1) $(call go-tag-list,$(2)))

# go-pkgs: the packages of module $(1) (a repo-root-relative directory) a Go target runs, module-relative, for
# the selection $(2) (GO_TEST_PKGS or go-lint-sel, declared in the root Makefile): ./... when the selection is
# empty or names ./..., else the selected packages inside $(1), none when it names none there.
go-pkgs-norm = $(patsubst %/,%,$(patsubst ./%,%,$(1)))
go-pkgs-everything = $(if $(strip $(1)),$(filter ./... ...,$(strip $(1))),all)
go-pkgs-in = $(strip $(foreach p,$(call go-pkgs-norm,$(2)),$(if $(filter $(1),$(p)),.,$(if $(filter $(1)/%,$(p)),./$(patsubst $(1)/%,%,$(p))))))
go-pkgs = $(if $(call go-pkgs-everything,$(2)),./...,$(call go-pkgs-in,$(1),$(2)))
# go-lint-sel: lint's selection, GO_LINT_PKGS, or GO_TEST_PKGS when that is unset.
go-lint-sel = $(or $(strip $(GO_LINT_PKGS)),$(strip $(GO_TEST_PKGS)))
# go-none: a shell guard that ends a recipe line with one message when module $(1) has none of the selection $(2) ($(3) names it, $(4) what is not run).
go-none = if [ -z '$(call go-pkgs,$(1),$(2))' ]; then echo "$(1): no package selected by $(3), no $(4)"; exit 0; fi;

# go-cover-floor prints a `go test -cover` log ($(2)) and fails if any one package in it is under the floor ($(1)).
go-cover-floor = ( low=0; while IFS= read -r l; do printf '%s\n' "$$l"; \
  case $$l in *'coverage: '*'% of statements'*) p=$${l\#\#*coverage: }; p=$${p%%.*}; \
    if [ "$$p" -lt "$(1)" ]; then echo "package under the $(1)% floor (m655)"; low=1; fi ;; esac; \
  done < $(2); exit $$low )

## sdk-build: build the Go SDK and its commands
sdk-build:
	@cd $(SDK_DIR) && $(GO) build$(call go-tags,-tags) ./...
	@echo "sdk/go builds"

## sdk-test: run the Go tests, including the cross-implementation suite
sdk-test: tfwsim tfwsim-atecc608a tfwsim-auto tfwsim-app-example tfwsim-prov tfwsim-otaboot tfwsim-manifest
	@$(call go-none,$(SDK_DIR),$(GO_TEST_PKGS),GO_TEST_PKGS,go test) \
	 cd $(SDK_DIR) && TFWSIM_ALIAS_TMPL=$(TFWSIM_ALIAS_TMPL) $(GO) test -count=1$(call go-tags,-tags,tfwsim) $(call go-pkgs,$(SDK_DIR),$(GO_TEST_PKGS))

## sdk-coverage: Go SDK unit-test statement coverage, failing if it or any package is under the floor
SDK_COVERAGE_FLOOR ?= 90
sdk-coverage:
	@mkdir -p coverage
	@$(call go-none,$(SDK_DIR),$(GO_TEST_PKGS),GO_TEST_PKGS,coverage run) \
	 cd $(SDK_DIR) && { $(GO) test -count=1$(call go-tags,-tags) -coverprofile=../../coverage/sdk.out $(call go-pkgs,$(SDK_DIR),$(GO_TEST_PKGS)) \
	    > ../../coverage/sdk-packages.txt 2>&1; rc=$$?; \
	  $(call go-cover-floor,$(SDK_COVERAGE_FLOOR),../../coverage/sdk-packages.txt) && [ $$rc -eq 0 ]; } && \
	  total=$$($(GO) tool cover -func=../../coverage/sdk.out | tail -n 1 | tr -s ' \t' ' ' | cut -d' ' -f3 | tr -d '%') && \
	  echo "sdk/go: $$total% statement coverage (floor $(SDK_COVERAGE_FLOOR)%)" && \
	  if [ "$${total%.*}" -lt "$(SDK_COVERAGE_FLOOR)" ]; then \
	    echo "sdk/go coverage is below the floor"; exit 1; \
	  fi

## hw-test: run the cross-implementation suite against a real board (BOARD=, PORT=, HW_ETH=, HW_ETH_LISTEN=, HW_RESET=, HW_SPI_LOOPBACK=, HW_TFM=1 DEVICEID=<hex X||Y> APP_REFERENCE=<hex> on a TF-M board)
HW_TEST_RUN ?=
# HW_SPI_LOOPBACK=1 declares a jumper from the board's SPI MOSI to its MISO,
# nothing else on the bus: TestFirmwareSPILoopback runs instead of skipping (#569).
HW_SPI_LOOPBACK ?=
# APP_REFERENCE comes from a provisioning record, so it is data, never shell
# text: hw-test and hw-enroll hand it to their recipes as the literal value of
# TFW_HW_APP_REFERENCE in the environment ($(value) keeps make from expanding
# it), read only as "$$TFW_HW_APP_REFERENCE", and app-reference-check refuses
# anything but 64 hex digits before the board run starts. The Makefile's first
# lines pin both names to their literal text. override: a
# TFW_HW_APP_REFERENCE on the command line or from a parent make would
# otherwise win over it without a message.
hw-test hw-enroll: override export TFW_HW_APP_REFERENCE = $(APP_REFERENCE)
# app-reference-check: a recipe guard that refuses a non-empty
# TFW_HW_APP_REFERENCE other than 64 hex digits ($(1) names the target).
app-reference-check = case "$$TFW_HW_APP_REFERENCE" in *[!0-9A-Fa-f]*) \
	  echo "$(1): REFUSED. APP_REFERENCE is not hex: name the approved image's reference, 64 hex digits (docs/development/hardware-enrollment.md)" >&2; exit 1;; esac; \
	if [ -n "$$TFW_HW_APP_REFERENCE" ] && [ $${\#TFW_HW_APP_REFERENCE} -ne 64 ]; then \
	  echo "$(1): REFUSED. APP_REFERENCE is $${\#TFW_HW_APP_REFERENCE} hex digits, not 64 (32 bytes)" >&2; exit 1; fi
# DEVICEID is data the same way: TFW_HW_DEVICEID in the environment, pinned to
# its literal text in the Makefile's first lines, read only quoted.
hw-test hw-enroll: override export TFW_HW_DEVICEID = $(DEVICEID)
# deviceid-check: a recipe guard that refuses a non-empty TFW_HW_DEVICEID other
# than the 128 hex digits of X||Y. The Go readers (cmd/tfwctl's deviceID,
# xkms/e2e's parseDeviceID) take 64 bytes and add the 04 prefix themselves, so
# the 130-digit form with it is refused here too.
deviceid-check = case "$$TFW_HW_DEVICEID" in *[!0-9A-Fa-f]*) \
	  echo "$(1): REFUSED. DEVICEID is not hex: name the board's DeviceID public key, X||Y, 128 hex digits (docs/development/hardware-enrollment.md)" >&2; exit 1;; esac; \
	if [ -n "$$TFW_HW_DEVICEID" ] && [ $${\#TFW_HW_DEVICEID} -ne 128 ]; then \
	  echo "$(1): REFUSED. DEVICEID is $${\#TFW_HW_DEVICEID} hex digits, not 128 (X||Y, 64 bytes, without the 04 prefix)" >&2; exit 1; fi
# CRI_DIGEST, hw-test's alone, is data the same way: TFW_HW_CRI_DIGEST in the
# environment, and cri-digest-check refuses a non-empty one other than 64 hex
# digits.
hw-test: override export TFW_HW_CRI_DIGEST = $(CRI_DIGEST)
cri-digest-check = case "$$TFW_HW_CRI_DIGEST" in *[!0-9A-Fa-f]*) \
	  echo "$(1): REFUSED. CRI_DIGEST is not hex: name the SHA-256 of the board's CertificationRequestInfo, 64 hex digits (docs/development/testing.md)" >&2; exit 1;; esac; \
	if [ -n "$$TFW_HW_CRI_DIGEST" ] && [ $${\#TFW_HW_CRI_DIGEST} -ne 64 ]; then \
	  echo "$(1): REFUSED. CRI_DIGEST is $${\#TFW_HW_CRI_DIGEST} hex digits, not 64 (32 bytes)" >&2; exit 1; fi
HW_RESET_stm32h573i-dk ?= cmd:STM32_Programmer_CLI -c port=SWD sn=$(CM_PROBE_SERIAL) mode=HOTPLUG -rst
HW_RESET_nucleo-h563zi ?= $(HW_RESET_stm32h573i-dk)
hw-test: HW_RESET_DEFAULT := $(if $(HW_RESET)$(filter tcp:% tcp-listen:%,$(PORT)),,$(HW_RESET_$(BOARD)))
hw-test: HW_RESET := $(or $(HW_RESET),$(HW_RESET_DEFAULT))
hw-test:
	@if [ -z "$(PORT)" ]; then echo "hw-test: name the board's serial port: make hw-test BOARD=<board> PORT=<dev> [HW_ETH=<ip:port the board dials> [HW_ETH_LISTEN=<ip:port to listen on, e.g. 0.0.0.0:7020 behind a published port>]]"; exit 1; fi
	@if [ -n "$(HW_RESET_DEFAULT)" ]; then case "$(CM_PROBE_SERIAL)" in \
	    '') echo "hw-test: REFUSED. $(BOARD) resets through its probe: name it, make hw-test BOARD=$(BOARD) PORT=$(PORT) CM_PROBE_SERIAL=<serial>" >&2; exit 1;; \
	    *[!A-Za-z0-9_-]*) echo "hw-test: REFUSED. CM_PROBE_SERIAL '$(CM_PROBE_SERIAL)' is not letters, digits, - and _" >&2; exit 1;; esac; fi
	@if [ -z "$(filter tcp:% tcp-listen:%,$(PORT))" ] && [ ! -e "$(PORT)" ]; then echo "hw-test: $(PORT) does not exist -- is the board plugged in?"; exit 1; fi
	@if [ "$(HW_TFM)" = 1 ] && [ -z "$(filter $(BOARD),$(HW_TFM_BOARDS))" ]; then echo "hw-test: HW_TFM=1 is for a board with TF-M under it ($(HW_TFM_BOARDS)), not $(BOARD)" >&2; exit 1; fi
	@if [ "$(HW_TFM)" = 1 ] && [ -n "$(filter tcp:%,$(PORT))" ]; then echo "hw-test: REFUSED. HW_TFM=1 enrols the board over its serial port or a connection the board dials: PORT=<dev> or PORT=tcp-listen:<addr>, not $(PORT)" >&2; exit 1; fi
	@if [ "$(HW_TFM)" = 1 ] && [ -z "$$TFW_HW_APP_REFERENCE" ]; then echo "hw-test: HW_TFM=1 enrols the board: name its approved image's reference, APP_REFERENCE=<hex 32 bytes> (docs/development/hardware-enrollment.md)" >&2; exit 1; fi
	@if [ "$(HW_TFM)" = 1 ] && [ -z "$$TFW_HW_DEVICEID" ]; then echo "hw-test: HW_TFM=1 enrols the board: name its DeviceID key, DEVICEID=<hex X||Y>, which a TF-M board never sends (docs/development/hardware-enrollment.md)" >&2; exit 1; fi
	@$(call app-reference-check,hw-test)
	@$(call deviceid-check,hw-test)
	@$(call cri-digest-check,hw-test)
	@cd $(SDK_DIR) && TFW_HW_PORT=$(PORT) TFW_HW_BOARD=$(BOARD) TFW_HW_ESP_TARGET='$(ESP_TARGET)' TFW_HW_ETH='$(HW_ETH)' TFW_HW_ETH_LISTEN='$(HW_ETH_LISTEN)' TFW_HW_RESET='$(HW_RESET)' TFW_HW_RESET_PORT='$(RESET_PORT)' TFW_HW_SPI_LOOPBACK='$(HW_SPI_LOOPBACK)' TFW_HW_OPERATOR_KEY='$(if $(OPERATOR_KEY),$(abspath $(OPERATOR_KEY)))' TFW_HW_ROWS='$(if $(hw-test-run),,1)' $(GO) test -count=1$(call go-tags,-tags,tfwsim hwtest) -p 1$(if $(hw-test-run), -run '$(hw-test-run)') ./cmd/tfwctl
	@if [ "$(HW_TFM)" = 1 ]; then \
	   cd $(XKMS_DIR) && TFW_HW_PORT=$(PORT) TFW_HW_BOARD=$(BOARD) TFW_HW_TFM_BOARDS='$(HW_TFM_BOARDS)' \
	     TFW_HW_CONNECT_WAIT='$(CONNECT_WAIT)' \
	     $(GO) test -count=1$(call go-tags,-tags,$(XKMS_TAGS)) -run '$(HW_TFM_RUN)' -v ./e2e/; fi

# HW_TFM=1: the board runs make tfm-flash's set, so hw-test also asks the DICE partition for ATTEST, ATTEST_CERT and ATTEST_CSR over the wire and enrols it with go-xkms (xkms/e2e/tfm_wire_test.go). HW_TFM_BOARDS is the one list of the boards it runs on: the test reads it from its environment. mps2-an505 is QEMU's row of it (qemu_tfm_wire_test.sh).
HW_TFM         ?= 0
HW_TFM_BOARDS  := stm32h573i-dk mps2-an505
HW_TFM_RUN     := ^TestTFMWire$$
# The board's own row list (e2e_rows_test.go) is its soft-tier image's, with
# rows that expect a device that issues no certificate, so HW_TFM=1 selects
# the TestFirmware rows a TF-M image answers instead: the identity rows
# qemu_tfm_wire_test.sh runs, whose header says why each other row is left out
# (scripts/test_tfm_flash_mk.py holds the two lists equal). The digest rows
# check against CRI_DIGEST and run when it is given. No TestEthernet row is
# selected, HW_ETH or not: no TF-M image with an Ethernet link is built here.
HW_TFM_ROWS        := Caps|CapsNamesAttestCSROnADeviceThatOffersIt|AttestEvidenceFrame|EvidenceFrameRejectsTamperingAndOtherKeys|EvidenceAndCertificateShareOneKey|AttestCertIsDICEEvidenceBoundToTheCallersNonce|AttestCertSignatureVerifiesUnderTheDeviceIDKey|AttestCertSignatureRejectsTamperingAndOtherKeys|AttestCertDiffersWithTheNonce|AttestCSRPrintsTheSignatureAsHex|AttestCSRRefusesBWithNoCertificateMintedForIt
HW_TFM_DIGEST_ROWS := AttestCSRSignatureVerifiesOverTheKnownDigest|AttestCSRSignatureIsOverTheNonce
hw-tfm-rows = ^TestFirmware($(HW_TFM_ROWS)$(if $(CRI_DIGEST),|$(HW_TFM_DIGEST_ROWS)))$$
# hw-test-run: the SDK suite's -run pattern: HW_TEST_RUN, else HW_TFM=1's rows,
# else empty, which leaves the choice to the board's row list (TFW_HW_ROWS).
hw-test-run = $(or $(HW_TEST_RUN),$(if $(filter 1,$(HW_TFM)),$(hw-tfm-rows)))

## api-doc-check: check docs/host-sdk/api.md names every exported symbol of sdk/go, and the exported API matches sdk/go/testdata/api/
# The page check compares names only; TestAPISurface compares the signatures,
# fields, constant values and build constraints recorded in testdata/api/, so
# an incompatible change fails this target too.
# docs/xkms-adapter/api.md is held to xkms/ by name here as well; xkms's own
# TestAPISurface needs its private modules, so xkms-test runs it.
api-doc-check:
	@python3 -B scripts/api-doc-check.py $(CURDIR)
	@python3 -B scripts/api-doc-check.py $(CURDIR) docs/xkms-adapter/api.md $(XKMS_DIR)
	@python3 scripts/deps-check.py download $(SDK_DIR)
	@cd $(SDK_DIR) && out=$$($(GO) test -count=1$(call go-tags,-tags) -run '^TestAPISurface' . 2>&1) || \
	  { echo "$$out"; exit 1; }; echo "api-doc-check: the exported API of sdk/go matches testdata/api/"

## sdk-lint: gofmt and vet the Go SDK, and check its API page and listing
sdk-lint: api-doc-check
	@cd $(SDK_DIR) && out=$$($(GO) fmt ./... ) && \
	  if [ -n "$$out" ]; then echo "gofmt rewrote:"; echo "$$out"; exit 1; fi
	@cd $(SDK_DIR) && $(GO) vet$(call go-tags,-tags) ./...
	@cd $(SDK_DIR) && $(GO) vet$(call go-tags,-tags,tfwsim) ./...
	@echo "sdk/go: gofmt and vet clean"

## sdk-verify: check the module graph carries no in-house dependency
# sdk/go's `go mod verify` is go-mod-verify's (mk/stages.mk): it reads the
# network, so it runs nightly (scans.yml), not on every pull request.
# In-house is every module of the project's owner or organisation outside this
# repository, whatever its name, on either side of a replacement. A `go list`
# that fails leaves the graph unknown, so it fails the gate
# (scripts/test_sdk_verify.py).
SDK_INHOUSE := ^github\.com/(jeremyhahn|automate-the-things)/
SDK_OWN     := ^github\.com/jeremyhahn/trusted-firmware(/|$$)
sdk-verify:
	@mods=$$(cd $(SDK_DIR) && $(GO) list -m all) || \
	  { echo "sdk-verify: go list failed, so the module graph is not known"; exit 1; }; \
	if printf '%s\n' "$$mods" | tr ' ' '\n' | grep -iE '$(SDK_INHOUSE)' | grep -vE '$(SDK_OWN)'; then \
	  echo "LAYER 0 VIOLATION: sdk/go depends on an in-house module (see above)"; exit 1; \
	fi
	@echo "sdk/go: zero in-house dependencies -- Layer 0 invariant holds"

# xkms/ is a separate module from sdk/go and sits above it: it adapts the AVR device to go-xkms's backend interfaces, so it imports go-xkms (Layer 3) and the SDK (Layer 0), which sdk/go itself must never do.
XKMS_DIR            := xkms
XKMS_TAGS           ?= codec_json
XKMS_COVERAGE_FLOOR ?= 90
XKMS_SIM_DIR        ?= $(abspath build/host)

# The recorder of the pinned device frames (xkms/avr/internal/record) builds
# only with the record tag, so no go test compiles it. It drives xkms/avr, so a
# selection of any xkms package vets it. The tests build with tfwsim; the second
# vet is of the module without it, as an importer builds it.
## xkms-vet: go vet on the xkms adapter as an importer builds it, and on its frame recorder
xkms-vet:
	@$(call go-none,$(XKMS_DIR),$(GO_TEST_PKGS),GO_TEST_PKGS,go vet) \
	 cd $(XKMS_DIR) && $(GO) vet$(call go-tags,-tags,$(XKMS_TAGS) tfwsim record) ./avr/internal/record && \
	  $(GO) vet$(call go-tags,-tags,$(XKMS_TAGS)) ./... && \
	  echo "$(XKMS_DIR): vet clean"

# The vet runs last, on the build cache the tests filled: the integration
# container keeps that cache and go's work directory in one 3 GB /tmp.
## xkms-test: run the xkms adapter's tests, all but the e2e package, then xkms-vet
xkms-test: tfwsim tfwsim-atecc608a dice-psa-evidence
ifneq ($(call go-pkgs-everything,$(GO_TEST_PKGS)),)
	@cd $(XKMS_DIR) && TFWSIM_DIR=$(XKMS_SIM_DIR) $(GO) test -count=1$(call go-tags,-tags,$(XKMS_TAGS) tfwsim) \
	  $$($(GO) list$(call go-tags,-tags,$(XKMS_TAGS) tfwsim) ./... | grep -v '/e2e$$')
else
	@$(call go-none,$(XKMS_DIR),$(GO_TEST_PKGS),GO_TEST_PKGS,go test) \
	 cd $(XKMS_DIR) && list=$$($(GO) list$(call go-tags,-tags,$(XKMS_TAGS) tfwsim) $(call go-pkgs,$(XKMS_DIR),$(GO_TEST_PKGS))) || exit 1; \
	  pkgs=$$(printf '%s\n' "$$list" | grep -v '/e2e$$'); \
	  if [ -z "$$pkgs" ]; then echo "$(XKMS_DIR): GO_TEST_PKGS selects only its e2e package, no go test"; exit 0; fi; \
	  TFWSIM_DIR=$(XKMS_SIM_DIR) $(GO) test -count=1$(call go-tags,-tags,$(XKMS_TAGS) tfwsim) $$pkgs
endif
	@$(MAKE) --no-print-directory xkms-vet

## xkms-test-v1: the version-1 leg: field-link and enrolment tests on simulators built with TFWSIM_ALIAS_TMPL=v1
# TestSimulatorEnrollment, never TestHardwareEnrollment: the bench test is
# make hw-enroll's alone, so CI enrols no simulator through it (docs/SPEC.md).
# The tests run the simulators in the directory the recursive build wrote,
# asked of its host-dir with the same settings: HOST_BOARD and HOST_EXTRA_DEFS
# rename it (host-<board>, a checksum suffix), so it is never assumed.
XKMS_V1_BUILD_DIR ?= build/tmpl-v1
xkms-test-v1:
	@$(MAKE) --no-print-directory BUILD_DIR=$(XKMS_V1_BUILD_DIR) TFWSIM_ALIAS_TMPL=v1 tfwsim tfwsim-atecc608a
	@dir=$$($(MAKE) -s --no-print-directory BUILD_DIR=$(XKMS_V1_BUILD_DIR) TFWSIM_ALIAS_TMPL=v1 host-dir | tail -n 1) && \
	  [ -n "$$dir" ] || { echo "xkms-test-v1: host-dir printed nothing"; exit 1; }; \
	  case "$$dir" in /*) ;; *) dir="$(CURDIR)/$$dir" ;; esac; \
	  [ -x "$$dir/tfwsim" ] || { echo "xkms-test-v1: no tfwsim in $$dir"; exit 1; }; \
	  cd $(XKMS_DIR) && TFWSIM_ALIAS_TMPL=v1 TFWSIM_DIR="$$dir" \
	    $(GO) test -count=1$(call go-tags,-tags,$(XKMS_TAGS) tfwsim) -run '^TestFieldLink' ./avr && \
	  TFWSIM_ALIAS_TMPL=v1 TFWSIM_DIR="$$dir" \
	    $(GO) test -count=1$(call go-tags,-tags,$(XKMS_TAGS)) -run '^TestSimulatorEnrollment$$' ./e2e

## xkms-e2e-soft: enrol the no-element CRYPTO=auto image through device-attest-01 on its soft root, the default (version-2) simulators over serial and TCP (TestSimulatorEnrollment), the TF-M partition's evidence, and the operator-configuration tests of the enrolment harness
xkms-e2e-soft: tfwsim tfwsim-auto tfwsim-atecc608a dice-psa-evidence
	@cd $(XKMS_DIR) && TFWSIM_DIR=$(XKMS_SIM_DIR) $(GO) test -count=1$(call go-tags,-tags,$(XKMS_TAGS)) \
	  -run '^(TestSoftRootEnrollsThroughDeviceAttest01|TestSimulatorEnrollment|TestEnrolmentAsksForTheCertificateAloneOnEveryTransport|TestAliasCertificateRootTypeThroughDiceVerify|TestHardwareEnrollmentAdmitsASoftRootWhenAsked|TestSoftRootVerdictRefusesAHardwareRootTemplate|TestSoftRootRunAdmitsAHardwareRootWithAProvisionedDeviceID|TestListeningLineNamesTheBoundPort|TestEnrollTargetsTransportFromDevice|TestEnrollmentRefusesAMeasurementOtherThanTheApprovedReference|TestEnrollmentFromARecordCarryingTheApprovedReference|TestExternalEnrollmentNeedsNoLocalPin|TestExternalEnrollmentPinsANamedDeviceID|TestEnrollTargetWithoutAnApplicationReferenceIsAConfigurationError|TestTFMBoardEnrollsUnderTheOperatorsDeviceID|TestTFMBoardRefusedForAnotherApplicationReference|TestEndorsementRefusesABoardOfAnotherDeviceIDKey|TestAnOperatorsDeviceIDCertificateAnchorsATFMBoard|TestACertificateForAnotherDeviceIDIsRefused|TestDeviceIDOfTheSoftRootIsTheSelfSignedSubjectKey|TestDeviceIDOfATwoKeyChainIsTheIssuerKeyNotTheAliasKey|TestDeviceIDOfRefusesAChainWithoutTheIssuer|TestTFMWirePortFailsOnABoardThatListens)$$' ./e2e

## xkms-coverage: xkms adapter unit-test statement coverage, failing if it or any package is under the floor
xkms-coverage:
	@mkdir -p coverage
	@$(call go-none,$(XKMS_DIR),$(GO_TEST_PKGS),GO_TEST_PKGS,coverage run) \
	 cd $(XKMS_DIR) && list=$$($(GO) list$(call go-tags,-tags,$(XKMS_TAGS)) $(call go-pkgs,$(XKMS_DIR),$(GO_TEST_PKGS))) || exit 1; \
	  pkgs=$$(printf '%s\n' "$$list" | grep -v '/e2e$$'); \
	  if [ -z "$$pkgs" ]; then echo "$(XKMS_DIR): GO_TEST_PKGS selects only its e2e package, no coverage run"; exit 0; fi; \
	  { $(GO) test -count=1$(call go-tags,-tags,$(XKMS_TAGS)) -coverprofile=../coverage/xkms.out $$pkgs \
	    > ../coverage/xkms-packages.txt 2>&1; rc=$$?; \
	  $(call go-cover-floor,$(XKMS_COVERAGE_FLOOR),../coverage/xkms-packages.txt) && [ $$rc -eq 0 ]; } && \
	  total=$$($(GO) tool cover -func=../coverage/xkms.out | tail -n 1 | tr -s ' \t' ' ' | cut -d' ' -f3 | tr -d '%') && \
	  echo "xkms: $$total% unit-test statement coverage (floor $(XKMS_COVERAGE_FLOOR)%)" && \
	  if [ "$${total%.*}" -lt "$(XKMS_COVERAGE_FLOOR)" ]; then \
	    echo "xkms coverage is below the floor"; exit 1; \
	  fi

## hw-enroll: enroll one board through device-attest-01 and write its run record (#7)
HW_ENROLL_RECORDS ?= docs/development/enrollment-runs
# DEVICEID_CERT, read with HW_TFM=1, is a path: handed on as it is written, a
# quote, a space or a $ in it included, and read only quoted.
hw-enroll: override export TFW_HW_DEVICEID_CERT = $(value DEVICEID_CERT)
hw-enroll:
	@if [ -z "$(DEVICE)" ]; then \
	  echo "hw-enroll: set DEVICE=<serial port> or DEVICE=<listen host:port>, e.g. make hw-enroll DEVICE=/dev/ttyACM0 DEVICEID=<hex X||Y> APP_REFERENCE=<hex 32 bytes>"; \
	  echo "           or DEVICE=<port> ACME_DIRECTORY=<url> [ACME_ROOTS=<pem>] (docs/development/hardware-enrollment.md)"; \
	  echo "           a TF-M board: HW_TFM=1 DEVICEID=<hex X||Y>, and with ACME_DIRECTORY also DEVICEID_CERT=<pem>"; \
	  exit 1; \
	fi
	@$(call app-reference-check,hw-enroll)
	@$(call deviceid-check,hw-enroll)
	@if [ "$(HW_TFM)" = 1 ] && [ -z "$$TFW_HW_DEVICEID" ]; then echo "hw-enroll: REFUSED. HW_TFM=1 needs the board's DeviceID key, DEVICEID=<hex X||Y>, which a TF-M board never sends (docs/development/hardware-enrollment.md)" >&2; exit 1; fi
	@if [ "$(HW_TFM)" = 1 ] && [ -n '$(ACME_DIRECTORY)' ] && [ -z "$$TFW_HW_DEVICEID_CERT" ]; then echo "hw-enroll: REFUSED. HW_TFM=1 with ACME_DIRECTORY needs the DeviceID certificate and root the control plane's record of the board holds, DEVICEID_CERT=<pem> (docs/development/hardware-enrollment.md)" >&2; exit 1; fi
	@mkdir -p $(HW_ENROLL_RECORDS)
	@case "$$TFW_HW_DEVICEID_CERT" in ''|/*) ;; *) TFW_HW_DEVICEID_CERT="$$PWD/$$TFW_HW_DEVICEID_CERT";; esac; \
	 cd $(XKMS_DIR) && TFW_HW_DEVICE='$(DEVICE)' TFW_HW_BOOT_WAIT='$(BOOT_WAIT)' TFW_HW_CONNECT_WAIT='$(CONNECT_WAIT)' \
	  TFW_HW_ACME_DIRECTORY='$(ACME_DIRECTORY)' TFW_HW_ACME_ROOTS='$(if $(ACME_ROOTS),$(abspath $(ACME_ROOTS)))' \
	  TFW_HW_SOFT_ROOT='$(SOFT_ROOT)' TFW_HW_RECORD_DIR=$(abspath $(HW_ENROLL_RECORDS)) \
	  TFW_HW_TFM='$(filter 1,$(HW_TFM))' \
	  $(GO) test -count=1$(call go-tags,-tags,$(XKMS_TAGS)) -run '^TestHardwareEnrollment$$' -v ./e2e/

## go-tags-selftest: every Go invocation the CI stages reach carries GO_BUILD_TAGS; empty changes none
go-tags-selftest:
	@GO_TAGS_BRIDGE='BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_STORE_ROW) ETH=0 OTA_STAGE=1 CRYPTO=soft' \
	 GO_TAGS_BRIDGE_PREREQS="$$($(MAKE) --no-print-directory -s go-tags-bridge-prereqs \
	   BOARD=$(BOOT_INT_BOARD) $(BOOT_INT_STORE_ROW) ETH=0 OTA_STAGE=1 CRYPTO=soft)" \
	 TFWPROV_BIN='$(TFWPROV_BIN)' ./scripts/go-tags-selftest.sh

go-tags-bridge-prereqs:
	@echo $(BOOT_INT_DIR)/boot_harness $(BOOT_TARGET).elf $(TARGET).elf

## verify-vectors: check the C and Go wire vectors carry identical values
verify-vectors:
	@./scripts/verify-vectors.sh

.PHONY: sdk-build sdk-test sdk-coverage hw-test api-doc-check sdk-lint sdk-verify verify-vectors xkms-vet xkms-test xkms-test-v1 xkms-e2e-soft xkms-coverage hw-enroll \
        go-tags-selftest go-tags-bridge-prereqs
