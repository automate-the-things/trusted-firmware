# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Release artifacts, and the one that matters is the provenance manifest.

REL_DIR := $(BUILD_DIR)/release
# The release files' name: a version 1 image's is its board and tier, as before; a version 3
# image's names its claims version and its variant (mk/firmware.mk's FW_VARIANT), so two v3
# variants of one board and tier, or a v3 and a v1 image, never publish to one path
# (review #1645 round 7). mk/suit.mk's SUIT_OUT is the same name.
REL_NAME := $(BOARD)-$(if $(filter 1,$(ALIAS_UCCS_V3)),uccs-v3-$(FW_VARIANT),$(CRYPTO))
# Each publication names the make that made it (review #1686): REL_MAKE_ID, drawn once per
# make, is what provenance-one writes to REL_PUBLISHER under the release name's lock, and
# mk/suit.mk's signing steps sign the published .bin only while that file names their make.
# The file is kept in the image's build directory (TARGET's, where the ELF and HEX are), not
# beside the release (review #1688): a
# writer of REL_DIR alone cannot change the digest a step expects along with the .bin.
REL_MAKE_ID   := $(shell od -An -N16 -tx1 /dev/urandom | tr -d ' \n')
REL_PUBLISHER  = $(dir $(TARGET)).$(REL_NAME).publisher

## provenance: record what each image is, so a verifier has a golden measurement
provenance:
	@mkdir -p $(REL_DIR)
	@n=0; \
	for b in $(FIRMWARE_BOARDS); do \
	  for t in $$($(MAKE) -s board-tiers BOARD=$$b); do \
	    $(MAKE) --no-print-directory provenance-one BOARD=$$b CRYPTO=$$t \
	        SOURCE_COMMIT=$(SOURCE_COMMIT) || exit 1; \
	    n=$$((n+1)); \
	  done; \
	done; \
	if [ "$$n" -eq 0 ]; then \
	  echo "provenance: wrote NO manifests. An empty release record is worse"; \
	  echo "  than none -- it looks like provenance and proves nothing."; \
	  exit 1; \
	fi; \
	echo "provenance: $$n manifest(s) in $(REL_DIR)"

# SOURCE_COMMIT is required and is not allowed to default to "unknown".
SOURCE_COMMIT ?= $(shell git rev-parse HEAD 2>/dev/null || cat /etc/ci-source-commit 2>/dev/null)

# The measurement tool: the one scripts/test_fwhash.py and test_boot_measure.c pin to the same literal, so the manifest and tfw-boot cannot drift apart.
FWHASH ?= python3 -B scripts/fwhash.py

# The region tfw-boot measures, the board's TFW_APP_REGION_BASE and its length: the application starts at flash 0 on AVR, so that is the default, bounded by the part's flash.
FWHASH_BASE ?= 0
FWHASH_SIZE ?= $(FLASH_TOTAL)

## coswid-ref: the image's reference CoSWID next to it (#1555): $(TARGET).coswid, one payload file-entry per layer ("fw", and "app" for an application that names APP_EVIDENCE_REF); ALIAS_UCCS_V3=1 images only, and make firmware writes it with the image
# One tag per image, with the tag-id and software-version the firmware's evidence CoSWID carries:
# read back from the header the firmware was compiled with (ALIAS_V3_ID_H, mk/firmware.mk), so the
# Verifier finds it by tag-id and the pair cannot drift. "fw" is the measurement tfw-boot takes (the
# provenance manifest's fwhash_sha256); "app" is the application's own evidence, opaque to the
# build, so its reference is the 64 hex digits the application's app.mk names as APP_EVIDENCE_REF.
# An image with an application that names none is refused: its evidence carries two layers, and a
# reference with one would match against nothing. An image that mints version 1 or 2 (the
# default, ALIAS_UCCS_V3=0) has no reference CoSWID: its evidence carries a fixed tag-id and an
# "app" entry no reference matches, so the target refuses rather than publish one beside it.
REF_COSWID ?= python3 -B scripts/ref_coswid.py
.PHONY: coswid-ref
ifeq ($(ALIAS_UCCS_V3),1)
# Outside the image directory's lock, mk/firmware.mk's rule runs this one again under it.
ifeq ($(ALIAS_V3_OUTER),)
coswid-ref: $(TARGET).coswid
	@echo "coswid-ref: $(TARGET).coswid"
