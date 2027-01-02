# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# OP-TEE on QEMU virt, the secure world go-enclave's arm-trustzone backend runs against.

# The pin: one OP-TEE release tag, its manifest commit recorded so a tag moved upstream is refused.
OPTEE_RELEASE         := 4.11.0
OPTEE_MANIFEST_URL    := https://github.com/OP-TEE/manifest.git
OPTEE_MANIFEST_COMMIT := b95d496b47c6548e3e196adad75e78bde115a18c
OPTEE_MANIFEST_FILE   := qemu_v8.xml

# The GlobalPlatform TEE Internal Core API version that release's optee_os declares (TEE_CORE_API_{MAJOR,MINOR,MAINTENANCE}_VERSION in lib/libutee/include/tee_api_defines.h).
OPTEE_GP_CORE_API := 1.3.1

# Google's repo, the tool a manifest is written for, pinned the same way: a tag, and the commit it must resolve to.
OPTEE_REPO_URL    := https://gerrit.googlesource.com/git-repo
OPTEE_REPO_TAG    := v2.70
OPTEE_REPO_COMMIT := 46e9866ca0f161604bd45a0c3b7c7887c9415dcb

# The cache: sources, toolchains and the build live outside the checkout, one directory per pin, and survive `make clean`.
OPTEE_CACHE ?= $(HOME)/.cache/trusted-firmware/optee
OPTEE_ROOT     = $(OPTEE_CACHE)/$(OPTEE_RELEASE)
OPTEE_REPO_DIR = $(OPTEE_CACHE)/git-repo-$(OPTEE_REPO_TAG)
OPTEE_SYNCED   = $(OPTEE_ROOT)/.tfw-synced
OPTEE_TOOLS    = $(OPTEE_ROOT)/.tfw-toolchains
# Named for the vault TA (#1389): a cache built before it existed has only .tfw-built or .tfw-built-ta, and rebuilds.
OPTEE_BUILT    = $(OPTEE_ROOT)/.tfw-built-vault

# The TAs and tfw-ta-check, built from optee/into the cache and put in the guest's root filesystem by a second Buildroot overlay: the TAs where tee-supplicant loads TAs from, the check on PATH.
OPTEE_TA_UUID := 23751b49-3a76-4e49-b63c-e5853742fa1f
# The vault TA (optee/vault, #1389), its UUID that of optee/ta/include/tfw_vault_ta.h, and its heap in bytes (TA_DATA_SIZE), the room its items share. tfw-ta-check is built with the same heap and checks the TA against it.
OPTEE_VAULT_UUID := 5d6a0cd6-896f-4bf2-853c-320dfd1fd741
OPTEE_VAULT_DATA_SIZE ?= 65536
OPTEE_TFW      = $(OPTEE_ROOT)/tfw
OPTEE_OVERLAY  = $(OPTEE_TFW)/overlay
# Buildroot's staging tree: the guest's C library and the libteec it staged.
OPTEE_STAGING  = $(OPTEE_ROOT)/out-br/staging

# The job count follows memory as well as CPUs: a cold cache builds Buildroot and the kernel, and the compiler is killed at the memory limit.
# Buildroot gets the same count through BR2_JLEVEL on both `all` passes, because its default is CPUs + 1.
OPTEE_JOB_MEM_KIB ?= 2097152
OPTEE_CGROUP_MEM  ?= /sys/fs/cgroup/memory.max
OPTEE_MEMINFO     ?= /proc/meminfo
OPTEE_JOBS ?= $(shell c=$$(nproc 2>/dev/null || echo 1); \
                b=$$(cat '$(OPTEE_CGROUP_MEM)' 2>/dev/null); case "$$b" in (''|*[!0-9]*) b= ;; esac; \
                a=$$(awk '$$1 == "MemAvailable:" { print $$2 }' '$(OPTEE_MEMINFO)' 2>/dev/null); \
                awk -v c="$$c" -v b="$$b" -v a="$$a" -v per='$(OPTEE_JOB_MEM_KIB)' 'BEGIN { \
                  j = c + 0; kib = (b != "") ? b / 1024 : a; \
                  if (kib != "") { n = int(kib / per); if (n < j) j = n } \
                  if (j < 1) j = 1; print j }')

