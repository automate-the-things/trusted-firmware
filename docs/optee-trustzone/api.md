# OP-TEE on QEMU `virt` — API

> **Status: NORMATIVE** · Issue: [#253](../../../../issues/253) · SPEC row:
> `optee-trustzone` (in progress, #430) · Scope: trusted-firmware; go-enclave (seam only,
> [go-enclave#206](../../../../../go-enclave/issues/206)) · Last verified: 2026-12-24
> Conflicts with this document are defects. Fix them here first.

The interfaces of this project's two trusted applications, as the normal world
calls them through the GlobalPlatform TEE Client API. The standards and the seam
to go-enclave are in [architecture.md](architecture.md); the tests that hold
these tables are in [engineering.md](engineering.md).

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
confirmed with go-enclave#206 ([seam](architecture.md#seam-to-go-enclave206)).

`SEAL` and `UNSEAL`'s vectors in `optee/testdata/vectors.h` are go-xkms's at
`06ca5ec59`, keyed by the TA unique key, not the HUK.

Every row of this table becomes a literal in `optee/testdata/vectors.h`. A
failure there is an interface break, not a test to update.

## The vault trusted application

Row `optee-vault-ta` (#1389) is a second TA, for go-enclave #549. This is its
interface and its TA, `optee/vault/`, built and installed in the guest by
`make optee-qemu` and checked there by `tfw-ta-check`. The header is
`optee/ta/include/tfw_vault_ta.h`, and `test/unit/test_optee_vault_ta.c` holds
every literal in it to `optee/testdata/vault_vectors.h`. Its status and the
cases the guest runs are in
[engineering.md](engineering.md#the-vault-in-the-guest).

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

**Access model** (an owner decision). Items belong to the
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
  unique. When the serial is spent, `STORE` answers `TEE_ERROR_GENERIC` and keeps nothing. `TEE_GenerateRandom` returns no status: when the source fails, it panics the TA, which ends the instance and every item it holds. The serial is visible, so a client can tell how many `STORE`s all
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
session of the same client, also when no session was open in between.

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
every item the same way; a reboot or a panic of the TA ends the instance and
every item with it.

The vault holds no key, does no key operation and no attestation: it stores
bytes and gives them back.