endif
# The measurement reads the HEX within FW_SLOT_SIZE, the slot size-check holds it to (review
# #1682), so a reference never describes an image the slot check refuses.
# The measurement's status is checked on its own assignment before its fields are split, as
# provenance-one does: `set -- $$(cmd) || exit 1` tests set's status, which is always 0.
# The reference's inputs (the measurement, APP_EVIDENCE_REF, the header) are checked again on
# every run, also when the file is newer than all of them: APP_EVIDENCE_REF is a variable no
# timestamp covers. ref_coswid.py rewrites the file only when its bytes change, and any refusal
# removes it, so a stale reference is never left beside an image it no longer describes.
# APP_EVIDENCE_REF reaches the generator through the environment, never a shell's quotes.
# Outside the lock, mk/firmware.mk's rule builds the file under it.
# A stale reference is removed only when it is a regular file (review #1645 round 5): a FIFO, a
# device, a directory or a symbolic link at its path is what the writer refuses, and stays as it is.
REF_COSWID_DROP = if [ -f $@ ] && [ ! -L $@ ]; then rm -f $@; fi
ifeq ($(ALIAS_V3_OUTER),)
$(TARGET).coswid: export TFW_APP_EVIDENCE_REF = $(APP_EVIDENCE_REF)
$(TARGET).coswid: $(TARGET).hex $(ALIAS_V3_ID_H) FORCE
	@$(if $(APP_NAME),if [ -z "$$TFW_APP_EVIDENCE_REF" ]; then echo "coswid-ref: $(APP_NAME) names no APP_EVIDENCE_REF in its app.mk: no reference for its app layer"; $(REF_COSWID_DROP); exit 1; fi)
	@meas=$$($(FWHASH) --base $(FWHASH_BASE) --size $(FW_SLOT_SIZE) $(TARGET).hex) || { $(REF_COSWID_DROP); exit 1; }; \
	 set -- $$meas; \
	 $(REF_COSWID) --from-header $(ALIAS_V3_ID_H) --layer "fw=$$1" \
	   $(if $(APP_NAME),--layer "app=$$TFW_APP_EVIDENCE_REF") --out $@ || { $(REF_COSWID_DROP); exit 1; }
endif
else
coswid-ref:
	@echo "coswid-ref: this image mints the version-$(if $(HSM_DEFS),2,1) claims set (ALIAS_UCCS_V3=0), whose evidence no reference CoSWID matches: build with ALIAS_UCCS_V3=1"; exit 1
endif

