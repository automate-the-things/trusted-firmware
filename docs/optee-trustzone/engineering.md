# OP-TEE on QEMU `virt` — engineering

> **Status: BUILT** · Issue: [#253](../../../../issues/253) · SPEC row:
> `optee-trustzone` (in progress, #430) · Scope: trusted-firmware; go-enclave (seam only,
> [go-enclave#206](../../../../../go-enclave/issues/206)) · Last verified: 2026-12-23
> Conflicts with this document are defects. Fix them here first.

What this project builds and how it is proven. The composition, the pin, the
seam and the open questions are in [architecture.md](architecture.md); the TAs'
UUIDs and command tables are in [api.md](api.md).

## What is proven

Slice 2 is proven: the pin (OP-TEE 4.11.0) and `make optee-tools`,
`optee-qemu` and `optee-run` are in `mk/optee.mk`. From an
empty `OPTEE_CACHE` on a 24-thread host, `make optee-qemu` fetched the release
and its toolchains and built the stack in 1154 s (19 min 14 s). `make optee-run
OPTEE_GUEST_CMD='xtest -l 0'` booted TF-A v2.14.0, U-Boot 2025.07, Linux and
OP-TEE OS on QEMU `virt` and ran `xtest -l 0` in 320 s: 149 test cases and
43508 subtests, 0 failed, 0 skipped, guest status 0. `make optee-tools` names
every missing host package before it fetches anything.

Slices 3 to 5 are built and proven in the guest: the TA (`optee/ta/`, with
`GET_INFO`, `GET_RANDOM`, `SEAL` and `UNSEAL`), `tfw-ta-check`
(`optee/check/`), `optee/testdata/vectors.h` and `make integration-test-optee`.
On the host, the TA's dispatch and the check pass `test_optee_ta`
(`make host-test`). In the guest, `make integration-test-optee` boots the
pinned stack, runs `xtest -l 0` and then `tfw-ta-check`, and fails unless the
guest exits 0 and the log carries `tfw-ta-check: ok` for `get-info`,
`get-random`, `seal-unseal`, `unseal-mac-invalid`, `seal-max`, `seal-over` and
`unseal-over`, and `tfw-ta-check: PASS, 21 of 21 passed`. Main's CI run 138, at
commit `ec7d341d`, passed it in that run's `OP-TEE [optee-qemu, integration-test-optee]`
job.

The CI jobs (slice 4) are in `.github/workflows/ci.yml`, in the `optee`
image, with `OPTEE_CACHE` cached under the key `optee-` and the stack key
`make -s optee-stack-key` prints: the release and a hash of every pin and build
flag ([open question 6](architecture.md#open-questions-for-the-owner) as
proposed). `OP-TEE stack [optee-tools, optee-qemu]` builds and saves the stack
when the cache misses, and the `OP-TEE [<leg>, optee-qemu, <targets>]` legs,
after it, only restore the stack and run the tests: five legs run
`integration-test-optee-xtest`, one xtest group each, and the `rest` leg also
runs `integration-test-optee-tachk`, which fails unless the guest's log carries
every `tfw-ta-check` line `make integration-test-optee` requires. In run 138 the
stack job hit the cache and finished in seconds; the test job ran in 30
minutes.

Since #1594 the stack job also runs `make optee-qemu` once per run for the
commit's TAs. It hands the rebuilt root filesystem to the five `OP-TEE [<leg>,
...]` legs as the artifact `optee-qemu`, packed by `make optee-qemu-pack`.
Each leg restores the stack, runs `make optee-qemu-unpack` and then its xtest
group; it no longer runs `optee-qemu` itself.

## What this project contributes

| Path | What |
|---|---|
| `optee/ta/` | The TA, in C, built with optee_os's TA dev kit (`TA_DEV_KIT_DIR`). Same preprocessor rule as the firmware: no `#if` in logic. `user_ta_header_defines.h` holds `#define`s only |
| `optee/ta/include/tfw_ta.h` | The UUID and command ids in [api.md](api.md#the-trusted-application), GET_INFO's answer and the size bounds, as literals, shared by the TA and the test client |
| `optee/check/` | `tfw-ta-check`, a small C program in the guest that calls the TA through `libteec` and compares each answer to the literal vectors |
| `optee/testdata/vectors.h` | The literal vectors: UUID bytes, command ids, parameter types, expected return codes, the GET_RANDOM and SEAL bounds, and go-xkms's two SEAL/UNSEAL vectors |
| `mk/optee.mk` | The pin and the [targets](#targets) below. Outside the AVR and Cortex-M object lists |

### Targets

| Target | Does |
|---|---|
| `make optee-pin` | Prints the pinned release tag (`make -s optee-pin`). CI's cache key is `make -s optee-stack-key`, the release and a hash of every pin and build flag |
| `make optee-tools` | Checks every tool the build needs (list under "[CI](#ci)"), then fetches the pinned release and its toolchains into `OPTEE_CACHE`. A missing tool fails with its name and what to install, then exits non-zero. No skip |
| `make optee-qemu` | `optee-tools` (which fetches the pinned manifest), then builds the stack, builds the TA, the vault TA and `tfw-ta-check` and installs them into the guest image (TAs into tee-supplicant's TA directory, `/lib/optee_armtz/`). `OPTEE_VAULT_DATA_SIZE` (default 65536) is the vault TA's heap in bytes; the check is built with the same value |
| `make optee-run` | Boots QEMU `virt` with the stack, headless. `OPTEE_SHARE=<dir>` mounts a host directory in the guest over virtio-9p (with no `OPTEE_SHARE`, an empty share is mounted); `OPTEE_GUEST_CMD=<cmd>`, required (an empty one is refused), runs a command there after `tee-supplicant` starts, and the target exits with that command's status |
| `make integration-test-optee` | `optee-run` with `xtest` (upstream's smoke subset) and then `tfw-ta-check`, the first TA's cases and the vault TA's. Fails on any failure of either |

The TA reaches the guest through a second Buildroot rootfs overlay, chosen in
slice 3 because the pinned `build` supports it without a patch: `qemu_v8.mk`
sets `BR2_ROOTFS_OVERLAY` with a plain `=` and `common.mk` hands every `BR2_*`
variable to Buildroot, so `mk/optee.mk` passes upstream's overlay and then
`$(OPTEE_CACHE)/<release>/tfw/overlay`. `make optee-qemu` runs upstream's `all`
twice: the first pass exports the TA dev kit and stages `libteec`; the TA and
`tfw-ta-check` build against those into the overlay (`/lib/optee_armtz/<uuid>.ta`,
`/usr/bin/tfw-ta-check`); the second pass puts the overlay in the root
filesystem. An early TA would need `optee_os` rebuilt for every TA change. The
vault TA (`optee/vault/`) builds in the same place, into
`/lib/optee_armtz/5d6a0cd6-896f-4bf2-853c-320dfd1fd741.ta`; the cache's build
marker is `.tfw-built-vault`, so a cache built before it rebuilds.

## The vault in the guest

**Status: built** (#1389, PR #1424). The CI job
`OP-TEE stack [optee-tools, optee-qemu]` builds the vault TA into the guest,
and the `rest` leg of `OP-TEE [<leg>, optee-qemu, <targets>]`
(`integration-test-optee-tachk`) proves it there: the job
fails unless every `tfw-ta-check: ok vault-<case>` line below and
`tfw-ta-check: vault PASS, 11 of 11 passed` are in the guest's log. On the
host, `test_optee_vault_ta` (`make host-test`) runs the access rules, the
TA's entry points and the check's cases. go-enclave #549 pins interface
version 1 at the trusted-firmware tag named in the
[seam table](architecture.md#seam-to-go-enclave206). The row
`optee-vault-ta` stays in progress, backendtest pending, until go-enclave #549
runs its `backendtest` against the vault; then it flips to shipped.

**In the guest.** Linux's TEE driver does not support the application logins,
so `tfw-ta-check` opens the vault with `TEEC_LOGIN_GROUP` and its effective
group id. It prints the heap and maintenance login the vault was built with,
then runs eleven cases, each a `tfw-ta-check: ok vault-<case>` line that
`make integration-test-optee` requires, and `tfw-ta-check: vault PASS, 11 of 11
passed`:

| Case | Checks |
|---|---|
| `vault-get-info` | version 1, flags 0 |
| `vault-store-fetch` | a stored item fetches back byte for byte, at its length |
| `vault-wipe` | `WIPE` succeeds, then `FETCH` answers `TEE_ERROR_ITEM_NOT_FOUND` |
| `vault-fetch-wiped` | a wiped handle answers `TEE_ERROR_ITEM_NOT_FOUND` to `FETCH` and to a second `WIPE` |
| `vault-handle-fresh` | eight store and wipe rounds hand out eight different handles |
| `vault-store-over` | 4096-byte items fill the heap until `TEE_ERROR_OUT_OF_MEMORY`; at least one fits and no more than the build's heap holds; after wiping them a small item stores again |
| `vault-fetch-short` | a short buffer answers `TEE_ERROR_SHORT_BUFFER` with the needed size |
| `vault-bad-types` | another command's `paramTypes` to `STORE`, `FETCH`, `WIPE` and `GET_INFO` answers `TEE_ERROR_BAD_PARAMETERS` |
| `vault-unknown-id` | ids 0, `0x103` and `0xFFFFFFFF` answer `TEE_ERROR_NOT_SUPPORTED` |
| `vault-maint-refused` | `MAINT_STATS` and `MAINT_WIPE_ALL` answer `TEE_ERROR_ACCESS_DENIED` to the check |
| `vault-public-refused` | a `TEEC_LOGIN_PUBLIC` session is refused with `TEE_ERROR_ACCESS_DENIED` |

An item larger than the heap cannot be asked for, since `STORE` takes at most
4096 bytes and the heap is larger, so `vault-store-over` fills the heap instead.

## How go-enclave's `backendtest` reaches the TA

```text
host CI job
 └─ make optee-run OPTEE_SHARE=<go-enclave build> OPTEE_GUEST_CMD=<backendtest>
     └─ QEMU virt (aarch64)
         ├─ secure world: TF-A → OP-TEE OS → our TA (UUID in api.md)
         └─ normal world: Linux, /dev/tee0, tee-supplicant
             └─ backendtest (linux/arm64) → go-enclave arm-trustzone backend
                 → libteec (TEE Client API) → TEEC_InvokeCommand → TA
```

go-enclave cross-builds `backendtest` for `linux/arm64`. How its backend binds
`libteec` (cgo against the guest's `libteec.so`, or another route it owns) is
go-enclave's choice; the TA only sees GP calls. The TA's UUID is in
[api.md](api.md#the-trusted-application).

| Test | Owner | Runs where |
|---|---|---|
| `xtest` smoke subset: the composed stack works | upstream OP-TEE; we only run it | here, `make integration-test-optee` |
| `tfw-ta-check`: each command against the literal vectors, including unknown id and bad parameters; SEAL and UNSEAL on the device's own TA unique key: a round trip, a fresh nonce per SEAL, `TEE_ERROR_MAC_INVALID` for a flipped ciphertext byte, `TEE_ERROR_SHORT_BUFFER` with the size needed, and `TEE_ERROR_BAD_PARAMETERS` for wrong types | this project | here, `make integration-test-optee` |
| `test_optee_ta`: the TA's entry points and dispatch against the vectors, and `tfw-ta-check` against the TA and every broken answer, over host doubles of the GP headers (`test/mock/gp/`, `test/mock/gp_bridge.c`) | this project | here, `make host-test` and `make coverage` |
| `tfw-ta-check`'s vault cases ([table above](#the-vault-in-the-guest)) | this project | here, `make integration-test-optee` |
| `test_optee_vault_ta`: the access rules, the vault TA's entry points, out of memory under a bounded host heap, and `tfw-ta-check`'s vault cases against the TA and broken answers | this project | here, `make host-test` and `make coverage` |
| `backendtest` on `arm-trustzone`: the enclave contract | go-enclave | go-enclave's CI, calling `make optee-run` at a trusted-firmware tag ([open question 4](architecture.md#open-questions-for-the-owner)) |

This project runs no go-enclave code in its own gate, and go-enclave writes no
test of the TA's internals.

## CI

The lane image has none of these; the CI job needs them all.

| Need | Why |
|---|---|
| `repo` (Google's tool) and `git` | fetch the pinned manifest |
| aarch64 and arm (32-bit) GNU cross toolchains, as the pinned `build` asks (`make toolchains` there fetches them) | optee_os, TF-A, Linux, the TA and `tfw-ta-check` |
| The host packages `mk/optee.mk` checks, by Debian package: `git`, `curl`, `python3`, `build-essential`, `patch`, `perl`, `file`, `bzip2`, `xz-utils`, `unzip`, `rsync`, `wget`, `cpio`, `bc`, `bison`, `flex`, `device-tree-compiler`, `ninja-build`, `pkg-config`; the libraries `libglib2.0-dev`, `libpixman-1-dev`, `libslirp-dev`, `libgnutls28-dev` for QEMU and `libssl-dev` for U-Boot's host tools; `python3-cryptography` and `python3-pyelftools` for TA signing; `python3-venv` (ensurepip) for QEMU's configure | build the stack and QEMU |
| Several GB of disk and a build of tens of minutes, once per pin | the full stack, Linux and Buildroot included; cached by pin ([open question 6](architecture.md#open-questions-for-the-owner)) |

The QEMU binary is the one the manifest builds, not a distribution package, so
the pin covers it. When a tool is missing, `make optee-tools` names it and the
install step, and the job fails. A test that cannot run is a failure.

## Slices

One PR each.

1. **Design** (these pages, #253): the row's design, its SPEC link and the
   standards to file.
2. **Pin and boot:** `mk/optee.mk` with the release pin, `make optee-tools`,
   `make optee-qemu`, `make optee-run`; `xtest`'s smoke subset passes on QEMU
   `virt`. The GP specifications and the upstream sources are entered in
   `docs/reference/README.md`, RFC 9562 is copied there.
3. **The TA, v1** (done): `optee/ta/` with `GET_INFO` and `GET_RANDOM`,
   `optee/testdata/vectors.h`, `tfw-ta-check`, and
   `make integration-test-optee`.
4. **CI and the hand-off:** the CI job with the toolchain and the cached stack,
   running `make integration-test-optee`; the tag go-enclave pins; these pages'
   status to the built state. The CI jobs and these pages are done; `v0.5.2-alpha` carries
   the target and the vault TA. The never-reused handle guarantee (the 64-bit
   handle serial) is newer than that tag.
5. **`SEAL` and `UNSEAL`** (#288, done): go-xkms's blob format and key
   derivation, their vectors, and HKDF-SHA-256 over the GP HMAC.
