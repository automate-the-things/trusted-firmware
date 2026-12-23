# OP-TEE on QEMU `virt`: the design of row `optee-trustzone`

> **Status: BUILT** · Issue: [#253](../../../../issues/253) · SPEC row:
> `optee-trustzone` (in progress, #430) · Scope: trusted-firmware; go-enclave (seam only,
> [go-enclave#206](../../../../../go-enclave/issues/206)) · Last verified: 2026-11-12
>
> Slice 2 is proven: the pin (OP-TEE 4.11.0) and `make optee-tools`,
> `optee-qemu` and `optee-run` are in `mk/optee.mk`. On 2026-10-26, from an
> empty `OPTEE_CACHE` on a 24-thread host, `make optee-qemu` fetched the release
> and its toolchains and built the stack in 1154 s (19 min 14 s). `make optee-run
> OPTEE_GUEST_CMD='xtest -l 0'` booted TF-A v2.14.0, U-Boot 2025.07, Linux and
> OP-TEE OS on QEMU `virt` and ran `xtest -l 0` in 320 s: 149 test cases and
> 43508 subtests, 0 failed, 0 skipped, guest status 0. `make optee-tools` names
> every missing host package before it fetches anything.
>
> Slices 3 to 5 are built and proven in the guest: the TA (`optee/ta/`, with
> `GET_INFO`, `GET_RANDOM`, `SEAL` and `UNSEAL`), `tfw-ta-check`
> (`optee/check/`), `optee/testdata/vectors.h` and `make integration-test-optee`.
> On the host, the TA's dispatch and the check pass `test_optee_ta`
> (`make host-test`). In the guest, `make integration-test-optee` boots the
> pinned stack, runs `xtest -l 0` and then `tfw-ta-check`, and fails unless the
> guest exits 0 and the log carries `tfw-ta-check: ok` for `get-info`,
> `get-random`, `seal-unseal`, `unseal-mac-invalid`, `seal-max`, `seal-over` and
> `unseal-over`, and `tfw-ta-check: PASS, 21 of 21 passed`. Main's CI run 138, at
> commit `ec7d341d`, passed it in the `OP-TEE [optee-qemu, integration-test-optee]`
> job.
>
> The CI jobs (slice 4) are in `.github/workflows/ci.yml`, in the `optee`
> image, with `OPTEE_CACHE` cached by the pin (key `optee-<release>`, open
> question 6 as proposed): `OP-TEE stack [optee-tools, optee-qemu]` builds and
> saves the stack when the cache misses, and `OP-TEE [optee-qemu,
> integration-test-optee]`, after it, only restores the stack and runs the
> tests. In run 138 the stack job hit the cache and finished in seconds; the
> test job ran in 30 minutes.
>
> Since #1594 the stack job also runs `make optee-qemu` once per run for the
> commit's TAs. It hands the rebuilt root filesystem to the five `OP-TEE [<leg>,
> ...]` legs as the artifact `optee-qemu`, packed by `make optee-qemu-pack`.
> Each leg restores the stack, runs `make optee-qemu-unpack` and then its xtest
> group; it no longer runs `optee-qemu` itself.
>
> This page is the row's first deliverable: what is
> composed, what this project adds, the trusted application's interface, the
> test split and the slices. SPEC rows change at merge.

## The row in one paragraph

go-enclave's `arm-trustzone` backend (go-enclave#206) runs on the host side of
Arm TrustZone-A and talks to a trusted application (TA) through the
GlobalPlatform TEE Client API. Its software-only slice needs OP-TEE running on
QEMU `virt` with that TA loaded, so the backend passes go-enclave's
`backendtest`. No hardware is involved. This project contributes the TA and one
`make` target that builds and boots the stack with it. Everything else is
upstream OP-TEE, composed and pinned. The enclave abstraction, its Go API and
`backendtest` are go-enclave's (L1); this project reimplements none of it (L2).

## Boundary

| In this row | Not in this row |
|---|---|
| TrustZone-A on Armv8-A: TF-A at EL3, OP-TEE OS at S-EL1, the TA at S-EL0, Linux in the normal world | TrustZone-M on Armv8-M (rows `stm32h5`, `nrf54l15`; [`../cortex-m/adr-trust-model-vs-tf-m.md`](../cortex-m/adr-trust-model-vs-tf-m.md), #15). No source, header or build rule is shared with the Cortex-M port or TF-M |
| QEMU `virt` (aarch64) only | Any board. The i.MX 95's Cortex-A55 cluster is not in row `imx95`, which is the M7 only (open question 5) |
| One TA, a test client and the target that runs them | A HAL or boot-HAL port, a board profile, a board id, `CAPS`, the AVR wire protocol, `sdk/go`. The TA speaks GP only |
| | The enclave API, `backendtest` and the Go side of libteec (go-enclave); DICE, certificates, attestation verification and any signing key (go-xkms) |

"TF-A" here is upstream Trusted Firmware-A, the EL3 monitor OP-TEE's build
composes. It is not this repository.

## Standards first

Each standard is implemented as written; nothing is designed in its place.
Each is on file in [`../reference/`](../reference/README.md): RFC 9562 is copied
there, and the GlobalPlatform specifications are listed by title, revision and
URL. The pinned release declares Internal Core API v1.3.1.

| Standard | Used for | Licence and file |
|---|---|---|
| GlobalPlatform, *TEE Client API Specification* v1.0 (GPD_SPE_007) | The normal-world API the test client and go-enclave's backend call: `TEEC_InitializeContext`, `TEEC_OpenSession`, `TEEC_InvokeCommand`, the `TEEC_Operation` parameter types, `TEEC_UUID`. OP-TEE's `libteec` implements it | GP licence forbids a copy: title and URL <https://globalplatform.org/specs-library/tee-client-api-specification/> |
| GlobalPlatform, *TEE Internal Core API Specification* (GPD_SPE_010), at the version the pinned optee_os declares in `TEE_CORE_API_MAJOR_VERSION`/`_MINOR_VERSION` | The TA's entry points (`TA_CreateEntryPoint`, `TA_OpenSessionEntryPoint`, `TA_InvokeCommandEntryPoint`, …), `TEE_Param` types, return codes, `TEE_GenerateRandom`, and any crypto or storage the TA uses | Same: title and URL <https://globalplatform.org/specs-library/tee-internal-core-api-specification/> |
| GlobalPlatform, *TEE System Architecture* (GPD_SPE_009) | Terms only (REE, TEE, TA, client) | Same: <https://globalplatform.org/specs-library/tee-system-architecture/> |
| RFC 9562, *Universally Unique IDentifiers (UUIDs)* | The TA's UUID, version 4, and its byte layout in `TEEC_UUID` | IETF: copy to `docs/reference/rfc9562.txt` |

Return codes are GP's. The TA defines no status code of its own.

## What is composed from upstream, and the pin

| Component | Upstream | Role |
|---|---|---|
| OP-TEE `manifest`, `qemu_v8.xml` | <https://github.com/OP-TEE/manifest> | The one pin. A release manifest fixes the revision of every component below |
| OP-TEE `build`, `qemu_v8.mk` | <https://github.com/OP-TEE/build> | Builds the stack and starts QEMU `virt` (`make run`) |
| optee_os | <https://github.com/OP-TEE/optee_os> | Secure OS (`PLATFORM=vexpress-qemu_armv8a`) and the TA dev kit (`out/export-ta_arm64`) the TA builds against |
| optee_client | <https://github.com/OP-TEE/optee_client> | `libteec` and `tee-supplicant` in the guest |
| optee_test | <https://github.com/OP-TEE/optee_test> | `xtest`, upstream's own regression suite; proves the composed stack before our TA is added |
| TF-A, Linux, Buildroot, QEMU, the normal-world boot loader | as the manifest pins them | EL3 monitor, guest kernel with the TEE driver (`/dev/tee0`), guest rootfs, the `virt` machine |

The pin is one OP-TEE release tag, recorded in `mk/optee.mk` with the
manifest's commit, and the GP Internal Core API version that release declares.
Slice 2 sets it to the newest release on the day it lands; this page is updated
in the same PR. A newer release is a PR of its own that re-runs every test
below. Sources are fetched by the target into `OPTEE_CACHE`, outside the
checkout (default `$(HOME)/.cache/trusted-firmware/optee`, one directory per
release), so a clean of this repository never refetches the multi-gigabyte
stack and CI can cache it; a cache inside the checkout is refused. Nothing is
vendored and no upstream file is patched.

**The pin, as slice 2 set it on 2026-10-26:** release `4.11.0` (the newest tag
on the manifest), manifest commit `b95d496b47c6548e3e196adad75e78bde115a18c`,
every repository at the revision `qemu_v8.xml` names; GP Internal Core API
v1.3.1; Google's `repo` tool at `v2.70`
(`46e9866ca0f161604bd45a0c3b7c7887c9415dcb`). Each commit is checked after the
fetch, and a mismatch fails it. `make -s optee-pin` prints the release tag,
which is also CI's cache key for `OPTEE_CACHE`.

Upstream sources are listed in `docs/reference/README.md`, "Not
redistributable" style (title, revision, URL). optee_os
and optee_client are BSD-2-Clause; they are fetched, not copied.

## What this project contributes

| Path | What |
|---|---|
| `optee/ta/` | The TA, in C, built with optee_os's TA dev kit (`TA_DEV_KIT_DIR`). Same preprocessor rule as the firmware: no `#if` in logic. `user_ta_header_defines.h` holds `#define`s only |
| `optee/ta/include/tfw_ta.h` | The UUID and command ids below, GET_INFO's answer and the size bounds, as literals, shared by the TA and the test client |
| `optee/check/` | `tfw-ta-check`, a small C program in the guest that calls the TA through `libteec` and compares each answer to the literal vectors |
| `optee/testdata/vectors.h` | The literal vectors: UUID bytes, command ids, parameter types, expected return codes, the GET_RANDOM and SEAL bounds, and go-xkms's two SEAL/UNSEAL vectors |
| `mk/optee.mk` | The pin and the targets below. Outside the AVR and Cortex-M object lists |

### Targets

| Target | Does |
|---|---|
| `make optee-pin` | Prints the pinned release tag (`make -s optee-pin`), CI's cache key |
| `make optee-tools` | Checks every tool the build needs (list under "CI"), then fetches the pinned release and its toolchains into `OPTEE_CACHE`. A missing tool fails with its name and what to install, then exits non-zero. No skip |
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

## The trusted application

**UUID:** `23751b49-3a76-4e49-b63c-e5853742fa1f` (RFC 9562 version 4, random).
As `TEEC_UUID`: `timeLow` `0x23751b49`, `timeMid` `0x3a76`,
`timeHiAndVersion` `0x4e49`, `clockSeqAndNode`
`{0xb6, 0x3c, 0xe5, 0x85, 0x37, 0x42, 0xfa, 0x1f}`. The UUID never changes; an
incompatible TA would take a new one.

**Session:** login `TEEC_LOGIN_PUBLIC`; open-session parameters all
`TEEC_NONE`. Multi-session, not single-instance. The TA keeps no state across
sessions.

**Commands.** A command id is a 32-bit `commandID`. Ids extend and never
renumber; an id the TA does not know answers `TEE_ERROR_NOT_SUPPORTED`
(`0xFFFF000A`), so an older TA reads a newer command as unrecognised. A wrong
`paramTypes` answers `TEE_ERROR_BAD_PARAMETERS` (`0xFFFF0006`). Slots not
listed are `TEEC_NONE`.

| Id | Name | Param 0 | Param 1 | Param 2 | Returns | Status |
|---|---|---|---|---|---|---|
| `0x00000000` | — | | | | `TEE_ERROR_NOT_SUPPORTED` | reserved, never assigned |
| `0x00000001` | `GET_INFO` | `VALUE_OUTPUT`: `a` = interface version (1), `b` = 0 (flags, reserved) | | | `TEE_SUCCESS` | implemented (#253) |
| `0x00000002` | `GET_RANDOM` | `MEMREF_TEMP_OUTPUT`: 1 to 4096 bytes, filled by `TEE_GenerateRandom` | | | `TEE_SUCCESS`; `TEE_ERROR_BAD_PARAMETERS` for size 0 or above 4096, or no buffer | implemented (#253) |
| `0x00000003` | `SEAL` | `MEMREF_TEMP_INPUT`: plaintext, 0 to 8192 bytes | `MEMREF_TEMP_INPUT`: associated data, must be empty | `MEMREF_TEMP_OUTPUT`: sealed blob, at most 8238 bytes | `TEE_SUCCESS`; `TEE_ERROR_SHORT_BUFFER` (`0xFFFF0010`) with the needed size; `TEE_ERROR_BAD_PARAMETERS`, also for a plaintext above 8192 bytes | implemented (#288) |
| `0x00000004` | `UNSEAL` | `MEMREF_TEMP_INPUT`: sealed blob, at most 8238 bytes | `MEMREF_TEMP_INPUT`: associated data, must be empty | `MEMREF_TEMP_OUTPUT`: plaintext | `TEE_SUCCESS`; `TEE_ERROR_MAC_INVALID` (`0xFFFF3071`) for a tampered blob; `TEE_ERROR_BAD_FORMAT` (`0xFFFF0005`) for a blob that does not parse; `TEE_ERROR_OUT_OF_MEMORY` (`0xFFFF000C`) when the heap cannot hold the working copies; `TEE_ERROR_SHORT_BUFFER` with the needed size; `TEE_ERROR_BAD_PARAMETERS`, also for a blob above 8238 bytes | implemented (#288) |

The parameter type names are the TEE Client API's; the TA sees the matching
`TEE_PARAM_TYPE_*` values of the Internal Core API. `GET_INFO` and `GET_RANDOM`
need no key. `SEAL` and `UNSEAL` implement go-xkms's sealed blob
(`docs/optee-sealed-blob/README.md` at `06ca5ec59`) and design nothing of their
own: the blob is a COSE_Encrypt0 under AES-256-GCM, and its key is HKDF-SHA-256
(RFC 5869, no salt, `info` = the label `go-xkms optee-sealed-blob v1`, a zero
byte and the TA's UUID) over the TA unique key, the
`PTA_SYSTEM_DERIVE_TA_UNIQUE_KEY` output, not the HUK. The HMAC is the Internal
Core API's `TEE_ALG_HMAC_SHA256`. The TA reads its UUID from `gpd.ta.appID`,
draws a fresh 12-byte nonce from `TEE_GenerateRandom` on every `SEAL`, and wipes
the key on every path. The associated data (param 1) must be empty, because
go-xkms's format has no field for it and data a caller believes is bound would
not be; a non-empty one answers `TEE_ERROR_BAD_PARAMETERS`. The TA bounds
the plaintext at 8192 bytes (`TFW_TA_SEAL_MAX`, #321), so
that `UNSEAL`, which holds a private copy of the blob and a private plaintext
scratch, opens every blob `SEAL` returns within the TA's 32 KiB heap. The set itself is
confirmed with go-enclave#206 (seam, below).

`SEAL` and `UNSEAL`'s vectors in `optee/testdata/vectors.h` are go-xkms's at
`06ca5ec59`, keyed by the TA unique key, not the HUK.

Every row of this table becomes a literal in `optee/testdata/vectors.h`. A
failure there is an interface break, not a test to update.

## The vault trusted application

Row `optee-vault-ta` (#1389) is a second TA, for go-enclave #549. This is its
interface and its TA, `optee/vault/`, built and installed in the guest by
`make optee-qemu` and checked there by `tfw-ta-check` (slice 4). The header is
`optee/ta/include/tfw_vault_ta.h`, and `test/unit/test_optee_vault_ta.c` holds
every literal in it to `optee/testdata/vault_vectors.h`.

**Status: built** (#1389, PR #1424). The CI job
`OP-TEE stack [optee-tools, optee-qemu]` builds the vault TA into the guest,
and `OP-TEE [optee-qemu, integration-test-optee]` proves it there: the job
fails unless every `tfw-ta-check: ok vault-<case>` line below and
`tfw-ta-check: vault PASS, 11 of 11 passed` are in the guest's log. On the
host, `test_optee_vault_ta` (`make host-test`) runs the access rules, the
TA's entry points and the check's cases. go-enclave #549 pins interface
version 1 at the trusted-firmware tag named in the seam table below. The row
`optee-vault-ta` stays in progress, backendtest pending, until go-enclave #549
runs its `backendtest` against the vault; then it flips to shipped.

**Kernel:** the client binding needs Linux 5.8 or later in the normal world:
the TEE driver's group login support, which fills in the identity the TA binds each item to. The driver has no application logins, so `TEEC_LOGIN_GROUP` is the only accepted login a Linux client can use.

**Handles are never reused** while the TA instance lives, by construction: each
handle carries a 64-bit serial that the instance counts up and never resets, so
no two handles it draws are the same, and no list of old handles is kept. A
wiped item (`WIPE` or `MAINT_WIPE_ALL`) is freed at once, its handle answers
`TEE_ERROR_ITEM_NOT_FOUND` from then on, and there is no cap on how many handles
an instance draws: only the heap bounds what is held.

**Version:** `GET_INFO` answers interface version 1, flags 0.

**UUID:** `5d6a0cd6-896f-4bf2-853c-320dfd1fd741` (RFC 9562 version 4, random).
As `TEEC_UUID`: `timeLow` `0x5d6a0cd6`, `timeMid` `0x896f`,
`timeHiAndVersion` `0x4bf2`, `clockSeqAndNode`
`{0x85, 0x3c, 0x32, 0x0d, 0xfd, 0x1f, 0xd7, 0x41}`. It never changes; an
incompatible TA would take a new one.

**Access model** (owner decision, ruling 1876, item 491). Items belong to the
client that stored them, handles are unguessable, and a privileged maintenance
identity has its own command set. The rules live in
`optee/vault/tfw_vault_core.c`, which the TA wraps and the focused test drives.

- **Login.** A session opens only with `TEEC_LOGIN_GROUP` (`0x2`),
  `TEEC_LOGIN_APPLICATION` (`0x4`), `TEEC_LOGIN_USER_APPLICATION` (`0x5`) or
  `TEEC_LOGIN_GROUP_APPLICATION` (`0x6`). `TEEC_LOGIN_PUBLIC`, `TEEC_LOGIN_USER`
  and any other login answer `TEE_ERROR_ACCESS_DENIED` (`0xFFFF0001`).
- **Binding.** An item is bound to the client identity OP-TEE reports for the
  session that stored it (`gpd.client.identity`: login and UUID). The same
  client in another session sees it; a client with another login or UUID does
  not.
- **Handles.** A handle is 16 bytes: 8 from the TA's random source, so it
  cannot be guessed, then the instance's 64-bit serial (big-endian), so it is
  unique. When the serial is spent, `STORE` answers `TEE_ERROR_GENERIC` and keeps nothing. `TEE_GenerateRandom` returns no status, so the TA has no answer for a failed source. The serial is visible, so a client can tell how many `STORE`s all
  clients together have made since boot; the handle stays unguessable.
- **Own items only.** `FETCH`, `WIPE` and `LIST` act on the caller's own items.
  Another client's handle answers `TEE_ERROR_ITEM_NOT_FOUND`, exactly as one
  never handed out, so a caller cannot tell the two apart.
- **Maintenance.** One maintenance identity (login and UUID) is fixed at the
  TA's build. It alone may call `MAINT_STATS` and `MAINT_WIPE_ALL`; any other
  caller gets `TEE_ERROR_ACCESS_DENIED`. The set counts and wipes. It never
  reads an item, and its ordinary commands see only its own items.

**Session:** one of the logins above; open-session parameters all
`TEEC_NONE`, anything else answers `TEE_ERROR_BAD_PARAMETERS`. One instance,
kept alive across sessions, so a handle from one session works in the next
session of the same client.

**Commands.** Ids, the unknown-id and wrong-`paramTypes` answers, and unlisted
slots are as for the first TA above. `paramTypes` is given as the literal the
header defines. A handle is a 16-byte `MEMREF_TEMP_INPUT`; any other size
answers `TEE_ERROR_BAD_PARAMETERS`.

| Id | Name | `paramTypes` | Param 0 | Param 1 | Status |
|---|---|---|---|---|---|
| `0x00000000` | — | | | | reserved, never assigned |
| `0x00000001` | `GET_INFO` | `0x00000002` | `VALUE_OUTPUT`: `a` = version (1), `b` = 0 | | `TEE_SUCCESS` |
| `0x00000002` | `STORE` | `0x00000065` | `MEMREF_TEMP_INPUT`: the bytes, 1 to 4096 | `MEMREF_TEMP_OUTPUT`: the 16-byte handle | `TEE_SUCCESS`; `TEE_ERROR_OUT_OF_MEMORY` (`0xFFFF000C`) when the item does not fit the heap; `TEE_ERROR_GENERIC` (`0xFFFF0000`) when the 64-bit handle serial is spent (2^64 - 1 handles, never in practice), keeping nothing; `TEE_ERROR_BAD_PARAMETERS` for size 0 or above 4096 |
| `0x00000003` | `FETCH` | `0x00000065` | `MEMREF_TEMP_INPUT`: the handle | `MEMREF_TEMP_OUTPUT`: the bytes; its size becomes the item's length | `TEE_SUCCESS`; `TEE_ERROR_SHORT_BUFFER` (`0xFFFF0010`) with the needed size and nothing copied; `TEE_ERROR_ITEM_NOT_FOUND` (`0xFFFF0008`) for a handle not the caller's |
| `0x00000004` | `WIPE` | `0x00000005` | `MEMREF_TEMP_INPUT`: the handle | | `TEE_SUCCESS`; `TEE_ERROR_ITEM_NOT_FOUND` for a handle not the caller's |
| `0x00000005` | `LIST` | `0x00000006` | `MEMREF_TEMP_OUTPUT`: the caller's handles, 16 bytes each, in no set order; its size becomes 16 times the count | | `TEE_SUCCESS`; `TEE_ERROR_SHORT_BUFFER` with the needed size |
| `0x00000101` | `MAINT_STATS` | `0x00000002` | `VALUE_OUTPUT`: `a` = items held, `b` = bytes held, all clients | | `TEE_SUCCESS`; `TEE_ERROR_ACCESS_DENIED` to any but the maintenance identity |
| `0x00000102` | `MAINT_WIPE_ALL` | `0x00000002` | `VALUE_OUTPUT`: `a` = items wiped, `b` = 0 | | `TEE_SUCCESS`; `TEE_ERROR_ACCESS_DENIED` to any but the maintenance identity |

**An item's lifecycle.** *Store:* `STORE` copies the bytes into the TA's heap
in secure-world RAM, never REE FS or RPMB, all or nothing: a store that does
not fit keeps nothing. The heap is set at build time (`TA_DATA_SIZE`), so how
many items fit is a size, not a count. *Open:* the handle `STORE` answers names
the item for its owner. *Use:* `FETCH` copies the bytes out, as often as asked.
*Close:* `WIPE` zeroes the bytes and the handle and frees the memory at once;
the handle is never drawn again while the instance lives, so a later `FETCH`
or `WIPE` of it answers `TEE_ERROR_ITEM_NOT_FOUND`. `MAINT_WIPE_ALL` drops
every item the same way; a reboot ends the instance and every item with it.

The vault holds no key, does no key operation and no attestation: it stores
bytes and gives them back.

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
         ├─ secure world: TF-A → OP-TEE OS → our TA (UUID above)
         └─ normal world: Linux, /dev/tee0, tee-supplicant
             └─ backendtest (linux/arm64) → go-enclave arm-trustzone backend
                 → libteec (TEE Client API) → TEEC_InvokeCommand → TA
```

go-enclave cross-builds `backendtest` for `linux/arm64`. How its backend binds
`libteec` (cgo against the guest's `libteec.so`, or another route it owns) is
go-enclave's choice; the TA only sees GP calls.

| Test | Owner | Runs where |
|---|---|---|
| `xtest` smoke subset: the composed stack works | upstream OP-TEE; we only run it | here, `make integration-test-optee` |
| `tfw-ta-check`: each command against the literal vectors, including unknown id and bad parameters; SEAL and UNSEAL on the device's own TA unique key: a round trip, a fresh nonce per SEAL, `TEE_ERROR_MAC_INVALID` for a flipped ciphertext byte, `TEE_ERROR_SHORT_BUFFER` with the size needed, and `TEE_ERROR_BAD_PARAMETERS` for wrong types | this project | here, `make integration-test-optee` |
| `test_optee_ta`: the TA's entry points and dispatch against the vectors, and `tfw-ta-check` against the TA and every broken answer, over host doubles of the GP headers (`test/mock/gp/`, `test/mock/gp_bridge.c`) | this project | here, `make host-test` and `make coverage` |
| `tfw-ta-check`'s vault cases (table above) | this project | here, `make integration-test-optee` |
| `test_optee_vault_ta`: the access rules, the vault TA's entry points, out of memory under a bounded host heap, and `tfw-ta-check`'s vault cases against the TA and broken answers | this project | here, `make host-test` and `make coverage` |
| `backendtest` on `arm-trustzone`: the enclave contract | go-enclave | go-enclave's CI, calling `make optee-run` at a trusted-firmware tag (open question 4) |

This project runs no go-enclave code in its own gate, and go-enclave writes no
test of the TA's internals.

## CI

The lane image has none of these; the CI job needs them all.

| Need | Why |
|---|---|
| `repo` (Google's tool) and `git` | fetch the pinned manifest |
| aarch64 and arm (32-bit) GNU cross toolchains, as the pinned `build` asks (`make toolchains` there fetches them) | optee_os, TF-A, Linux, the TA and `tfw-ta-check` |
| The host packages `mk/optee.mk` checks, by Debian package: `git`, `curl`, `python3`, `build-essential`, `patch`, `perl`, `file`, `bzip2`, `xz-utils`, `unzip`, `rsync`, `wget`, `cpio`, `bc`, `bison`, `flex`, `device-tree-compiler`, `ninja-build`, `pkg-config`; the libraries `libglib2.0-dev`, `libpixman-1-dev`, `libslirp-dev`, `libgnutls28-dev` for QEMU and `libssl-dev` for U-Boot's host tools; `python3-cryptography` and `python3-pyelftools` for TA signing; `python3-venv` (ensurepip) for QEMU's configure | build the stack and QEMU |
| Several GB of disk and a build of tens of minutes, once per pin | the full stack, Linux and Buildroot included; cached by pin (open question 6) |

The QEMU binary is the one the manifest builds, not a distribution package, so
the pin covers it. When a tool is missing, `make optee-tools` names it and the
install step, and the job fails. A test that cannot run is a failure.

## Seam to go-enclave#206

| go-enclave needs | This project provides | Where |
|---|---|---|
| A TA to call | the TA, UUID and command table above | slice 3, written: `optee/ta/`; tests `test_optee_ta` (host) and `tfw-ta-check` in `make integration-test-optee` (guest, green in main's CI run 138) |
| A secure world on QEMU `virt` | `make optee-run`, with `OPTEE_SHARE` and `OPTEE_GUEST_CMD` | slices 2 and 3 |
| A stable contract | the UUID and literal vectors; ids extend, never renumber | slice 3, written: `optee/testdata/vectors.h`, pinned by `test_optee_ta` and `scripts/test_optee_mk.py` (`OpteeTa`) |
| A version to pin | a trusted-firmware tag that carries the target; for the vault TA (go-enclave #549), interface version 1 (`TFW_VAULT_TA_INTERFACE_VERSION` in `optee/ta/include/tfw_vault_ta.h`), at the first trusted-firmware release tag after #1424 merges, which carries the header, the vault TA and `make optee-run` | slice 4; the vault: #1389. The tag is cut by the release process |

Before slice 3 starts, go-enclave#206 confirms the command set, or names what
its software-only slice calls instead. A command go-enclave needs that is not in
the table is added here, with the next free id, before it is implemented on
either side.

## Slices

One PR each.

1. **Design** (this page, #253): the row's design, its SPEC link and the
   standards to file.
2. **Pin and boot:** `mk/optee.mk` with the release pin, `make optee-tools`,
   `make optee-qemu`, `make optee-run`; `xtest`'s smoke subset passes on QEMU
   `virt`. The GP specifications and the upstream sources are entered in
   `docs/reference/README.md`, RFC 9562 is copied there.
3. **The TA, v1** (done): `optee/ta/` with `GET_INFO` and `GET_RANDOM`,
   `optee/testdata/vectors.h`, `tfw-ta-check`, and
   `make integration-test-optee`.
4. **CI and the hand-off:** the CI job with the toolchain and the cached stack,
   running `make integration-test-optee`; the tag go-enclave pins; this page's
   status to the built state. The CI jobs and this page are done; `v0.5.2-alpha` carries
   the target and the vault TA. The never-reused handle guarantee (the 64-bit
   handle serial) is newer than that tag.
5. **`SEAL` and `UNSEAL`** (#288, done): go-xkms's blob format and key
   derivation, their vectors, and HKDF-SHA-256 over the GP HMAC.

## Open questions for the owner

1. **Keys in the TA.** Does any key ever live in the TA (a sealing key in OP-TEE
   secure storage, or one derived from OP-TEE's hardware unique key; signing
   keys)? On QEMU the hardware unique key is a fixed test value, so nothing
   sealed there is secret. If keys may live there, who owns them alongside
   go-xkms, and does go-enclave or this project define the blob? Answered for
   the sealed blob by owner item 177, option (a), and
   shipped in #288: go-xkms defines the blob, and the TA holds no stored key,
   only one derived on each call from the TA unique key. Still open for signing
   keys and anything stored in secure storage.
2. **TA signing key.** OP-TEE verifies a TA's signature at load. On QEMU,
   upstream's development key is used. For any image beyond QEMU, is the TA
   signed by go-xkms (this project holds no private key)?
3. **Who owns the TA's command set.** This page proposes it and go-enclave
   confirms it. Should go-enclave instead define the operations and this
   project only implement them?
4. **Where `backendtest` runs.** Proposed: go-enclave's CI calls `make
   optee-run` at a pinned trusted-firmware tag. The alternative is this
   project's CI running a pinned go-enclave `backendtest`, which puts a
   go-enclave dependency in this gate.
5. **Hardware.** Does the row ever leave QEMU, for example to the i.MX 95's
   Cortex-A55 cluster? Not in scope until ruled.
6. **CI cost.** Build the stack in the job with a cache keyed on the pin, or
   publish a CI image with the pinned stack prebuilt (a spend decision).
