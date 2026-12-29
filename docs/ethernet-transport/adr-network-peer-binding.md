# ADR: network peer binding

> **Status: NORMATIVE** · Scope: trusted-firmware (device and `sdk/go`) · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

Decision: **ACCEPTED**. Issues: #232, #233.

Both decisions are B; each keeps the alternatives that were weighed. Both
are built: decision 1 in `src/core/ota_stage.c`, decision 2 in
`src/caps/storage.c`. The sizes in the option tables are the estimates the
choice was made on; the measured images are in
[engineering.md](engineering.md#flash-and-ram).

## The question

The specification left two gaps open.

- **#232.** The connected network peer can send `OTA_BEGIN`, `OTA_DATA`,
  `OTA_END` and `OTA_STATUS` (`0x68`–`0x6B`) and nothing checks who it is. The
  auth session lives on serial
  ([OTA ADR, decision 8](../ota/adr-ota-image-format-and-trust.md#8-wire-commands--accepted-status-code-rbac-ethernet-proposed-ids-and-layouts),
  and [decision 2](adr-wire-protocol-over-w5x00.md#2-allow-list) of the
  W5x00 ADR).
- **#233.** A serial `EEPROM_WRITE` to the network block changes the device's
  peer and addressing, and the next connection attempt uses it, with no reset
  ([decision 3](adr-wire-protocol-over-w5x00.md#3-addressing) of the W5x00
  ADR).

This ADR decides what, if anything, binds each of those to a party the device
has reason to trust: the stager to the network peer, and the network block to
the serial host.

No standard covers either. The SUIT manifest draft pinned in
[`docs/reference/`](../reference/draft-ietf-suit-manifest-38.txt) requires a
manifest to be authenticated before its contents are used (REQ.SEC.AUTHENTIC,
line 3895 there). The image trailer and `OTA_AUTH` meet that before anything
runs (below). Neither SUIT nor RFC 9019 says who may write the staging area
before that check, and RFC 9124 is not in `docs/reference/`. The constraints
are the project's: status codes and command ids extend and never renumber,
the HAL links at link time, and preprocessor conditionals stay in
[the four places](../device-capabilities/architecture.md#preprocessor-conditionals-are-confined-to-four-places).

## Context

### What the code does

- **The Ethernet check admits a fixed list and nothing checks who the peer
  is.** `tfw_link_admits` (`src/proto/link_eth.c`) returns 1 for every command
  on serial, and on Ethernet for what `tfw_link_eth_allows`
  (`src/proto/link_eth.h`) lists: the five enrolment and attestation ids, the
  four staging ids `0x68`–`0x6B`, and `OTA_ACTIVATE`, `OTA_CONFIRM` and
  `OTA_AUTH` (`0x6D`–`0x6F`); `OTA_INFO` (`0x6C`) is serial only. The
  transport calls it before dispatch and answers `TFW_ERR_UNKNOWN_CMD` (4) for
  anything else (`src/proto/transport.c:73-80`). An `OTA_AUTH` is held only by
  the connection that sent it (`tfw_link_new_conn`, `src/proto/transport.c:68`);
  the staging ids need none
  ([OTA engineering](../ota/engineering.md#ota_activate-and-ota_confirm-over-tcp)).
- **The dispatch table carries no auth flag.** An entry is
  `TFW_CMD_ENTRY(id, NAME, handler, min, max)` (`src/core/commands.def:8`, the
  `EEPROM_WRITE` row at `:76`). `tfw_storage_cmd_write`
  (`src/caps/storage.c:98-138`) checks the range and `boot_owned` (`:60-65`),
  which covers the reserved region below `TFW_NETCFG_ADDR` and any range a
  board declares beside it. Reads of the boot-owned region are gated
  (`:84-89`). The network block is `TFW_NETCFG_ADDR` for `TFW_NETCFG_LEN`
  bytes (`include/tfw/eth.h:36-37`), at 0x140, the first bytes past the
  reserved region (`TFW_BOOT_EE_LEN`). Without decision 2,
  a write to it passes every check; decision 2 adds the gate (`:119-132`).
- **The link reloads the block at every connection attempt**
  (`src/proto/link_eth.c:76`). That is why a new block takes effect with no
  reset.
- **The auth session is linked per image, not per tier**
  (`mk/firmware.mk:210-308`).
  - `CRYPTO=atecc608a` and `optiga` link `src/core/auth_session.c`, unless the
    board's profile turns the session off. The ATmega328P's does
    (`TFW_FEATURE_AUTH_SESSION` 0, `boards/atmega328p/board_profile.h:79`).
  - `CRYPTO=auto`, the ATmega2560's default, links `auth_session.c` and
    `src/core/auth_session_auto.c`, which gates only when the element is the
    tier in use (`src/core/auth_session_auto.c:22-28`).
  - An architecture tier links `auth_session.c` where the board turns it on
    (`BOARD_FEATURES_ON += AUTH_SESSION`: the ESP32-P4 PoE board on
    `hmac-p256`).
  - Every other image, the soft tier, `CRYPTO=none` and the ATmega328P's
    element image among them, links `src/core/auth_session_none.c`, whose gate
    always answers `TFW_OK`.

  Below, "with the session" means an image that links `auth_session.c` and,
  under `auto`, runs on the element. There a session opens only against the operator public key,
  which lives in the reserved region (`src/core/auth_session.c:61-116`).
  The 328P builds the element tier only (`boards/atmega328p/profile.mk`
  refuses `CRYPTO=soft`), so its Ethernet rows are element-tier images
  without the session
  ([engineering.md](engineering.md#matrix)).
- **`OTA_BEGIN` erases.** `tfw_stage_cmd_begin`
  (`src/core/ota_stage.c:132-179`) bounds the length, probes the store, erases
  the MARK sector (`:170`) and calls `tfw_ota_prev_backup` (`:172`). In an
  image that links `src/core/ota_prev.c`, that erases and rewrites an
  application-sized region of the store (`src/core/ota_prev.c:21-35`); the
  2560 (`BOOT_AB=1`) and the 328P (`OTA_NO_PREV=1`) link
  `src/core/ota_prev_none.c` instead. All of it runs inside one dispatch. The
  OTA ADR lists "begin while an image is pending" among the cases
  `TFW_ERR_BAD_STATE` (19) answers
  ([OTA ADR](../ota/adr-ota-image-format-and-trust.md), decision 8). Without
  decision 1, `tfw_stage_cmd_begin` checks no state before it erases;
  decision 1 adds the checks ahead of the erase (`:142-154`).
- **An Ethernet image with a store stages by default** (`mk/firmware.mk:348`).
  The 2560, the 328P and the 32U4 each name `OTA_STORE := spi_nor`.

### What tfw-boot still checks on a staged image

Nothing the network peer sends can run unless all of the following pass.
`take` (`boot/boot_stage.c:191-272`) needs the MARK, which only `OTA_ACTIVATE`
writes. On every tier and link `OTA_ACTIVATE` needs a held `OTA_AUTH`
signature, and on an image with the session a session as well
(`src/core/ota_activate.c:51-59`); over Ethernet the `OTA_AUTH` must come from
the same connection. A session opens on serial only (`0x61` and `0x62` are not
on the Ethernet list), so on such an image `OTA_ACTIVATE` over W5x00 TCP answers
`TFW_ERR_AUTH_REQUIRED`; on the ATmega328P the held `OTA_AUTH` is enough. Before a byte of the running image is replaced, `take`
checks (`:234-257`):

- the trailer parses;
- the board binding;
- the rollback floor;
- the image length;
- the measurement, against both the trailer and the MARK's hash;
- the row key's COSE activation signature over that hash and version
  (`authorized`, `:165-189`). A refused signature answers
  `TFW_ERR_AUTH_REQUIRED`.

So the network peer cannot make the device run an image. It can only affect
what sits in the store, and when.

### The threat

| Reach | Who | What they can cause without these decisions |
|---|---|---|
| Serial | Whoever holds the USB or UART: the bench host, or someone with physical access | On the soft tier, everything. On the element tier, everything not behind `OTA_AUTH` or, on an image that links it, the session, including a rewrite of the network block (#233) |
| Network | Whoever answers the device's outbound connection to the provisioned endpoint IP and port. That is the endpoint itself, or anyone on the path: the link carries no TLS, and the device's evidence does not depend on it ([W5x00 ADR](adr-wire-protocol-over-w5x00.md#context)). With the DHCP flag set, a rogue DHCP server that supplies the gateway puts itself on the path | `0x68`–`0x6B` with no further check (#232) |

What each can cause:

- **Storage wear (#232).** Each `OTA_BEGIN` erases one MARK sector and, where
  `ota_prev.c` is linked, an application-sized span of the store. `OTA_DATA`
  then erases the stage sectors it reaches. A peer that loops `OTA_BEGIN`, or
  `OTA_BEGIN` with one `OTA_DATA`, spends the store's erase endurance with
  nothing to show for it. A typical SPI NOR is rated around 10⁵ cycles per
  sector, so an hours-long loop wears the store out.
- **A denied update (#232).** An `OTA_BEGIN` after `OTA_ACTIVATE` mode 0 (next
  reset) erases the MARK, and the next reset installs nothing. An `OTA_BEGIN`
  after the control plane's `OTA_END` drops a `VERIFIED` stage, and
  `OTA_ACTIVATE` then answers `TFW_ERR_BAD_STATE`.
- **Serial starvation (#232).** The erase and the backup run inside the
  dispatch. The transport is stop-and-wait, so serial waits through each one.
- **A redirect (#233).** A new endpoint IP and port, or a new gateway, points
  the device at another server from the next attempt on. The redirect outlasts
  the serial session. The rightful endpoint loses the device, and the new one
  gets the staging channel above. It also gets an attestation oracle, though
  the serial holder could already reach that oracle directly: the evidence is
  bound to whichever nonce it is asked for.

An on-path network attacker can always deny service by dropping the
connection. What it must not be able to do is destroy hardware, or undo
something an authorised party did. On the element tier, a serial holder
without the operator key must not be able to plant an effect that persists
after the serial cable is gone. The ATmega328P does not meet that last
requirement: its element image has no session (decision 2).

## Decisions

### 1. #232: bound the stager — B, ACCEPTED

| Option | What it closes | Wire | Size, ATmega2560 | Size, ATmega328P |
|---|---|---|---|---|
| A. Accept and document | nothing | none | 0 | 0 |
| **B. Bound the stager (chosen)** | the denied update after `OTA_ACTIVATE`; wear, bounded per boot | none new: `TFW_ERR_BAD_STATE` (19), which already exists, from `OTA_BEGIN` in two more cases | RAM 1 B; flash ≈ 30–50 B | the same ≈ 30–50 B |
| C. An authorised stage: `OTA_BEGIN` needs a held `OTA_AUTH` signature over a stage message | every effect, for a peer without the row key | `0x6F` added to the allow-list (reopens the allow-list decision); a new COSE context for the stage message; a device nonce against replay, as a new reply field or command id. All extensions | element: the verify is the element's, ≈ 150–250 B; soft: a P-256 verify in the application beside uECC's sign, ≈ 0.5–1 KB | the soft tier has an HMAC identity and no asymmetric verify in the application, so several KB, which does not fit |
| D. The session over Ethernet: `0x61`/`0x62` admitted, `OTA_BEGIN` gated on `tfw_auth_gate()`, the session ending with its connection (OTA ADR open question 8) | every effect, on the element tier only | two ids added to the allow-list (reopens the allow-list decision) | ≈ 20–40 B; RAM 0 | closes nothing: the 328P links no auth session (`TFW_FEATURE_AUTH_SESSION` 0), so its gate is the permissive stub |
| E. Rate-limit `OTA_BEGIN` by time | the wear rate, not its total | none new | RAM 4 B (a deadline); flash ≈ 30 B | as B |

**B** is chosen. It makes `OTA_BEGIN` answer `TFW_ERR_BAD_STATE`, before it erases
anything:

1. **while an activation is pending**: from a successful `OTA_ACTIVATE` mode 0
   until reset. This is the OTA ADR's own "begin while an image is pending",
   which `src/core/ota_stage.c` enforces. Mode 1 resets at once, so it needs
   nothing.
2. **once `TFW_OTA_BEGIN_BUDGET` stages have been opened since reset with no
   `OTA_ACTIVATE` between them.** The budget is `TFW_OTA_BEGIN_BUDGET`
   (`include/tfw/config.h`), 4 by default; a board may set its own.
   A successful `OTA_ACTIVATE` refills it.

A transfer that drops resumes from `OTA_STATUS` and `OTA_DATA` at the offset
the device reports. That spends no `OTA_BEGIN`, so a rightful control plane
needs one per image. A peer that spends the budget denies updates until the
next reset. That is no more than an on-path attacker can do already, and it
trades unbounded wear for that bounded denial. Serial is not exempt. The
serial holder can `RESET`, which refills the budget, and an exemption would
need the stager to know the link, which it does not.

The count is one byte of RAM in the stager. The pending case needs no state
of its own: `tfw_stage_install_pending()`, which `src/core/ota_activate.c`
also calls, reads it from the stager's state and the MARK in the store. An
image without the stager links `src/core/ota_stage_none.c` instead.

B also removes the starvation from repeated `OTA_BEGIN`s, because the refused
ones erase nothing. It does not remove the starvation inside the one that is
admitted.

**Rejected.** A closes nothing. C closes everything, but it reopens the
decision that the OTA ADR adds `0x68`–`0x6B` to the list and no more.
It needs a new
signed message and a nonce exchange, and it does not fit the 328P's soft tier.
It is not built ([question 3](#decisions-and-open-questions)). D
reopens the same decision and is a no-op on the soft tier. E bounds the rate but
not the total: a year at one `OTA_BEGIN` a minute is over 5 × 10⁵ erases.
`0x6F` is on the list today as `OTA_AUTH`, the authorization of an activation
([context](#what-the-code-does)), so C would need a message and a nonce for
staging, not that id.

### 2. #233: gate the network block on the session — B, ACCEPTED

| Option | What it closes | Wire | Size, ATmega2560 | Size, ATmega328P |
|---|---|---|---|---|
| A. Accept and document: "anyone holding the serial port already owns the device" | nothing | none | 0 | 0 |
| **B. A write overlapping `TFW_NETCFG_ADDR` for `TFW_NETCFG_LEN` bytes calls `tfw_auth_gate()` (chosen)** | on an image with the session, a redirect by a serial holder without the operator key; nothing on the ATmega328P | none new: `TFW_ERR_AUTH_REQUIRED` (17), which already exists, from `EEPROM_WRITE` in one more case | RAM 0; flash ≈ 16–24 B on the element tier | ≈ 0: the stub gate inlines to `TFW_OK` under `-flto` |
| C. Apply at reset only: the link latches the block's CRC at its first load, and a changed block keeps the link down until reset | an unnoticed live redirect | none | RAM 2 B; flash ≈ 30 B | ≈ 30 B |
| D. The block becomes tfw-boot's: `EEPROM_WRITE` refuses it, and a request record is applied at reset | as B, and on the soft tier | `EEPROM_WRITE` to `TFW_NETCFG_ADDR` starts answering `TFW_ERR_PROTECTED_REGION` (16), which breaks `sdk/go`'s existing writer; a new command id for the request | tfw-boot gains the apply path, ≈ 100 B or more in the bootloader | the same, in the 328P's bootloader |
| E. A lock bit: flags bit 1, reserved and ignored (`include/tfw/eth.h:33-34`), marks the block locked; a write overlapping a locked block answers `TFW_ERR_PROTECTED_REGION` (16) without a session | as B, and on the soft tier once locked; a locked soft-tier block then changes only by ISP | a flag bit assigned, an extension. Older firmware ignores it, so a host learns from the image version whether the lock holds | RAM 0; flash ≈ 30–40 B (one EEPROM byte read) | ≈ 30–40 B |

**B** is chosen. It mirrors the read gate the same file already has for the reserved region
(`src/caps/storage.c:84-89`), and it is the same accepted gap on the soft
tier (`:39-45`): a soft-tier image has no session to gate with. On an image
with the session, a redirect then takes the operator's signature, the same as the
other things there that outlast a serial session.

**The ATmega328P.** Its element image links the permissive gate, so decision 2
does not protect its network block. That is accepted and stated, as it is for
the soft tier (question 7 below).

The consequence is an order on the bench. With the session, the operator key
must be provisioned before the network block can be written, because a session
opens only against it. `tfwctl netcfg set` opens the session there. `sdk/go`'s block encoder does not change. A host reading
`TFW_ERR_AUTH_REQUIRED` from `EEPROM_WRITE` already knows the status.

**Rejected.** A leaves, on an image with the session, the one persistent effect that needs no
operator key. C closes nothing against the serial holder, who can send
`RESET`. D breaks an existing writer and costs bootloader flash. E is the only
option that reaches the soft tier. It is additive on top of B, which it
contains, and it trades a site renumbering on a locked soft-tier device for
an ISP visit.

### 3. What the host sees

| Host action | Without B | With B |
|---|---|---|
| `OTA_BEGIN` while an `OTA_ACTIVATE` mode 0 awaits reset | executed; the MARK is erased | `TFW_ERR_BAD_STATE` (19); nothing erased |
| `OTA_BEGIN` past the budget since reset | executed | `TFW_ERR_BAD_STATE` (19); nothing erased |
| `OTA_BEGIN` otherwise; `OTA_DATA`, `OTA_END`, `OTA_STATUS` | executed | executed |
| `EEPROM_WRITE` overlapping `TFW_NETCFG_ADDR` for `TFW_NETCFG_LEN` bytes, image with the session, none open | executed | `TFW_ERR_AUTH_REQUIRED` (17) |
| the same, with a session open, or on an image without one (the soft tier, the ATmega328P) | executed | executed |

**No wire byte changes.** No command id, status code, frame or reply layout is
added or moved. Two existing statuses answer from existing commands in more
cases, and an older host already decodes both. No existing vector moves.

## Tests

- **Unit, the stager** (`test/unit/test_ota_stage.c`).
  `test_begin_while_an_activation_is_pending_is_refused` and
  `test_begin_past_the_budget_is_refused_until_reset`.
- **Unit, storage** (`test/unit/test_storage_2560.c`).
  `test_a_network_block_write_without_a_session_is_refused`,
  `test_a_network_block_write_with_a_session_is_written` and
  `test_a_write_beside_the_network_block_takes_no_gate`.
- **Vectors.** `TFWV_FRAME_EEPROM_WRITE_NETCFG_AUTH_REQUIRED_RESP` and
  `TFWV_FRAME_OTA_BEGIN_OVER_BUDGET_RESP` in `testdata/vectors.h`, mirrored
  in `sdk/go/internal/vectors/vectors.go`.
- **End to end** (`sdk/go/cmd/tfwctl`). Over Ethernet, a staging loop is
  refused after the budget (`TestEthernetStagingLoopIsRefusedAfterTheBudget`).
  On the element tier, `netcfg set` without the operator key is
  `StatusErrAuthRequired` (`TestE2ENetcfgSetWithoutTheOperatorKeyIsRefused`).
- **Build.** The size rows in [engineering.md](engineering.md#flash-and-ram).

## Consequences

- The stager holds one byte of RAM and shares `tfw_stage_install_pending()`
  with `ota_activate.c`; storage holds a range test and a call. No new file,
  no `#if`.
- An on-path network peer can still deny updates until a reset, and can still
  wear the store by the budget per boot. It cannot cancel an
  authorised activation.
- On the soft tier and on the ATmega328P, the serial holder still owns the
  network block, as the W5x00 ADR states, unless E is taken.
- The W5x00 ADR's decision 3 states that a write to the network block needs
  the operator session on an image that links it. The OTA ADR's "begin while an
  image is pending" is implemented.

## Decisions and open questions

1. #232: B, C, D or E? Decided: B.
2. #232, B: the budget of `OTA_BEGIN`s per boot. Decided: 4, as a board-profile
   constant.
3. #232: C (an authorised stage) as a later extension? Decided: not built. B
   bounds what a peer can do to the store, and `OTA_AUTH` with the checks of
   tfw-boot decides what runs. C would need a signed message and a nonce for
   staging, so it would be a row of its own.
4. #233: B, C, D or E? Decided: B.
5. #233: E (the lock bit) on top of B, for the soft tier? Decided: not now; the
   soft tier's serial holder can do worse.
6. Both: the session's scope on TCP (OTA ADR open question 8) is not needed by
   either decision; it is settled there: a session ends at a frame on another
   connection.
7. #233: the ATmega328P's element image has no session, so B does not gate its
   network block. Decided: accepted, for the reason of question 5: whoever
   holds the serial port of that board can already drive its pins and reset it.
   The board has the flash for a session and not the RAM (1 022 of 1 024 bytes
   of static data with Ethernet, [engineering.md](engineering.md#flash-and-ram)). A redirected device gives
   its new peer nothing reusable: the evidence carries the verifier's nonce,
   and an image still needs `OTA_AUTH` and its signature. E, the lock bit,
   costs no RAM and stays available for every board without a session.
