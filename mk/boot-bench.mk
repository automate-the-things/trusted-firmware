# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The soft-rooted bench Mega's signing key.
BENCH_KEY ?= $(HOME)/.config/trusted-firmware/bench-p256.pem
# Its public half, a PEM PUBLIC KEY, for a host that has no BENCH_KEY: boot-provision-uds refuses to release a part that trusts it.
BENCH_PUBKEY ?=

BENCH_KEY_GOALS := $(filter bench-key boot-bench bench-sign boot-flash-uds boot-provision-uds,$(MAKECMDGOALS))
ifneq ($(BENCH_KEY_GOALS),)
ifneq ($(words $(BENCH_KEY)),1)
$(error $(firstword $(BENCH_KEY_GOALS)): REFUSED. BENCH_KEY="$(BENCH_KEY)" is not one path without spaces)
endif
BENCH_KEY_REAL := $(shell realpath -m -- $(call BOOT_SHQ,$(BENCH_KEY)))
BENCH_TREE     := $(shell realpath -- $(call BOOT_SHQ,$(CURDIR)))
ifneq ($(filter $(BENCH_TREE) $(BENCH_TREE)/%,$(BENCH_KEY_REAL)),)
$(error $(firstword $(BENCH_KEY_GOALS)): REFUSED. BENCH_KEY=$(BENCH_KEY) is inside the repository tree ($(BENCH_TREE)); the bench key is kept outside it, under $$HOME by default)
endif
# Both names are data: a recipe reads them from its environment, never as part of its own text or of a rule.
export BENCH_KEY
export BENCH_PUBKEY
endif

# The goals that read the key need it made already: make bench-key, never a side effect of a build.
BENCH_KEY_THERE = \
  if [ ! -e "$$BENCH_KEY" ]; then \
    echo "$(firstword $(BENCH_KEY_GOALS) $@): there is no bench key at $$BENCH_KEY." >&2; \
    echo "  make bench-key creates one (development only); nothing else does." >&2; \
    exit 1; \
  fi

## bench-key: create the development-only bench P-256 signing key at BENCH_KEY, outside the tree
bench-key:
	@if [ -e "$$BENCH_KEY" ]; then \
	   mode=$$(stat -c %a "$$BENCH_KEY"); \
	   if [ "$$mode" != 600 ] && [ "$$mode" != 400 ]; then \
	     echo "bench-key: REFUSED. $$BENCH_KEY is mode $$mode; a private key is mode 600" >&2; exit 1; \
	   fi; \
	   echo "bench-key: $$BENCH_KEY is there already, mode $$mode; kept"; exit 0; \
	 fi; \
	 umask 077; new="$${BENCH_KEY:?}.new"; \
	 mkdir -p "$$(dirname "$$BENCH_KEY")" && \
	 openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -out "$$new" 2>/dev/null && \
	 chmod 600 "$$new" && mv "$$new" "$$BENCH_KEY" || \
	   { rm -f "$$new"; echo "bench-key: FAILED creating $$BENCH_KEY" >&2; exit 1; }; \
	 pub=$$(openssl pkey -in "$$BENCH_KEY" -pubout -outform DER | sha256sum | cut -d' ' -f1); \
	 echo "bench-key: wrote $$BENCH_KEY, mode 600, development only"; \
	 echo "  public key (DER) SHA-256 $$pub"

# A P-256 SubjectPublicKeyInfo in DER is these 27 bytes, the last the uncompressed point's 0x04, then X || Y: the 64 bytes tfw_boot_p256_key holds.
BENCH_SPKI_P256 := 3059301306072a8648ce3d020106082a8648ce3d03010703420004