# The guest mounts OPTEE_SHARE (virtio-9p, tag host) at this path from its fstab, and OPTEE_GUEST_CMD runs there.
OPTEE_SHARE     ?=
OPTEE_GUEST_CMD ?=
override OPTEE_SHARE     := $(value OPTEE_SHARE)
override OPTEE_GUEST_CMD := $(value OPTEE_GUEST_CMD)
OPTEE_MOUNT     := /mnt/host
export OPTEE_SHARE OPTEE_GUEST_CMD

# The pinned build repository's own options, nothing patched:
OPTEE_BUILD_FLAGS = RUST_ENABLE=n QEMU_VIRTFS_ENABLE=y QEMU_VIRTFS_AUTOMOUNT=y \
                    QEMU_VIRTFS_MOUNTPOINT=$(OPTEE_MOUNT) \
                    'BR2_ROOTFS_OVERLAY=$(OPTEE_ROOT)/build/br-ext/board/qemu/overlay $(OPTEE_OVERLAY)'

# Upstream's make runs with none of this make's flags or command-line variables: --no-builtin-rules, or a BOARD or ARCH given here, is not its.
OPTEE_MAKE = env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL -u MAKEOVERRIDES \
             make --no-print-directory -C $(OPTEE_ROOT)/build $(OPTEE_BUILD_FLAGS)

# Host packages: what the pinned build needs from the host, as `command:Debian package`.
OPTEE_HOST_CMDS := git:git curl:curl python3:python3 make:make gcc:build-essential \
                   g++:build-essential patch:patch perl:perl /usr/bin/file:file bzip2:bzip2 \
                   xz:xz-utils unzip:unzip rsync:rsync wget:wget cpio:cpio bc:bc \
                   bison:bison flex:flex dtc:device-tree-compiler ninja:ninja-build \
                   pkg-config:pkg-config
OPTEE_HOST_LIBS := glib-2.0:libglib2.0-dev pixman-1:libpixman-1-dev slirp:libslirp-dev \
                   gnutls:libgnutls28-dev openssl:libssl-dev
OPTEE_HOST_PY   := cryptography:python3-cryptography elftools:python3-pyelftools
# And QEMU's configure, which makes a venv with pip: ensurepip. pip and setuptools in its place do not do (its mkvenv asks for ensurepip regardless).

# Refuses a cache inside the checkout, before anything is fetched or made.
define optee-cache-check
	@case "$(abspath $(OPTEE_CACHE))/" in "$(CURDIR)/"*) \
	   echo "$@: OPTEE_CACHE=$(OPTEE_CACHE) is inside the checkout: set it outside $(CURDIR)"; \
	   exit 1;; esac
endef

## optee-pin: print the pinned OP-TEE release tag (`make -s optee-pin`)
optee-pin:
	@echo $(OPTEE_RELEASE)