# Under ALIAS_UCCS_V3=1 outside the image directory's lock, mk/firmware.mk's rule runs this one
# again under it, so the HEX it measures, the ELF and HEX it hashes and the manifest it writes are
# one build's (review #1645 round 5).
# The manifest's version is the build's validated VERSION, the command line's when it names one
# (review #1645 round 7), never the VERSION file read again; under ALIAS_UCCS_V3=1 it is checked
# against the version the id header carries, which the image and its reference embed.
# The header's version is read by ref_coswid.read_id_header, the parser the reference generator
# itself uses, called from here rather than through a mode of the generator's command line
# (review #1661).
ID_HEADER_VERSION = python3 -B -c 'import sys; sys.path.insert(0, "scripts"); import ref_coswid; print(ref_coswid.read_id_header(sys.argv[1])[1])'
ifeq ($(ALIAS_V3_OUTER),)
provenance-one: export TFW_REL_VERSION = $(value VERSION)
provenance-one: export TFW_HEX_TEXT = $(FW_HEX_TEXT)
provenance-one: $(TARGET).elf $(TARGET).hex
	@# A TZ=1 build is a split image (tz-size-check's), which has no one application slot to
	@# measure: refused before anything is staged (review #1688).
	@$(if $(filter 1,$(TZ)),echo "provenance: TZ=1 builds a split secure and non-secure image that provenance-one does not measure: nothing published" >&2; exit 1,:)
	@mkdir -p $(REL_DIR)
	@if [ "$(filter 1,$(ALIAS_UCCS_V3))" = 1 ]; then \
	   hv=$$($(ID_HEADER_VERSION) $(ALIAS_V3_ID_H)) || exit 1; \
	   if [ "$$hv" != "$$TFW_REL_VERSION" ]; then \
	     echo "provenance: $(TARGET).hex carries version $$hv, not VERSION $$TFW_REL_VERSION"; exit 1; fi; \
	 fi
	@if [ -z "$(SOURCE_COMMIT)" ]; then 	  echo "provenance: SOURCE_COMMIT is empty and no .git is reachable."; 	  echo "  A manifest that cannot name its source cannot be rebuilt from, which is"; 	  echo "  the only thing it is for. Pass it: make provenance SOURCE_COMMIT=\$$(git rev-parse HEAD)"; 	  exit 1; 	fi
	@# THE MEASUREMENT, which is the field a verifier actually needs.
	@# Taken by scripts/fwhash.py over the HEX a programmer flashes: SHA-256
	@# over [FWHASH_BASE, FWHASH_BASE + image_len), a byte the HEX does not name read as erased
	@# flash (0xFF) -- exactly the span tfw_boot_measure walks, as the part
	@# reads it. This used to hash `objcopy -O binary`'s file, which fills a gap
	@# with 0x00: equal while the image had no gap, and past one a hash no
	@# device would ever attest. One measurement, one implementation: the
	@# release .bin, which `make suit-tbs` reads, is the bytes fwhash.py
	@# measured, so it hashes to fwhash_sha256 too.
	@#
	@# The HEX is written with -R .eeprom, and the CDI handoff's SRAM section
	@# is NOLOAD (mk/handoff.ld on AVR, the .handoff section of
	@# mk/arch/cortex-m/*.ld on Cortex-M), so neither carries bytes here; fwhash.py
	@# refuses a record outside [FWHASH_BASE, FWHASH_BASE + FW_SLOT_SIZE), the
	@# slot size-check holds the HEX to (less the boot trailer where tfw-boot
	@# boots the image, review #1682), and the check below holds image_len to
	@# it, because a device's measurement covers application flash only.
	@# The .bin and the manifest are written to temporary files in one directory
	@# beside their names, whose removal is set the moment it is made (review
	@# #1688), and published only after every reading succeeded (review #1661),
	@# each digest held to 64 hex digits first: a failed reading leaves the
	@# pair it found, never a new .bin beside an old manifest, nor half a
	@# manifest, nor an empty digest field.
	@# The publication takes the release name's lock (.$(REL_NAME).lock beside
	@# it, flock), so two builds of one release name publish one after the
	@# other, never interleaved. Under it the old manifest is removed first,
	@# then the .bin renamed, then the manifest: each rename is atomic, so at
	@# any instant the directory holds the old pair, a .bin with no manifest
	@# (a run that fails or is killed between the renames leaves that: no
	@# manifest names it, so nothing pairs it with another build's), or the new pair; never a .bin beside another
	@# build's manifest. Not guaranteed: a reader that does not take the lock
	@# and opens the two files across a publication can still read one from
	@# each side of it. A replaced file keeps its permission bits, a new one
	@# gets 0666 less the umask, as a replaced reference does.
	@# The image fwhash.py wrote is held to the length and digest it reported
	@# (review #1659), so a tool that prints good fields over an empty or a
	@# partial file publishes nothing. Each destination is a regular file or
	@# absent, checked under the lock before the old manifest is removed, and
	@# each rename names its destination as an exact file (mv -T, review
	@# #1659): a directory or a symbolic link at a release path fails the run,
	@# never takes the file inside it. An image of no bytes is refused before
	@# anything is written beside the release (review #1659): tfw-boot refuses
	@# one, so a manifest naming it would describe nothing a device can boot.
	@# Each source and destination is its own quoted argument to the checks
	@# and the permission step, never a pair split at a character a release
	@# path can hold (review #1659: REL_DIR=/srv/releases:nightly).
	@# Under the lock, after the pair, it names this make as the publisher
	@# (REL_PUBLISHER: REL_MAKE_ID and the .bin's SHA-256, its fwhash_sha256;
	@# review #1686): mk/suit.mk's signing steps sign the published .bin only
	@# while it names their make and the .bin's digest, never an
	@# image read again from a HEX another build may have replaced since, and
	@# nothing is copied for them. The publisher file is removed, in a command
	@# of its own that fails the run (review #1688), before the old manifest is
	@# touched, and written last, as a new file renamed over its name, so
	@# a run that fails or is killed between the renames names no publisher,
	@# and a symbolic link there is replaced, never written through.
	@# Every reading is taken from one snapshot of the ELF and the HEX (review
	@# #1659 round 14): a version 1 or 2 build holds no image lock, so another
	@# build of this image directory can replace either file between two
	@# readings. Both are copied, and the copies are read only when neither
	@# file changed while they were made and the HEX is not older than the
	@# ELF (one build's make writes the HEX after the ELF it converts). Two
	@# stable files of two builds pass both, so the copies must be the pair the
	@# HEX's own rule recorded (FW_HEX_PAIR, mk/firmware.mk): the ELF it
	@# converted, the HEX that gave and the command it ran, which is this
	@# make's (review #1682). Nothing is converted here (review #1705): the
	@# flags expand in the HEX's rule alone, and no file they write is written
	@# again. A record that does not match is removed, so the next make
	@# converts the ELF again.
	@set -e; rel=$(REL_DIR)/$(REL_NAME); \
	 t=$$(mktemp -d "$$rel.stage.XXXXXX"); trap 'rm -rf "$$t"' EXIT; \
	 tb=$$t/bin; tj=$$t/json; tp=$$t/pub; src=$$t/src; mkdir "$$src"; \
	 st() { stat -L -c '%d:%i:%s:%y:%z' -- "$$1"; }; \
	 e0=$$(st $(TARGET).elf) && h0=$$(st $(TARGET).hex) || { echo "provenance: cannot read $(TARGET).elf and $(TARGET).hex"; exit 1; }; \
	 cp -- $(TARGET).elf "$$src/$(notdir $(TARGET)).elf" && cp -- $(TARGET).hex "$$src/$(notdir $(TARGET)).hex" || { echo "provenance: cannot copy $(TARGET).elf and $(TARGET).hex"; exit 1; }; \
	 e1=$$(st $(TARGET).elf) && h1=$$(st $(TARGET).hex) || { echo "provenance: cannot read $(TARGET).elf and $(TARGET).hex"; exit 1; }; \
	 if [ "$$e0 $$h0" != "$$e1 $$h1" ] || [ $(TARGET).elf -nt $(TARGET).hex ]; then \
	   echo "provenance: $(TARGET).elf and $(TARGET).hex are not one build's image: another build of $(FW_DIR) wrote one of them; nothing published"; exit 1; fi; \
	 digest() { [[ "$$2" =~ ^[0-9a-f]{64}$$ ]] || { echo "provenance: $$1 is not a SHA-256 digest: '$$2'"; exit 1; }; }; \
	 sha_elf=$$(sha256sum "$$src/$(notdir $(TARGET)).elf") || { echo "provenance: cannot hash $(TARGET).elf"; exit 1; }; \
	 sha_hex=$$(sha256sum "$$src/$(notdir $(TARGET)).hex") || { echo "provenance: cannot hash $(TARGET).hex"; exit 1; }; \
	 sha_elf=$${sha_elf%% *}; sha_hex=$${sha_hex%% *}; \
	 digest elf_sha256 "$$sha_elf"; digest hex_sha256 "$$sha_hex"; \
	 cmd=$$(printf '%s\n' "$$TFW_HEX_TEXT" | sha256sum); \
	 pair=$$(cat -- $(FW_HEX_PAIR)) || pair=; \
	 [ "$$pair" = "$$sha_elf $$sha_hex $${cmd%% *}" ] || { rm -f -- $(FW_HEX_PAIR); \
	   echo "provenance: $(TARGET).elf and $(TARGET).hex are not one build's image: the HEX is not recorded as this make's conversion of the ELF ($(FW_HEX_PAIR)); nothing published, run make again"; exit 1; }; \
	 meas=$$($(FWHASH) --base $(FWHASH_BASE) --size $(FW_SLOT_SIZE) --write-image "$$tb" "$$src/$(notdir $(TARGET)).hex") || exit 1; \
	 set -- $$meas; fwhash=$$1; img_len=$$2; \
	 [[ "$$img_len" =~ ^[0-9]+$$ ]] || { echo "provenance: fwhash.py gave no image length: '$$meas'"; exit 1; }; \
	 [ "$$img_len" -gt 0 ] || { echo "provenance: fwhash.py measured an empty image: tfw-boot refuses one (boot/boot_image.c), so no manifest names it"; exit 1; }; \
	 if [ "$$img_len" -gt "$(FW_SLOT_SIZE)" ]; then \
	   echo "provenance: $(TARGET).hex measures $$img_len bytes,"; \
	   echo "  past this board's $(FW_SLOT_SIZE)-byte application slot -- a non-application"; \
	   echo "  section (SRAM, EEPROM) rode into the measured image. This must"; \
	   echo "  cover application flash only; it is what a verifier recomputes"; \
	   echo "  FWHash from."; \
	   exit 1; \
	 fi; \
	 digest fwhash_sha256 "$$fwhash"; \
	 got=$$(stat -c %s "$$tb") || exit 1; \
	 [ "$$got" = "$$img_len" ] || { echo "provenance: the image fwhash.py wrote is $$got bytes, not the $$img_len it reported"; exit 1; }; \
	 sha_bin=$$(sha256sum "$$tb") || { echo "provenance: cannot hash the image fwhash.py wrote"; exit 1; }; \
	 [ "$${sha_bin%% *}" = "$$fwhash" ] || { echo "provenance: the image fwhash.py wrote hashes to $${sha_bin%% *}, not the $$fwhash it reported"; exit 1; }; \
	 set -o pipefail; \
	 flash=$$($(call SIZE_FLASH_USED,"$$src/$(notdir $(TARGET)).elf")) || flash=; \
	 ram=$$($(call ARCH_RAM_USED,"$$src/$(notdir $(TARGET)).elf")) || ram=; \
	 case "$$flash:$$ram" in [0-9]*:[0-9]*) ;; *) echo "provenance: cannot measure $(TARGET).elf"; exit 1;; esac; \
	 case "$$flash$$ram" in *[!0-9]*) echo "provenance: cannot measure $(TARGET).elf"; exit 1;; esac; \
	 tc=$$($(ARCH_CC) -dumpversion) && [ -n "$$tc" ] || { echo "provenance: $(ARCH_CC) -dumpversion failed"; exit 1; }; \
	 printf '{\n' > "$$tj"; \
	 printf '  "board": "%s",\n'            "$(BOARD)"   >> "$$tj"; \
	 printf '  "arch": "%s",\n'             "$(ARCH)"    >> "$$tj"; \
	 printf '  "crypto_tier": "%s",\n'      "$(CRYPTO)"  >> "$$tj"; \
	 printf '  "mcu": "%s",\n'              "$(MCU)"     >> "$$tj"; \
	 printf '  "f_cpu_hz": %s,\n'           "$(F_CPU)"   >> "$$tj"; \
	 printf '  "version": "%s",\n'          "$$TFW_REL_VERSION" >> "$$tj"; \
	 printf '  "source_commit": "%s",\n'    "$(SOURCE_COMMIT)" >> "$$tj"; \
	 printf '  "compiler": "%s",\n'         "$(ARCH_CC)" >> "$$tj"; \
	 printf '  "toolchain": "%s",\n'        "$$tc" >> "$$tj"; \
	 printf '  "flash_bytes": %s,\n'        "$$flash"    >> "$$tj"; \
	 printf '  "ram_bytes": %s,\n'          "$$ram"      >> "$$tj"; \
	 printf '  "elf_sha256": "%s",\n'       "$$sha_elf"  >> "$$tj"; \
	 printf '  "hex_sha256": "%s",\n'       "$$sha_hex"  >> "$$tj"; \
	 printf '  "reproducible": true,\n'                  >> "$$tj"; \
	 printf '  "image_len": %s,\n'         "$$img_len"  >> "$$tj"; \
	 printf '  "fwhash_sha256": "%s",\n'   "$$fwhash"   >> "$$tj"; \
	 printf '  "note": "fwhash_sha256 is the measurement tfw-boot takes: SHA-256 over [base, base + image_len) of the application flash image, base the first address of the application region ($(FWHASH_BASE) on this board), a gap in the hex read as 0xFF as the erased flash reads -- the value a device attests and a verifier compares, and the value a signing tool writes into the image trailer. elf_sha256 and hex_sha256 identify the ARTEFACT and are different numbers; comparing one of those against device evidence would report a good device as tampered with."\n' >> "$$tj"; \
	 printf '}\n'                                        >> "$$tj"; \
	 exec 9>>"$(REL_DIR)/.$(REL_NAME).lock"; \
	 python3 -B -c 'import fcntl; fcntl.flock(9, fcntl.LOCK_EX)'; \
	 m=$$(printf '%o' $$(( 0666 & ~0$$(umask) ))); \
	 regular() { if [ -L "$$1" ] || { [ -e "$$1" ] && [ ! -f "$$1" ]; }; then \
	   echo "provenance: $$1 is not a regular file: nothing published"; exit 1; fi; }; \
	 keepmode() { if [ -e "$$2" ]; then chmod --reference="$$2" "$$1"; else chmod "$$m" "$$1"; fi; }; \
	 regular "$$rel.bin"; regular "$$rel.json"; \
	 keepmode "$$tb" "$$rel.bin"; keepmode "$$tj" "$$rel.json"; \
	 [ -n '$(REL_MAKE_ID)' ] || { echo "provenance: this make drew no REL_MAKE_ID: nothing published"; exit 1; }; \
	 rm -f -- "$(REL_PUBLISHER)" || { echo "provenance: cannot remove $(REL_PUBLISHER): nothing published"; exit 1; }; \
	 rm -f -- "$$rel.json"; mv -fT "$$tb" "$$rel.bin"; mv -fT "$$tj" "$$rel.json"; \
	 printf '%s %s\n' '$(REL_MAKE_ID)' "$$fwhash" > "$$tp"; mv -fT "$$tp" "$(REL_PUBLISHER)"
	@echo "  $(REL_DIR)/$(REL_NAME).json"
