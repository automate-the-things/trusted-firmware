# OP-TEE on QEMU `virt` — architecture

> **Status: BUILT** · Issue: [#253](../../../../issues/253) · SPEC row:
> `optee-trustzone` (in progress, #430) · Scope: trusted-firmware; go-enclave (seam only,
> [go-enclave#206](../../../../../go-enclave/issues/206)) · Last verified: 2026-12-23
> Conflicts with this document are defects. Fix them here first.

go-enclave's `arm-trustzone` backend (go-enclave#206) runs on the host side of
Arm TrustZone-A and talks to a trusted application (TA) through the
GlobalPlatform TEE Client API. Its software-only slice needs OP-TEE running on
QEMU `virt` with that TA loaded, so the backend passes go-enclave's
`backendtest`. No hardware is involved. This project contributes the TA and one
`make` target that builds and boots the stack with it. Everything else is
upstream OP-TEE, composed and pinned. The enclave abstraction, its Go API and
`backendtest` are go-enclave's (L1); this project reimplements none of it (L2).

The TAs' interfaces are in [api.md](api.md); what is proven, the targets, the
tests, CI and the slices are in [engineering.md](engineering.md).

## Boundary

| In this row | Not in this row |
|---|---|
| TrustZone-A on Armv8-A: TF-A at EL3, OP-TEE OS at S-EL1, the TA at S-EL0, Linux in the normal world | TrustZone-M on Armv8-M (rows `stm32h5`, `nrf54l15`; [`../cortex-m/adr-trust-model-vs-tf-m.md`](../cortex-m/adr-trust-model-vs-tf-m.md), #15). No source, header or build rule is shared with the Cortex-M port or TF-M |
| QEMU `virt` (aarch64) only | Any board. The i.MX 95's Cortex-A55 cluster is not in row `imx95`, which is the M7 only ([open question 5](#open-questions-for-the-owner)) |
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
A newer release is a PR of its own that re-runs every test in
[engineering.md](engineering.md#how-go-enclaves-backendtest-reaches-the-ta),
and these pages are updated in the same PR. Sources are fetched by the target
into `OPTEE_CACHE`, outside the checkout (default
`$(HOME)/.cache/trusted-firmware/optee`, one directory per release), so a clean
of this repository never refetches the multi-gigabyte stack and CI can cache
it; a cache inside the checkout is refused. Nothing is vendored and no upstream
file is patched.

**The pin:** release `4.11.0` (the newest tag on the manifest when slice 2 set
it), manifest commit `b95d496b47c6548e3e196adad75e78bde115a18c`, every
repository at the revision `qemu_v8.xml` names; GP Internal Core API v1.3.1;
Google's `repo` tool at `v2.70` (`46e9866ca0f161604bd45a0c3b7c7887c9415dcb`).
Each commit is checked after the fetch, and a mismatch fails it.
`make -s optee-pin` prints the release tag. CI's cache key for `OPTEE_CACHE` is
`optee-` and what `make -s optee-stack-key` prints: the release and a hash of
every pin and build flag the stack build reads, so a change to any of them
misses and builds the stack again.

Upstream sources are listed in `docs/reference/README.md`, "Not
redistributable" style (title, revision, URL). optee_os
and optee_client are BSD-2-Clause; they are fetched, not copied.

## Seam to go-enclave#206

| go-enclave needs | This project provides | Where |
|---|---|---|
| A TA to call | the TA, UUID and command table in [api.md](api.md#the-trusted-application) | slice 3, written: `optee/ta/`; tests `test_optee_ta` (host) and `tfw-ta-check` in `make integration-test-optee` (guest, green in main's CI run 138) |
| A secure world on QEMU `virt` | `make optee-run`, with `OPTEE_SHARE` and `OPTEE_GUEST_CMD` | slices 2 and 3 |
| A stable contract | the UUID and literal vectors; ids extend, never renumber | slice 3, written: `optee/testdata/vectors.h`, pinned by `test_optee_ta` and `scripts/test_optee_mk.py` (`OpteeTa`) |
| A version to pin | a trusted-firmware tag that carries the target; for the vault TA (go-enclave #549), interface version 1 (`TFW_VAULT_TA_INTERFACE_VERSION` in `optee/ta/include/tfw_vault_ta.h`), at the first trusted-firmware release tag after #1424 merges, which carries the header, the vault TA and `make optee-run` | slice 4; the vault: #1389. The tag is cut by the release process |

Before slice 3 starts, go-enclave#206 confirms the command set, or names what
its software-only slice calls instead. A command go-enclave needs that is not in
the table is added to [api.md](api.md#the-trusted-application), with the next
free id, before it is implemented on either side.

## Open questions for the owner

1. **Keys in the TA.** Does any key ever live in the TA (a sealing key in OP-TEE
   secure storage, or one derived from OP-TEE's hardware unique key; signing
   keys)? On QEMU the hardware unique key is a fixed test value, so nothing
   sealed there is secret. If keys may live there, who owns them alongside
   go-xkms, and does go-enclave or this project define the blob? Answered for
   the sealed blob, and shipped in #288: go-xkms defines the blob, and the TA
   holds no stored key, only one derived on each call from the TA unique key.
   Waits for the owner: may a second trusted application, beside the vault,
   use a key of go-xkms inside the secure world and return only the
   signature, for go-xkms alone? Until then no trusted application of this
   project signs, and none keeps anything in secure storage.
2. **TA signing key.** OP-TEE verifies a TA's signature at load. On QEMU,
   upstream's development key is used. For any image beyond QEMU, is the TA
   signed by go-xkms (this project holds no private key)?
3. **Who owns the TA's command set.** [api.md](api.md#the-trusted-application)
   proposes it and go-enclave confirms it. Should go-enclave instead define the
   operations and this project only implement them?
4. **Where `backendtest` runs.** Proposed: go-enclave's CI calls `make
   optee-run` at a pinned trusted-firmware tag. The alternative is this
   project's CI running a pinned go-enclave `backendtest`, which puts a
   go-enclave dependency in this gate.
5. **Hardware.** Does the row ever leave QEMU, for example to the i.MX 95's
   Cortex-A55 cluster? Not in scope until ruled.
6. **CI cost.** Build the stack in the job with a cache keyed on the pin, or
   publish a CI image with the pinned stack prebuilt (a spend decision).