## optee-stack-key: print the built stack's cache key (`make -s optee-stack-key`): the release and a hash of every pin and flag the stack build reads
# CI caches OPTEE_CACHE after optee-tools and optee-qemu under this key, so a
# change to any pin or flag misses and builds the stack again. The TAs and
# tfw-ta-check are not in it: optee-qemu rebuilds them from the tree on every
# run over a restored stack. The flags are hashed as written, not expanded, so
# the key does not depend on where OPTEE_CACHE is.
OPTEE_STACK_INPUTS = $(OPTEE_RELEASE) $(OPTEE_MANIFEST_URL) $(OPTEE_MANIFEST_COMMIT) $(OPTEE_MANIFEST_FILE) \
                     $(OPTEE_GP_CORE_API) $(OPTEE_REPO_URL) $(OPTEE_REPO_TAG) $(OPTEE_REPO_COMMIT) \
                     $(subst ',,$(value OPTEE_BUILD_FLAGS)) OPTEE_MOUNT=$(OPTEE_MOUNT) $(OPTEE_STACK_FORMAT)
# Bumped when what a built stack records changes, so a cache of the older form misses: 2, OPTEE_BUILT holds the stack key (#1594);
# 3, OPTEE_SYNCED holds it too, and the key holds the guest's mount point.
OPTEE_STACK_FORMAT := stack-format-3
OPTEE_STACK_KEY = $(OPTEE_RELEASE)-$(shell printf '%s' '$(OPTEE_STACK_INPUTS)' | sha256sum | cut -c1-12)
optee-stack-key:
	@echo '$(OPTEE_STACK_KEY)'

## optee-tools: check the host packages OP-TEE's build needs, fetch the pinned release and its toolchains into OPTEE_CACHE
# A cached stack synced under another stack key (other pins or flags, the same release) is removed first: it syncs and builds afresh.
# No marker is a fresh sync; a marker it cannot read is refused, never taken for the current key (#1603).
optee-tools:
	$(optee-cache-check)
	@[ -e $(OPTEE_SYNCED) ] || [ -L $(OPTEE_SYNCED) ] || exit 0; k=$$(cat $(OPTEE_SYNCED)) || { \
	   echo "$@: cannot read the sync marker $(OPTEE_SYNCED): remove it to sync afresh"; exit 1; }; \
	[ "$$k" = '$(OPTEE_STACK_KEY)' ] || { \
	   echo "$@: the stack in $(OPTEE_ROOT) is stack key '$$k', not this tree's $(OPTEE_STACK_KEY): removing it"; \
	   rm -rf $(OPTEE_ROOT) $(OPTEE_REPO_DIR)/.tfw-fetched; }
	@miss=0; \
	for t in $(OPTEE_HOST_CMDS); do command -v $${t%%:*} >/dev/null || { \
	   echo "$@: missing $${t%%:*}: install the Debian package $${t#*:}"; miss=1; }; done; \
	for t in $(OPTEE_HOST_LIBS); do pkg-config --exists $${t%%:*} 2>/dev/null || { \
	   echo "$@: missing the library $${t%%:*}: install the Debian package $${t#*:}"; miss=1; }; done; \
	for t in $(OPTEE_HOST_PY); do python3 -c "import $${t%%:*}" 2>/dev/null || { \
	   echo "$@: missing the Python module $${t%%:*}: install the Debian package $${t#*:}"; miss=1; }; done; \
	python3 -c "import ensurepip" 2>/dev/null || { \
	   echo "$@: missing the Python module ensurepip (QEMU's configure makes a venv with pip): install the Debian package python3-venv"; miss=1; }; \
	[ $$miss = 0 ] || { echo "$@: the host cannot build OP-TEE $(OPTEE_RELEASE)"; exit 1; }
	@$(MAKE) --no-print-directory $(OPTEE_TOOLS)
	@echo "optee-tools: OP-TEE $(OPTEE_RELEASE) and its toolchains are in $(OPTEE_ROOT)"

# $(call optee-ta-sbom,DIR,UUID): the SBOM of the TA built into DIR, from the map the dev kit's link
# leaves there (ta/link.mk). The optee image has no cyclonedx to validate it with.
optee-ta-sbom = $(call sbom-write,$(OPTEE_TFW)/$(1)/$(2).cdx.json,--name "$(2)" \
   --map "$(OPTEE_TFW)/$(1)/$(2).map" --cc "$${cc}gcc" --build optee --own 'tfw_*.o',:)
# The TA against the TA dev kit the first pass exported, and tfw-ta-check against the libteec Buildroot staged, each with the toolchain the pinned build fetched, both read from its make; then both into OPTEE_OVERLAY, each TA's SBOM beside its build.
define optee-tfw-build
	@set -e; vars=$$($(OPTEE_MAKE) -s \
	   --eval 'tfw-ta-vars: ; @:$$(info $$(AARCH64_CROSS_COMPILE) $$(OPTEE_OS_TA_DEV_KIT_DIR))' \
	   tfw-ta-vars | tail -n 1); \
	cc=$${vars%% *}; kit=$${vars#* }; \
	[ -f "$$kit/mk/ta_dev_kit.mk" ] || { echo "$@: no TA dev kit at $$kit"; exit 1; }; \
	[ -f $(OPTEE_STAGING)/usr/include/tee_client_api.h ] || { \
	   echo "$@: Buildroot staged no tee_client_api.h in $(OPTEE_STAGING)/usr"; exit 1; }; \
	env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL -u MAKEOVERRIDES make --no-print-directory \
	   -C $(CURDIR)/optee/ta CROSS_COMPILE="$$cc" TA_DEV_KIT_DIR="$$kit" O=$(OPTEE_TFW)/ta; \
	env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL -u MAKEOVERRIDES make --no-print-directory \
	   -C $(CURDIR)/optee/vault CROSS_COMPILE="$$cc" TA_DEV_KIT_DIR="$$kit" \
	   TFW_VAULT_DATA_SIZE=$(OPTEE_VAULT_DATA_SIZE) TFW_VAULT_MAINT_LOGIN='$(TFW_VAULT_MAINT_LOGIN)' \
	   TFW_VAULT_MAINT_UUID='$(TFW_VAULT_MAINT_UUID)' O=$(OPTEE_TFW)/vault; \
	env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL -u MAKEOVERRIDES make --no-print-directory \
	   -C $(CURDIR)/optee/check CROSS_COMPILE="$$cc" TFW_VAULT_DATA_SIZE=$(OPTEE_VAULT_DATA_SIZE) \
	   SYSROOT=$(OPTEE_STAGING) TEEC_EXPORT=$(OPTEE_STAGING)/usr O=$(OPTEE_TFW)/check; \
	$(call optee-ta-sbom,ta,$(OPTEE_TA_UUID)); \
	$(call optee-ta-sbom,vault,$(OPTEE_VAULT_UUID)); \
	install -D -m 0444 $(OPTEE_TFW)/ta/$(OPTEE_TA_UUID).ta \
	   $(OPTEE_OVERLAY)/lib/optee_armtz/$(OPTEE_TA_UUID).ta; \
	install -D -m 0444 $(OPTEE_TFW)/vault/$(OPTEE_VAULT_UUID).ta \
	   $(OPTEE_OVERLAY)/lib/optee_armtz/$(OPTEE_VAULT_UUID).ta; \
	install -D -m 0755 $(OPTEE_TFW)/check/tfw-ta-check $(OPTEE_OVERLAY)/usr/bin/tfw-ta-check
endef

# A stamp of another key, or none, removes the TA and checker build outputs: make's timestamps alone may keep another tree's build.
define optee-tfw-fresh
	@[ "$$(cat $(OPTEE_PREBUILT_STAMP) 2>/dev/null)" = '$(OPTEE_TFW_KEY)' ] || rm -rf $(OPTEE_TFW)/ta $(OPTEE_TFW)/vault $(OPTEE_TFW)/check
endef

## optee-qemu: build the pinned OP-TEE stack for QEMU virt (v8): TF-A, OP-TEE OS, Linux, Buildroot with xtest, and QEMU, the TA and tfw-ta-check in its root filesystem
optee-qemu: export TFW_REL_VERSION = $(value VERSION)
optee-qemu: optee-tools
	$(optee-tfw-fresh)
	@rm -f $(OPTEE_PREBUILT_STAMP)
	@mkdir -p $(OPTEE_OVERLAY)
	@$(OPTEE_MAKE) BR2_JLEVEL=$(OPTEE_JOBS) -j$(OPTEE_JOBS) all
	$(optee-tfw-build)
	@$(OPTEE_MAKE) BR2_JLEVEL=$(OPTEE_JOBS) -j$(OPTEE_JOBS) all
	@ln -sf ../../out-br/images/rootfs.cpio.gz $(OPTEE_ROOT)/out/bin/rootfs.cpio.gz
	@echo '$(OPTEE_STACK_KEY)' > $(OPTEE_BUILT)
	@echo '$(OPTEE_TFW_KEY)' > $(OPTEE_PREBUILT_STAMP)
	@echo "optee-qemu: OP-TEE $(OPTEE_RELEASE) is built in $(OPTEE_ROOT)"

# Build once per CI run (#1594): over a restored stack optee-qemu rebuilds only the root filesystem (the TAs and tfw-ta-check, OPTEE_OVERLAY).
# The vault TA's maintenance identity (optee/vault/Makefile); optee-qemu builds the vault with these values, so the key holds them.
TFW_VAULT_MAINT_LOGIN ?= 0
TFW_VAULT_MAINT_UUID ?= 0
# The key of what it built from: the stack's inputs, the vault heap, the maintenance identity and every file under optee/.
# optee-qemu writes it to OPTEE_PREBUILT_STAMP when it finishes; pack refuses a stack whose stamp is not the current key.
OPTEE_TFW_KEY = $(shell { printf '%s %s %s %s\n' '$(OPTEE_STACK_INPUTS)' '$(OPTEE_VAULT_DATA_SIZE)' \
                    '$(TFW_VAULT_MAINT_LOGIN)' '$(TFW_VAULT_MAINT_UUID)'; \
                  cd $(CURDIR) && find optee -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum; } | sha256sum | cut -c1-12)
OPTEE_PREBUILT_STAMP = $(OPTEE_ROOT)/.tfw-prebuilt
# True when optee-qemu finished in OPTEE_ROOT from the present inputs; a boot builds first unless it is.
OPTEE_BUILD_CURRENT = { [ -f $(OPTEE_BUILT) ] && \
                        [ "$$(cat $(OPTEE_PREBUILT_STAMP) 2>/dev/null)" = '$(OPTEE_TFW_KEY)' ]; }
OPTEE_PREBUILT ?=
# The payload of the tar, the one set of members unpack extracts: the stamp, the root filesystem in both its forms and what optee-tfw-build installs.
# The guest's U-Boot loads rootfs.cpio.uboot, not the rootfs.cpio.gz it is made from: without it a leg boots the restored stack's TAs and checker.
OPTEE_PREBUILT_FILES = .tfw-prebuilt out-br/images/rootfs.cpio.gz out/bin/rootfs.cpio.uboot \
                       tfw/overlay/lib/optee_armtz/$(OPTEE_TA_UUID).ta \
                       tfw/overlay/lib/optee_armtz/$(OPTEE_VAULT_UUID).ta tfw/overlay/usr/bin/tfw-ta-check

## optee-qemu-pack: after optee-qemu, write to stdout a tar of what it rebuilt over the stack (the root filesystem, OPTEE_OVERLAY), with its stamp; refuses a stack optee-qemu did not build from this tree
optee-qemu-pack:
	@[ -f $(OPTEE_BUILT) ] || { echo "$@: no optee-qemu build in $(OPTEE_ROOT)" >&2; exit 1; }
	@got=$$(cat $(OPTEE_PREBUILT_STAMP) 2>/dev/null); [ "$$got" = '$(OPTEE_TFW_KEY)' ] || { \
	   echo "$@: the stack in $(OPTEE_ROOT) was built from key '$$got', not this tree's $(OPTEE_TFW_KEY): run optee-qemu" >&2; exit 1; }
	@tar -C $(OPTEE_ROOT) -cf - $(OPTEE_PREBUILT_FILES)

## optee-qemu-unpack: put OPTEE_PREBUILT, optee-qemu-pack's tar, over the restored stack, so the integration tests boot it with no optee-qemu; refuses a stack of other pins, a tar of other TA sources or one short of the payload
# It stages the payload, refuses a member that is not a regular file (a symlink above all), drops the ready markers, moves each file in, and only then writes the markers back: a failure leaves no marker.
# It removes the restored stack's TA and checker build outputs too: the stamp it installs vouches only for the payload, so a later optee-qemu rebuilds them from the tree (#1603).
optee-qemu-unpack:
	$(optee-cache-check)
	@[ -f $(OPTEE_BUILT) ] || { echo "$@: no restored stack in $(OPTEE_ROOT)"; exit 1; }
	@got=$$(cat $(OPTEE_BUILT)); [ "$$got" = '$(OPTEE_STACK_KEY)' ] || { \
	   echo "$@: the stack in $(OPTEE_ROOT) is stack key '$$got', not this tree's $(OPTEE_STACK_KEY)"; exit 1; }
	@[ -f '$(OPTEE_PREBUILT)' ] || { echo "$@: OPTEE_PREBUILT='$(OPTEE_PREBUILT)' is no file"; exit 1; }
	@got=$$(tar -xOf '$(OPTEE_PREBUILT)' .tfw-prebuilt) && [ "$$got" = '$(OPTEE_TFW_KEY)' ] || { \
	   echo "$@: $(OPTEE_PREBUILT) was built from key '$$got', not this tree's $(OPTEE_TFW_KEY)"; exit 1; }
	@list=$$(tar -tf '$(OPTEE_PREBUILT)') || exit 1; for m in $(OPTEE_PREBUILT_FILES); do \
	   printf '%s\n' "$$list" | grep -qxF "$$m" || { echo "$@: $(OPTEE_PREBUILT) holds no $$m"; exit 1; }; done
	@set -e; t=$$(mktemp -d $(OPTEE_ROOT)/.tfw-unpack.XXXXXX); trap 'rm -rf "$$t"' EXIT; \
	tar -C "$$t" -xf '$(abspath $(OPTEE_PREBUILT))' $(OPTEE_PREBUILT_FILES); \
	for m in $(OPTEE_PREBUILT_FILES); do [ -f "$$t/$$m" ] && [ ! -L "$$t/$$m" ] || { \
	   echo "$@: $(OPTEE_PREBUILT)'s $$m is not a regular file"; exit 1; }; done; \
	rm -f $(OPTEE_PREBUILT_STAMP) $(OPTEE_BUILT); \
	rm -rf $(OPTEE_TFW)/ta $(OPTEE_TFW)/vault $(OPTEE_TFW)/check; \
	for m in $(filter-out .tfw-prebuilt,$(OPTEE_PREBUILT_FILES)); do mv -fT "$$t/$$m" "$(OPTEE_ROOT)/$$m"; done; \
	echo '$(OPTEE_STACK_KEY)' > $(OPTEE_BUILT); mv -fT "$$t/.tfw-prebuilt" $(OPTEE_PREBUILT_STAMP)
	@echo "$@: the optee-qemu build $(OPTEE_TFW_KEY) is in $(OPTEE_ROOT)"

## optee-run: boot the OP-TEE stack on QEMU virt headless, OPTEE_SHARE mounted, and exit with OPTEE_GUEST_CMD's status; runs optee-qemu first when its output is not from the present sources
# A share of the caller's is never inside OPTEE_ROOT, which optee-tools removes when the stack key changed. The recipe takes the root from its environment, so no character in it is the shell's.
optee-run: export OPTEE_RUN_ROOT = $(OPTEE_ROOT)
optee-run:
	$(optee-cache-check)
	@[ -n "$$OPTEE_GUEST_CMD" ] || { \
	   echo "$@: OPTEE_GUEST_CMD names nothing to run, e.g. OPTEE_GUEST_CMD='xtest -l 0'"; exit 1; }
	@[ -z "$$OPTEE_SHARE" ] || [ -d "$$OPTEE_SHARE" ] || { \
	   echo "$@: OPTEE_SHARE=$$OPTEE_SHARE is not a directory"; exit 1; }
	@case "$$OPTEE_SHARE" in *[,\ ]*) \
	   echo "$@: OPTEE_SHARE=$$OPTEE_SHARE has a comma or a space, which QEMU cannot mount"; exit 1;; esac
	@[ -n "$$OPTEE_SHARE" ] || exit 0; \
	root=$$(realpath -m -- "$$OPTEE_RUN_ROOT") && share=$$(realpath -- "$$OPTEE_SHARE") || exit 1; \
	case "$$share/" in "$$root/"*) \
	   echo "$@: OPTEE_SHARE=$$OPTEE_SHARE is in the stack's directory $$root, which a stack rebuild removes: share a directory outside it"; \
	   exit 1;; esac
	@$(OPTEE_BUILD_CURRENT) || $(MAKE) --no-print-directory optee-qemu
	@share=$${OPTEE_SHARE:-$(OPTEE_ROOT)/share}; mkdir -p "$$share" && share=$$(cd "$$share" && pwd) && \
	qemu=$$($(OPTEE_MAKE) -s QEMU_VIRTFS_HOST_DIR="$$share" \
	   --eval 'tfw-qemu-cmd: ; @:$$(info $$(QEMU_BIN) $$(QEMU_CHECK_ARGS) $$(QEMU_RUN_ARGS_COMMON))' \
	   tfw-qemu-cmd | tail -n 1) && \
	cd $(OPTEE_ROOT)/out/bin && \
	python3 -B $(CURDIR)/scripts/optee_run.py --mount $(OPTEE_MOUNT) --cmd "$$OPTEE_GUEST_CMD" "$$qemu"