# $(call P256_PUB,<openssl pkey input>,<refusal>,<out>): that key's public half, X || Y, to <out>; <refusal> is what is said of a key that is not P-256. The recipe sets pipefail.
P256_PUB = \
  der=$$(openssl pkey $(1) -pubout -outform DER | od -An -v -tx1 | tr -d ' \n'); \
  case "$$der" in $(BENCH_SPKI_P256)*) ;; *) echo "$@: $(2)" >&2; exit 1;; esac; \
  if [ $${\#der} -ne 182 ]; then echo "$@: $(2): its public half is not 91 bytes of DER" >&2; exit 1; fi; \
  if ! printf '%s' "$${der\#$(BENCH_SPKI_P256)}" | tr a-f A-F | basenc --base16 -d > $(3) || \
     [ "$$(stat -c %s $(3))" != 64 ]; then \
    echo "$@: could not write a public key's 64 bytes to" $(3) >&2; exit 1; \
  fi

# $(call BENCH_KEY_PUB,<out>): the bench key's public half, X || Y, to <out>.
BENCH_KEY_PUB = $(call P256_PUB,-in "$$BENCH_KEY",$$BENCH_KEY is not a P-256 key,$(1))

# $(call BOOT_SLOT_PATCH,<elf>,<symbol>,<bytes>,<out elf>): <elf> with the bytes of the file <bytes> in place of the flash slot <symbol>, written to <out elf>; <elf> is not touched.
BOOT_SLOT_PATCH = \
  set -- $$($(ARCH_NM) -S "$(1)" | awk '$$4 == "$(2)" { print $$1, $$2 }'); \
  if [ $$\# -ne 2 ]; then echo "$@: $(1) has no $(2) slot" >&2; exit 1; fi; \
  at=$$(( 0x$$1 )); len=$$(( 0x$$2 )); \
  if [ $$len -ne $$(stat -c %s "$(3)") ]; then echo "$@: $(2) is $$len bytes and $(3) is not" >&2; exit 1; fi; \
  set -- $$($(ARCH_SIZE) -A -d "$(1)" | awk -v at=$$at '$$3 ~ /^[0-9]+$$/ && $$3 <= at && at < $$3 + $$2 { print $$1, $$3 }'); \
  if [ $$\# -ne 2 ]; then echo "$@: no section of $(1) holds $(2)" >&2; exit 1; fi; \
  sec=$$1; off=$$(( at - $$2 )); \
  $(ARCH_OBJCOPY) -O binary --only-section=$$sec "$(1)" "$(4).sec" || { rm -f "$(4).sec"; exit 1; }; \
  if [ $$(( off + len )) -gt $$(stat -c %s "$(4).sec") ] || \
     [ "$$(dd if="$(4).sec" bs=1 skip=$$off count=$$len 2>/dev/null | tr -d '\377' | wc -c)" != 0 ]; then \
    rm -f "$(4).sec"; echo "$@: $(2) in $(1) is not the erased placeholder; nothing patched" >&2; exit 1; \
  fi; \
  dd if="$(3)" of="$(4).sec" bs=1 seek=$$off conv=notrunc 2>/dev/null && \
    $(ARCH_OBJCOPY) --update-section "$$sec=$(4).sec" "$(1)" "$(4)"; \
  rc=$$?; rm -f "$(4).sec"; if [ $$rc -ne 0 ]; then rm -f "$(4)"; exit 1; fi

# The bench image is the soft tier's, P-256 in software: the only row with a key slot in flash to put a public half in.
BOOT_BENCH := $(BOOT_TARGET)-bench
BOOT_BENCH_GOAL := $(firstword $(filter boot-bench boot-flash-uds,$(MAKECMDGOALS)))
ifneq ($(BOOT_BENCH_GOAL),)
ifneq ($(BOOT_TIER):$(BOOT_SIG),soft:p256-soft)
$(error $(BOOT_BENCH_GOAL): BOOT_TIER=$(BOOT_TIER) BOOT_SIG=$(BOOT_SIG) has no key slot in flash; the bench key goes in the soft tier's, BOOT_TIER=soft BOOT_SIG=p256-soft)
endif
endif

# Made on every run: the key is no prerequisite, since make reads a ; or a : in a prerequisite's name as its own.
.PHONY: bench-image
$(BOOT_BENCH).elf: $(BOOT_TARGET).elf bench-image
	@$(BENCH_KEY_THERE); set -o pipefail; trap 'rm -f $@.pub' EXIT; \
	 $(call BENCH_KEY_PUB,$@.pub); \
	 $(call BOOT_SLOT_PATCH,$<,tfw_boot_p256_key,$@.pub,$@)

# The recipe of mk/boot.mk's $(BOOT_TARGET).hex.
$(BOOT_BENCH).hex: $(BOOT_BENCH).elf
	@$(ARCH_OBJCOPY) -O ihex -R .eeprom $< $@

## boot-bench: tfw-boot with the bench key's public half in its key slot (soft tier, development only)
boot-bench: $(BOOT_BENCH).hex
	@echo "built $<: the bench key's public half in tfw_boot_p256_key, development only"

# $(call BENCH_ES256,<in>,<out>): the bench key's signature over the file <in>, r || s, to <out>.
BENCH_ES256 = \
  set -o pipefail; \
  openssl dgst -sha256 -sign "$$BENCH_KEY" -out "$(2).der" "$(1)" || exit 1; \
  set -- $$(openssl asn1parse -inform DER -in "$(2).der" | awk -F: '/ INTEGER / { print $$NF }'); \
  rm -f "$(2).der"; \
  if [ $$\# -ne 2 ]; then echo "bench-sign: openssl's signature is not two INTEGERs" >&2; exit 1; fi; \
  rs=""; \
  for v in "$$1" "$$2"; do \
    v=$${v\#"$${v%%[!0]*}"}; \
    if [ $${\#v} -gt 64 ]; then echo "bench-sign: an INTEGER of the signature is over 32 bytes" >&2; exit 1; fi; \
    rs="$$rs$$(printf '%64s' "$$v" | tr ' ' 0)"; \
  done; \
  printf '%s' "$$rs" | basenc --base16 -d > "$(2)" || exit 1; \
  echo "  $(2)"

## bench-sign: sign what suit-tbs and image-tbs wrote, for suit-envelope and image-seal (development only)
# Each file that is there: the manifest's .suit-tbs and the trailer's .tbs with the bench key. A hybrid board's .suit-tbs-pq, the manifest's bytes for the second signature, is signed by scripts/dev_hsslms.py, under its own published seed and never BENCH_KEY.
bench-sign:
	@$(BENCH_KEY_THERE); \
	 if [ ! -f $(SUIT_OUT).tbs ] && [ ! -f $(SUIT_OUT).suit-tbs ] && [ ! -f $(SUIT_OUT).suit-tbs-pq ]; then \
	   echo "bench-sign: there is no $(SUIT_OUT).tbs, .suit-tbs or .suit-tbs-pq to sign: make image-tbs first, or make suit-tbs for a manifest" >&2; exit 1; \
	 fi
	@pq=; if [ -f $(SUIT_OUT).suit-tbs-pq ]; then \
	   python3 -B scripts/dev_hsslms.py sign $(SUIT_OUT).suit-tbs-pq $(SUIT_OUT).suit-sig-pq || exit 1; \
	   echo "  $(SUIT_OUT).suit-sig-pq (HSS/LMS over the manifest, development only)"; \
	   pq=" SUIT_SIG_PQ=$(SUIT_OUT).suit-sig-pq"; \
	 fi; \
	 if [ -f $(SUIT_OUT).suit-tbs ]; then \
	   $(call BENCH_ES256,$(SUIT_OUT).suit-tbs,$(SUIT_OUT).suit-sig); \
	   echo "  then: make suit-envelope BOARD=$(BOARD) CRYPTO=$(CRYPTO) SUIT_SIG=$(SUIT_OUT).suit-sig$$pq"; \
	 fi
	@if [ -f $(SUIT_OUT).tbs ]; then \
	   $(call BENCH_ES256,$(SUIT_OUT).tbs,$(SUIT_OUT).sig); \
	   echo "  then: make image-seal BOARD=$(BOARD) CRYPTO=$(CRYPTO) IMAGE_SIG=$(SUIT_OUT).sig"; \
	 fi

# The soft tier's UDS (boot/tier/cdi_soft.c's uds_slot): one per image, placed at provisioning.
BOOT_UDS_RECORD := $(BOOT_DIR_OUT)/uds-flashed.sha256

# A private directory, $$tmp, gone when the recipe's shell ends, unless it is killed outright. So it is in memory where the host has a writable tmpfs at /dev/shm and TMPDIR names no other place: a killed run then leaves no UDS on a disk.
# $$hexdir is the name the flash step is given for it: its own, or a link to it beside the boot image where TMPDIR holds a character a recipe would read as syntax, a space for one.
BOOT_UDS_TMP = \
  dir=/tmp; if [ "$$(stat -f -c %T /dev/shm 2> /dev/null)" = tmpfs ] && [ -w /dev/shm ]; then dir=/dev/shm; fi; \
  tmp=$$(mktemp -d "$${TMPDIR:-$$dir}/tfw-uds.XXXXXX") || exit 1; hexdir=$$tmp; \
  trap 'rm -rf "$${tmp:?}"; [ ! -L "$$hexdir" ] || rm -f "$${hexdir:?}"' EXIT; trap 'exit 1' INT TERM HUP; \
  case "$$tmp" in *[!a-zA-Z0-9/._+@-]*) \
    hexdir=$(abspath $(BOOT_DIR_OUT))/$${tmp\#\#*/}; ln -s "$$(realpath "$$tmp")" "$$hexdir" || exit 1;; esac

# avrdude names the bytes that differ when its verification fails, and in uds_slot those are the UDS: a filter for its lines that takes the byte values out and leaves the address.
BOOT_UDS_HIDE = sed -u -E '/!=/s/\b0x[0-9a-fA-F]{1,2}\b/0x??/g'

# The ELF $$uds_elf, which is $$uds_what, flashed with 32 fresh random bytes in its uds_slot. Runs after BOOT_UDS_TMP and under pipefail, which carries the flash step's status past the filters; the bytes are only ever in files under $$tmp. Leaves the image's SHA-256 in $$sum.
# The flash step is boot-flash's own recipe, with every check it makes; the image it writes is ARCH_FLASH_IMAGE, which mk/boot.mk sets to the patched HEX for the two goals that flash a UDS.
# This text takes no $$(call) argument and rebinds none of make's own variables, $$< or $$@, so ARCH_ISP expands in it to what it is in the rest of the recipe: the lock check, the chip erase and the last read of a run name one avrdude, part, programmer and port, whatever an app.mk reads ISP_PORT from.
BOOT_UDS_FLASH = \
  (umask 077; head -c 32 /dev/urandom > "$$tmp/uds") && [ "$$(stat -c %s "$$tmp/uds")" = 32 ] || \
    { echo "$@: could not read 32 bytes from /dev/urandom; nothing was flashed" >&2; exit 1; }; \
  $(call BOOT_SLOT_PATCH,$$uds_elf,uds_slot,$$tmp/uds,$$tmp/tfw-boot.elf); \
  rm -f "$${tmp:?}/uds"; \
  $(ARCH_OBJCOPY) -O ihex -R .eeprom "$$tmp/tfw-boot.elf" "$$tmp/tfw-boot.hex" || exit 1; \
  sum=$$(sha256sum "$$tmp/tfw-boot.hex" | cut -d' ' -f1); \
  echo "$@: $$uds_what with a fresh UDS, image SHA-256 $$sum; the UDS is not kept"; \
  if ! { { ( $(ARCH_BOOT_FLASH) ) 2>&1 >&9 9>&- | \
           $(BOOT_UDS_HIDE) >&2; } 9>&1 | $(BOOT_UDS_HIDE); }; then \
    echo "$@: FAILED. The image and its UDS are deleted, nothing kept. A make $@" >&2; \
    echo "  command above needs the other variables of this run too" >&2; \
    exit 1; \
  fi

## boot-flash-uds: flash the bench tfw-boot over ISP with a fresh UDS that is never kept (soft tier, development only)
boot-flash-uds: $(BOOT_BENCH).elf
	@$(BOOT_UDS_GATE)set -o pipefail; $(BOOT_UDS_TMP); \
	 uds_elf=$<; uds_what="the bench tfw-boot"; $(BOOT_UDS_FLASH); \
	 echo "$$(date -u +%Y-%m-%dT%H:%M:%SZ) $$sum $(BOARD) tfw-boot-bench, UDS not kept" >> $(BOOT_UDS_RECORD); \
	 echo "$@: flashed; image SHA-256 $$sum, added to $(BOOT_UDS_RECORD)"

.PHONY: bench-key boot-bench bench-sign boot-flash-uds