endif

## sbom: what this image is built from, by content hash
sbom:
	@mkdir -p $(REL_DIR)
	@printf '{\n  "format": "trusted-firmware/sbom/v1",\n' > $(REL_DIR)/sbom.json
	@printf '  "version": "%s",\n' "$$(cat VERSION)" >> $(REL_DIR)/sbom.json
	@printf '  "toolchain": { "arch": "%s", "compiler": "%s", "version": "%s", "libc": "%s" },\n' \
	   "$(ARCH)" "$(ARCH_CC)" "$$($(ARCH_CC) -dumpversion)" "$(ARCH_LIBC)" >> $(REL_DIR)/sbom.json
	@printf '  "vendored": [\n' >> $(REL_DIR)/sbom.json
	@grep -oE '^    [0-9a-f]{64}  [A-Za-z0-9_.-]+$$' test/third_party/MANIFEST.md \
	   | sed 's/^    //' \
	   | awk '{printf "    { \"file\": \"%s\", \"sha256\": \"%s\" }%s\n", $$2, $$1, (NR==n?"":",")}' n=$$(grep -cE '^    [0-9a-f]{64}  ' test/third_party/MANIFEST.md) \
	   >> $(REL_DIR)/sbom.json
	@printf '  ]\n}\n' >> $(REL_DIR)/sbom.json
	@echo "sbom: $(REL_DIR)/sbom.json"