# The lines tfw-ta-check must print: one per case of the TA's check and of the vault TA's, and each one's PASS.
OPTEE_TACHK_LINES := 'tfw-ta-check: ok get-info' 'tfw-ta-check: ok get-random' \
                     'tfw-ta-check: ok seal-unseal' 'tfw-ta-check: ok unseal-mac-invalid' \
                     'tfw-ta-check: ok seal-max' 'tfw-ta-check: ok seal-over' \
                     'tfw-ta-check: ok unseal-over' 'tfw-ta-check: PASS, 21 of 21 passed' \
                     'tfw-ta-check: ok vault-get-info' 'tfw-ta-check: ok vault-store-fetch' \
                     'tfw-ta-check: ok vault-wipe' 'tfw-ta-check: ok vault-fetch-wiped' \
                     'tfw-ta-check: ok vault-handle-fresh' 'tfw-ta-check: ok vault-store-over' \
                     'tfw-ta-check: ok vault-fetch-short' 'tfw-ta-check: ok vault-bad-types' \
                     'tfw-ta-check: ok vault-unknown-id' 'tfw-ta-check: ok vault-maint-refused' \
                     'tfw-ta-check: ok vault-kept-alive' 'tfw-ta-check: ok vault-public-refused' \
                     'tfw-ta-check: vault PASS, 12 of 12 passed'

# The xtest legs, which CI runs side by side, each on its own guest, so that no job takes over 20 minutes.
# A group is an xtest test-ID filter: xtest runs every case whose ID holds it (regression_4 is regression_4001 to regression_4117).
# The leg `rest` runs every case no group names (xtest -x per group), so the legs together run exactly the cases `xtest -l 0` runs, each once.
OPTEE_XTEST_GROUPS := regression_1 regression_4 regression_6 pkcs11
OPTEE_XTEST_LEGS   := $(OPTEE_XTEST_GROUPS) rest
OPTEE_XTEST_LEG    ?=
OPTEE_XTEST_ARGS    = $(if $(filter rest,$(OPTEE_XTEST_LEG)),$(foreach g,$(OPTEE_XTEST_GROUPS),-x $(g)),$(OPTEE_XTEST_LEG))

# Boots one guest that runs $(1) and logs its console to $(2); fails when $(1) exits nonzero. $(2).txt is the log without carriage returns.
define optee-it-boot
	$(optee-cache-check)
	@$(OPTEE_BUILD_CURRENT) || $(MAKE) --no-print-directory optee-qemu
	@mkdir -p $(OPTEE_TFW) && rm -f $(2) $(2).rc $(2).txt
	@{ $(MAKE) --no-print-directory optee-run OPTEE_SHARE= \
	     OPTEE_GUEST_CMD='$(1)'; echo $$? > $(2).rc; } | \
	   tee $(2)
	@rc=$$(cat $(2).rc); [ "$$rc" = 0 ] || { \
	   echo "$@: the guest's $(1) exited $$rc: $(2)"; exit 1; }
	@tr -d '\r' < $(2) > $(2).txt