## release-assets: every file of a GitHub release and its SHA256SUMS, in RELEASE_DIR; VERSION=<v> names the release (docs/development/releasing.md)
# What .github/workflows/release-on-push.yml publishes, made without the forge. The rows are
# provenance's own, in a REL_DIR of their own that is emptied first, so RELEASE_DIR may be
# $(REL_DIR): an output directory that holds a file this target did not write is refused.
# Each image is its row's default one: a switch that changes the image
# (FW_ROW_FLAGS), given on the command line or in the environment, is refused, PROVISION=1 first
# of all. scripts/release_assets.py holds each image to its manifest, and refuses a provisioning
# image and a file it does not expect.
# The host tools have no version of their own and are built with no VCS stamp, so the version is
# in their file names; `go version -m` reads their dependencies.
RELEASE_DIR       ?= $(BUILD_DIR)/release-assets
RELEASE_TOOLS_DIR := $(BUILD_DIR)/release-tools
RELEASE_PROV_DIR  := $(BUILD_DIR)/release-provenance
# Where both tools compile without cgo.
RELEASE_PLATFORMS := linux/amd64 linux/arm64 darwin/arm64 windows/amd64
release-assets:
	@$(if $(filter VERSION=%,$(MAKEOVERRIDES)),:,echo "release-assets: name the release: make release-assets VERSION=<v>" >&2; exit 1)
	@$(if $(FW_ROW_SUFFIX),echo "release-assets: a release holds each board's default images: set none of $(FW_ROW_FLAGS)" >&2; exit 1,:)
	@python3 -B scripts/release_assets.py version '$(VERSION)'
	@python3 -B scripts/release_assets.py output '$(RELEASE_DIR)'
	@set -e; prov='$(abspath $(RELEASE_PROV_DIR))'; rm -rf -- "$${prov:?}"
	@$(MAKE) --no-print-directory provenance REL_DIR='$(RELEASE_PROV_DIR)' SOURCE_COMMIT='$(SOURCE_COMMIT)'
	@set -e; tools='$(abspath $(RELEASE_TOOLS_DIR))'; rm -rf -- "$${tools:?}"; mkdir -p "$$tools"; \
	 for p in $(RELEASE_PLATFORMS); do \
	   os=$${p%/*}; arch=$${p#*/}; ext=; [ "$$os" != windows ] || ext=.exe; \
	   for c in tfwctl tfwprov; do \
	     (cd $(SDK_DIR) && GOWORK=off CGO_ENABLED=0 GOOS=$$os GOARCH=$$arch $(GO) build -trimpath \
	        -buildvcs=false -o "$$tools/$$c-$(VERSION)-$$os-$$arch$$ext" ./cmd/$$c); \
	   done; \
	 done
	@set -e; rows=; \
	 for b in $(FIRMWARE_BOARDS); do \
	   tiers=$$($(MAKE) -s board-tiers BOARD=$$b); \
	   [ -n "$$tiers" ] || { echo "release-assets: $$b names no tier" >&2; exit 1; }; \
	   for t in $$tiers; do \
	     dir=$$($(MAKE) -s firmware-dir BOARD=$$b CRYPTO=$$t); rows="$$rows $$b:$$t=$$dir"; \
	   done; \
	 done; \
	 python3 -B scripts/release_assets.py assemble --rel-dir $(RELEASE_PROV_DIR) \
	   --tools-dir $(RELEASE_TOOLS_DIR) --out '$(RELEASE_DIR)' --version '$(VERSION)' \
	   --commit '$(SOURCE_COMMIT)' --license LICENSE --platforms '$(RELEASE_PLATFORMS)' $$rows

.PHONY: provenance provenance-one sbom release-assets