endef

# xtest's summary in the console log $(1): at least one test case ran and none failed, so a filter that names no case fails too.
define optee-xtest-check
	@grep -qE '(^|[^0-9])[1-9][0-9]* test cases? of which 0 failed' $(1).txt || { \
	   echo "$@: the console has no xtest summary of one or more test cases with none failed: $(1)"; exit 1; }
endef

# Every line of OPTEE_TACHK_LINES in the console log $(1).
define optee-tachk-check
	@for line in $(OPTEE_TACHK_LINES); do \
	   grep -qxF "$$line" $(1).txt || { \
	     echo "$@: the console has no line '$$line': $(1)"; exit 1; }; done
endef

## integration-test-optee: optee-run with xtest and then tfw-ta-check, which calls the TA's version, rng, SEAL and UNSEAL commands and the vault TA's store, fetch and wipe; fails on any failure of either
OPTEE_IT_LOG = $(OPTEE_TFW)/integration-test.log
integration-test-optee:
	$(call optee-it-boot,xtest -l 0 && tfw-ta-check,$(OPTEE_IT_LOG))
	$(call optee-xtest-check,$(OPTEE_IT_LOG))
	$(call optee-tachk-check,$(OPTEE_IT_LOG))
	@echo "integration-test-optee: xtest and tfw-ta-check pass on OP-TEE $(OPTEE_RELEASE)"

## integration-test-optee-xtest: one leg of integration-test-optee's xtest on its own guest, OPTEE_XTEST_LEG one of OPTEE_XTEST_LEGS; the legs together run all of `xtest -l 0`
integration-test-optee-xtest:
	@case " $(OPTEE_XTEST_LEGS) " in *" $(OPTEE_XTEST_LEG) "*) [ -n "$(OPTEE_XTEST_LEG)" ];; *) false;; esac || { \
	   echo "$@: OPTEE_XTEST_LEG=$(OPTEE_XTEST_LEG) is none of $(OPTEE_XTEST_LEGS)"; exit 1; }
	$(call optee-it-boot,xtest -l 0 $(OPTEE_XTEST_ARGS),$(OPTEE_TFW)/integration-test-xtest-$(OPTEE_XTEST_LEG).log)
	$(call optee-xtest-check,$(OPTEE_TFW)/integration-test-xtest-$(OPTEE_XTEST_LEG).log)
	@echo "$@: xtest leg $(OPTEE_XTEST_LEG) (xtest -l 0 $(OPTEE_XTEST_ARGS)) passes on OP-TEE $(OPTEE_RELEASE)"

## integration-test-optee-tachk: integration-test-optee's tfw-ta-check alone on its own guest, every line it requires
integration-test-optee-tachk:
	$(call optee-it-boot,tfw-ta-check,$(OPTEE_TFW)/integration-test-tachk.log)
	$(call optee-tachk-check,$(OPTEE_TFW)/integration-test-tachk.log)
	@echo "$@: tfw-ta-check passes on OP-TEE $(OPTEE_RELEASE)"

# The pinned repo tool, at the tag, and the commit checked.
$(OPTEE_REPO_DIR)/.tfw-fetched:
	@rm -rf $(OPTEE_REPO_DIR)
	@git -c advice.detachedHead=false clone -q --branch $(OPTEE_REPO_TAG) $(OPTEE_REPO_URL) $(OPTEE_REPO_DIR)
	@got=$$(git -C $(OPTEE_REPO_DIR) rev-parse HEAD); [ "$$got" = $(OPTEE_REPO_COMMIT) ] || { \
	   echo "repo $(OPTEE_REPO_TAG) is $$got upstream, not the pinned $(OPTEE_REPO_COMMIT)"; exit 1; }
	@touch $@

# The pinned manifest and every repository it names. repo's own signature check is off because the commit check below is the pin; the manifest's clone-depth keeps each tree to its one revision.
$(OPTEE_SYNCED): $(OPTEE_REPO_DIR)/.tfw-fetched
	@mkdir -p $(OPTEE_ROOT)
	@cd $(OPTEE_ROOT) && python3 $(OPTEE_REPO_DIR)/repo init -q --no-repo-verify \
	   --repo-url=$(OPTEE_REPO_DIR) --repo-rev=$(OPTEE_REPO_TAG) \
	   -u $(OPTEE_MANIFEST_URL) -b refs/tags/$(OPTEE_RELEASE) -m $(OPTEE_MANIFEST_FILE)
	@got=$$(git -C $(OPTEE_ROOT)/.repo/manifests rev-parse HEAD); [ "$$got" = $(OPTEE_MANIFEST_COMMIT) ] || { \
	   echo "OP-TEE $(OPTEE_RELEASE) is $$got upstream, not the pinned $(OPTEE_MANIFEST_COMMIT)"; exit 1; }
	@cd $(OPTEE_ROOT) && python3 $(OPTEE_REPO_DIR)/repo sync -q -j$(OPTEE_JOBS) --no-clone-bundle
	@printf '#include <tee_api_defines.h>\n_Static_assert(TEE_CORE_API_MAJOR_VERSION == $(word 1,$(subst ., ,$(OPTEE_GP_CORE_API))) && TEE_CORE_API_MINOR_VERSION == $(word 2,$(subst ., ,$(OPTEE_GP_CORE_API))) && TEE_CORE_API_MAINTENANCE_VERSION == $(word 3,$(subst ., ,$(OPTEE_GP_CORE_API))), "GP");\n' | \
	   gcc -fsyntax-only -x c -I$(OPTEE_ROOT)/optee_os/lib/libutee/include \
	       -I$(OPTEE_ROOT)/optee_os/lib/libutils/ext/include - || { \
	   echo "optee_os $(OPTEE_RELEASE) does not declare the GP Internal Core API $(OPTEE_GP_CORE_API)"; exit 1; }
	@echo '$(OPTEE_STACK_KEY)' > $@

# The toolchains the pinned build repository names, fetched by its own target.
$(OPTEE_TOOLS): $(OPTEE_SYNCED)
	@$(OPTEE_MAKE) toolchains
	@touch $@

.PHONY: optee-pin optee-stack-key optee-tools optee-qemu optee-qemu-pack optee-qemu-unpack optee-run integration-test-optee \
        integration-test-optee-xtest integration-test-optee-tachk
