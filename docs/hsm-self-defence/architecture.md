# HSM self-defence: architecture

> **Status: NORMATIVE** · Scope: trusted-firmware, the M7 enforcement and the signature check of SPEC row `hsm-self-defence` ([#50](../../../../issues/50)); go-xkms, go-trusted-platform, trusted-imx95 and NXP at the seams only · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

The tamper response of the i.MX 95 HSM appliance, enforced by our firmware on
the SoC's Cortex-M7 so that a compromised Linux on the A55 cannot suppress it.
Deterministic tamper signals come in; the M7 acts through NXP's System Manager
and the EdgeLock enclave; a tenant-signed policy decides which action follows
which signal.

Row status: in progress, in part on main. On main: the SUIT reader for the
tenant key, the payload reader, the decision engine and the A6 record and its
read on the host (`make host-test`); the engine and its loop in the
mps2-an505 QEMU image (`boards/mps2-an505/profile.mk`, `HSM := 1`), whose
tamper-response cases `make integration-test-cortex-m` runs; the channel
commands `0x76`–`0x7A` and `0x7C` on the host and in tfwsim
(`make sdk-test`); the i.MX 95 port on the host and in the frdm-imx95-m7
`soft:HSM=1` CI build row (`HSM ?= 0` otherwise), never loaded on the board.
With every id and the tenant key zero in that board's `board_profile.h`,
every action answers unsupported and every policy load is refused. A4 on the
board answers unsupported until go-xkms defines the seam. The row closes at
simulator and CI level: the bench on the FRDM-IMX95 is its own row. Every
requirement is in section 1a; its state on main is in
[engineering.md, Requirements](engineering.md#requirements), and what remains
in [engineering.md, Remaining slices](engineering.md#remaining-slices). The policy format is decided in
[`adr-response-policy-format.md`](adr-response-policy-format.md), the tests
are in [`engineering.md`](engineering.md).

This repository owns the M7 enforcement and the signature check. The keys are
go-xkms's, the policies arrive through go-trusted-platform's control plane, the
platform image and System Manager configuration are trusted-imx95's, and the
A55 detector, the NPU model and the IMA log are outside the project. Related
rows: `imx95` ([`../imx95/architecture.md`](../imx95/architecture.md))
and `cortex-m` ([`../cortex-m/`](../cortex-m/architecture.md)).

The commands are in [api.md](api.md); how to run the application is in [user.md](user.md).

## Sources and how they are cited

Every claim names its source as `path` and section on main, or as a vendor
document and section.

- **This repository:** `docs/SPEC.md` rows `hsm-self-defence`, `imx95`,
  `cortex-m` and `ota`; [`adr-reference-part-and-emulation.md`](../cortex-m/adr-reference-part-and-emulation.md)
  (#14, "ref ADR" below); [`adr-trust-model-vs-tf-m.md`](../cortex-m/adr-trust-model-vs-tf-m.md)
  (#15, "trust ADR"); [`../ota/adr-ota-image-format-and-trust.md`](../ota/adr-ota-image-format-and-trust.md)
  decision 12 ("OTA ADR d12"); `docs/reference/`.
- **NXP, what section 8 is answered from:** RM00284 Rev. 4.5 (questions 4,
  5, 6, 12 and 17) and UM12527 Rev. 1.0 (questions 1, 10 and 11), listed in
  the next bullet; a row in sections 1a, 2 and 3 that is still open names the
  section 8 question that holds it. Facts from the OTA ADR are cited **via OTA
  ADR d12**, and question 18 records their check against RM00284. AN14471
  covers the i.MX RT1170, not the i.MX 95 (OTA ADR d12), so nothing is cited
  from it. The CST is not cited (question 18); it signs AHAB containers, which
  are trusted-imx95's.
- **NXP, read for section 8 (not copied):** *EdgeLock Enclave
  Hardware Security Module API*, RM00284 Rev. 4.5,
  <https://www.nxp.com/docs/en/reference-manual/RM00284.pdf>;
  *FRDM-IMX95-PRO Board User Manual*, UM12527 Rev. 1.0,
  <https://www.nxp.com/docs/en/user-manual/UM12527.pdf>.
- **Missing and not guessed:** the i.MX 95 Security Reference Manual
  (IMX95SRM), under NDA; the System Manager interface document; the tamper pin
  and fuse map. Every fact the design needs from one of them is an open
  question.
- **Held outside this repository:** the i.MX 95 Reference Manual (IMX95RM,
  Rev. 7). A question below that names it is not yet checked against it.
- **Listed in `docs/reference/` (not copied; checked against DEN0056E):** Arm SCMI (DEN0056), the protocol
  the M7 speaks to the System Manager (ref ADR decision 4, `tfw_hal_init` row).
  [`docs/reference/README.md`](../reference/README.md#not-redistributable)
  lists it under "Not redistributable".

### Standards and vendor interfaces

Each part is implemented against the document named; nothing is designed in
its place (`documentation.md` §9).

| Part | Standard or interface | On file |
|---|---|---|
| The M7 to the System Manager: A1, A2, A5 | Arm *System Control and Management Interface*, DEN0056E (v3.2): Power domain management (A2), Reset domain management (A1), System power management (A5), the shared-memory transport | Listed, `docs/reference/README.md` (not redistributable) |
| The System Manager's own protocols: logical machines, the M7 agent's resources | NXP i.MX System Manager documentation, <https://github.com/nxp-imx/imx-sm>: the Logical Machine Management protocol | Copied at `rel_imx_sm_2026q3`, `docs/reference/imx-sm/` |
| The M7 to the enclave: A3, A4, S3 | NXP RM00284 Rev. 4.5, *EdgeLock Enclave Hardware Security Module API*; the wire values from NXP imx-secure-enclave and U-Boot | Listed, `docs/reference/README.md` (not redistributable; the source trees listed) |
| The MU registers | IMX95RM, MU chapter (NDA); Linux `drivers/mailbox/imx-mailbox.c` v6.12 as the secondary source | Linux listed; IMX95RM **no** |
| AHAB, S2, and the container that carries the tenant key | IMX95RM, AHAB chapter; IMX95SRM (both NDA) | **No**, to file (title only) |
| The tamper pins, S1, and their event | IMX95SRM, tamper chapter, and the fuse map (NDA). No open standard defines a tamper event model; the SoC's is the one this row implements | **No**, to file (title only) |
| The board: PHYs, hotplug pins, J22 | NXP UM12527 Rev. 1.0, *FRDM-IMX95-PRO Board User Manual* (cited by `../imx95/architecture.md`) | **No**, to file |
| The policy and script envelope | draft-ietf-suit-manifest-38; draft-ietf-suit-mti-23 (ES256, SHA-256); RFC 9052 (COSE_Sign1) | Yes: `docs/reference/draft-ietf-suit-manifest-38.txt`, `draft-ietf-suit-mti-23.txt`, `rfc9052.txt`, `rfc9053.txt` |
| The policy payload | RFC 8949 (deterministic CBOR), RFC 8610 (CDDL) | Yes: `rfc8949.txt`, `rfc8610.txt` |
| The signature check | FIPS 180-4 (SHA-256); ECDSA P-256 under RFC 9053 | Yes: `NIST.FIPS.180-4.pdf`, `rfc9053.txt` |
| The channel | This project's wire protocol (`docs/wire-protocol/`) | Ours |

## 1. Scope and non-goals

The requirement is `docs/SPEC.md` row `hsm-self-defence`. This section states
the scope it sets, and section 1a numbers each part:

- **Enforcement.** The M7 application of row `imx95`, on the `cortex-m` port,
  enforces the tamper response, so a compromised Linux on the A55 cannot
  suppress it.
- **Inputs.** The EdgeLock tamper pins, AHAB and measurement failures, IMA
  violations, hotplug events, and loss of the heartbeat from the tamper
  detector on the A55 (S1–S6, section 2). An IMA violation reaches the M7 only
  as an A55 report, so it never supports a wipe (R3).
- **Response.** The M7 acts through NXP's System Manager and the EdgeLock
  enclave: power domains, PHYs, key lock and zeroisation, and shutdown (A1–A5,
  section 3).
- **Policy.** A response policy signed by the tenant decides which action
  follows which signal. A custom response script is a signed artefact too. The
  M7 accepts only a policy or script whose tenant signature verifies.
- **Model.** The NPU model on the A55 selects among the signed policies and
  never acts on its own.
- **Default.** The default response is lockdown. Keys are wiped only when a
  deterministic signal that the M7 observes itself corroborates the model's
  verdict (R3).
- **Seam to go-xkms.** The keys the M7 locks or wipes are those of go-xkms,
  which runs on the board as the HSM appliance.
- **Seam to go-trusted-platform.** The signed policies and scripts reach the
  device through its control plane, which provisions and attests the HSM device
  (its `hsm-device-lifecycle` row).
- **Order.** The model work starts only after the HSM node runs.

**In scope**, what this row owns: the M7 enforcement, meaning signal
intake, the decision and the dispatch of actions; and the signature check of
the policy and the script.

**Not in scope**, each with its owner (L1, L2):

| Not ours | Owner |
|---|---|
| The keys locked or wiped, their key store and its sessions | go-xkms |
| The policy and the script: authoring, signing request, delivery, provisioning and attestation of the HSM device | go-trusted-platform (`hsm-device-lifecycle`) |
| The policy signing key | off the device, reached through go-trusted-platform (section 4; ADR D3) |
| The System Manager, its SCMI agents and its configuration | NXP (`imx-sm`); configured by trusted-imx95 (row `imx95`) |
| The EdgeLock enclave firmware | NXP |
| The M7 boot container, the platform image | trusted-imx95 (row `imx95`) |
| The A55 tamper detector, the NPU model, the IMA log | outside the project |

**Preconditions owned elsewhere.** The `cortex-m` port and the `imx95`
board (#49), both rows in progress. The M7 is started by the ROM and the System Manager, never by
Linux `remoteproc` (ref ADR, Constraints). Whether the System Manager's
configuration stops the A55 halting, resetting or writing the M7 is the trust
ADR's open question 7; without it nothing on this page holds (question 8).

## 1a. Every requirement, its component and its state

The scope of section 1 split into its requirements. **Met** means code on
`main` does it, **unmet** that this project owes it, **outside** that another
owner does. None is met on the board: the frdm-imx95-m7 image links the engine
only in its `soft:HSM=1` CI build, which is never loaded. "Host" marks a
requirement whose logic is portable C in `src/core/` (question 16), tested by
`make host-test` (engineering.md, level 1) and linked into the mps2-an505 QEMU
image. The state of each requirement on main, with its code and tests, is in
[engineering.md, Requirements](engineering.md#requirements).

| # | Requirement | Component | Signal source | Action path | State |
|---|---|---|---|---|---|
| H1 | The M7 application of row `imx95`, on the `cortex-m` port | The enforcement engine and loop, on the M7 HAL (§3, "Where the code sits") | — | — | Unmet on the board; rows `cortex-m` and `imx95` are in progress |
| H2 | A compromised Linux on the A55 cannot suppress the response | The M7 started by the ROM and the System Manager; its TCM and resources closed to the A55 | — | — | Unmet here; the isolation is trusted-imx95's System Manager and TRDC configuration (questions 8, 9) |
| H3 | Input: the EdgeLock tamper pins | Signal intake, S1 | The SoC's tamper logic | — | Unmet (questions 1, 2) |
| H4 | Input: AHAB failures | Signal intake, S2 | The ROM and the enclave | — | Unmet (question 6) |
| H5 | Input: measurement failures | Signal intake, S3 | The enclave's device attestation, compared with the policy's expected values | The enclave, over the M7's messaging unit | Unmet (questions 3, 17) |
| H6 | Input: IMA violations | Signal intake, S4 | The A55 detector over the channel; the detector and the IMA log are outside | — | Intake met on the channel (`HSM_REPORT`, `src/core/hsm_cmd.c`); the source outside |
| H7 | Input: hotplug events | Signal intake, S5 | Linux over the channel, or a pin the M7 owns | — | Partial: the A55-reported event is met on the channel (`HSM_REPORT`); the M7 pin is host only (question 11) |
| H8 | Input: loss of the detector's heartbeat | Signal intake, S6 | The M7's own timer against the policy's period | — | Met on host and QEMU; unmet on the M7 |
| H9 | Acts on power domains | Action dispatch, A2 | — | SCMI to the System Manager | Unmet (question 7) |
| H10 | Acts on PHYs | Action dispatch, A1 | — | A PHY reset line or power domain, through the System Manager | Unmet (questions 7, 10) |
| H11 | Acts on keys: lock and zeroise | Action dispatch, A3, A4 | — | The EdgeLock enclave | Unmet (questions 3–5); the keys are go-xkms's (H18) |
| H12 | Acts by shutdown | Action dispatch, A5 | — | SCMI system power, through the System Manager | Unmet (question 7) |
| H13 | A tenant-signed policy decides which action follows which signal | The policy verifier and the decision engine (§5) | Channel: the policy set | — | Unmet on the M7. Host: the verifier (`src/core/suit_integrated.c`, slice 1), the payload reader (`src/core/hsm_payload.c`, D5) and the engine (`src/core/hsm_engine.c`, §5), slice 2 |
| H14 | A custom response script is a signed artefact | The verifier, script class (ADR D2, D6) | Channel: the script | The actions it lists | Unmet on the M7. Host: D6's reader, and the engine holds a script only while the set names it (slice 2) |
| H15 | Only a policy or script whose tenant signature verifies is accepted | The verifier (ADR D3, D7) | — | — | Unmet on the M7. Host: slices 1 and 2 |
| H16 | The NPU model selects among the signed policies and never acts on its own | Selection by index into the verified set (ADR D4; §5 R4) | Channel: selection and verdict *V*; the model is outside | — | Unmet on the M7; host: `tfw_hsm_select`, R4 (slice 2); the model outside |
| H17 | The default response is lockdown; keys are wiped only when a deterministic signal corroborates the model's verdict | The decision engine, R1, R3, R5, R6 | S1–S6 with *V* | Lockdown (A1, A2, A3, A6); wipe (A4) | Unmet on the M7. Host: R1, R3, R5, R6 (slice 2) |
| H18 | Seam to go-xkms: the keys locked or wiped are go-xkms's, which runs on the board as the HSM appliance | §6 | — | A3, A4 on go-xkms's key store | Outside: go-xkms (question 19) |
| H19 | Seam to go-trusted-platform: policies and scripts arrive through its control plane, which provisions and attests the device (`hsm-device-lifecycle`) | §6 | Channel, from go-trusted-platform's agent on the A55 | — | Outside: go-trusted-platform (ADR questions 1, 5) |
| H20 | This row owns the M7 enforcement and the signature check | H1, H13–H17 | — | — | Unmet |
| H21 | The A55 detector, the NPU model and the IMA log are outside; the System Manager stays NXP's | — | — | — | Outside |
| H22 | The model work starts only after the HSM node runs | — | — | — | Outside this row's slices (engineering.md) |

### Where the enforcement runs, and what was rejected

| Alternative | Why not |
|---|---|
| In Linux on the A55, beside the detector | The row's premise: a compromised Linux on the A55 suppresses it |
| In the System Manager on the M33 | The System Manager stays NXP's (row `imx95`); code of ours on the M33 only where it leaves room |
| In the EdgeLock enclave | NXP's firmware; it runs no application code of ours |
| The model acting directly | The model selects, never acts (H16) |

## 2. Signals in

"M7-observed" means the M7 sees the signal without the A55: a compromised A55
can neither forge nor suppress it. "A55-reported" means it arrives from the A55
over the inter-core channel (question 9): a compromised A55 can forge it and
suppress it.

| # | Signal | Source | How the M7 learns of it | Class |
|---|---|---|---|---|
| S1 | EdgeLock tamper pins | The SoC's tamper logic | **Open:** an interrupt routed to the M7, a System Manager notification over SCMI, or an enclave event (questions 1, 2) | M7-observed, if routed to the M7 or the System Manager |
| S2 | AHAB failure | The ROM and the enclave, authenticating a container | A failure of the M7's own container means the M7 never runs, and the response is the ROM's. For a container loaded later for the A55, the result goes to the core that asked: **open** whether and how the M7 hears of it (question 6) | M7-observed only if the enclave or the System Manager tells the M7 |
| S3 | Measurement failure | The M7 itself, at boot: the enclave's device attestation reports the lifecycle, the enclave firmware's hash, the OEM SRK hash and the committed SRK revocation bits (RM00284 Rev. 4.5 §3.12, p67–69; §3.13, p69–71), compared against the expected values in the policy. **Open:** the signing key, its certificate chain and the report layout; no field hashes the A55's image (question 17) | A call over the M7's messaging unit to the enclave, **if the M7 has one** (question 3; OTA ADR d12, "needed from IMX95RM"). Any open session may call it, with no domain or messaging-unit restriction stated (RM00284 Rev. 4.5 §3.12.4.1, p69) | M7-observed |
| S4 | IMA violation | The A55 detector, from the IMA log (outside the project) | A message on the inter-core channel | A55-reported |
| S5 | Hotplug | A USB, SD-card or PCIe event | Through Linux: a message on the channel. Directly: a pin the System Manager assigns to the M7, **if one exists** (question 11) | A55-reported, or M7-observed per event |
| S6 | Heartbeat loss | The M7's own timer | No heartbeat message within the policy's period (section 5) | M7-observed. A compromised A55 can force it (which only locks down) but can also keep beating: a heartbeat proves liveness, not integrity |

Two further inputs are **not signals**, because the model never
acts on its own (H16): the model's **verdict** (V) and its **policy selection**.
Both are A55-reported, on the same channel.

**The channel carries the wire protocol.** Messages from the A55 are commands
of this project's wire protocol (`docs/wire-protocol/`), framed as on every
other transport, with new command ids that extend and never renumber. No
second protocol is designed for one link (L1). Slice 4 allocated them:
`HSM_HEARTBEAT` `0x76`, `HSM_REPORT` `0x77`, `HSM_VERDICT` `0x78`,
`HSM_SELECT` `0x79` and `HSM_LOAD` `0x7A`, each replying with the engine's
state ([`../wire-protocol/api.md`](../wire-protocol/api.md)); slice 11b-1
added `HSM_RECORD_READ` `0x7C` (`include/tfw/protocol.h`,
`src/core/commands.def`).

### On the i.MX 95

What the i.MX 95 port adds to the table:

- **S1, tamper pins.** M7-observed only if the event is routed to the M7, to
  the System Manager (an SCMI notification) or to the enclave. The entry
  `tfw_imx95_hsm_notify_isr` is on main, but no vector reaches it: the
  channel's notification receiver does not exist. Open until IMX95SRM is on
  file.
- **S2, AHAB failure.** The M7's own container failing means the M7 never runs.
  For an A55 container the M7 hears nothing unless the enclave or the System
  Manager tells it. Open (question 6).
- **S3, measurement.** The M7 asks the enclave over the MU `ele_mu.c` drives:
  device attestation (`tfw_ele_dev_attest`), or GET_INFO's lifecycle field and the
  other fields of question 17 while the attestation id is zero (engineering.md,
  slice 9). M7-observed once the M7 has the MU (imx95 Q3).
- **S4, IMA; S5, hotplug through Linux; the verdict; the selection.**
  A55-reported, as `0x76`–`0x7A`; on the M7 their transport is LPUART7,
  the M7 console (#474), until an MU channel exists (question 9). A compromised A55 can forge or drop them.
- **S6, heartbeat loss.** The M7's own tick. A compromised A55 can force it
  (lockdown) but not prevent the M7 counting it.

## 3. Actions out

| # | Action | What performs it | Cited, or open |
|---|---|---|---|
| A1 | PHYs off: the network is cut | A PHY reset line or power domain, through the System Manager | **Open:** which line or domain holds the board's Ethernet PHYs off (question 10), and whether the M7's agent may drive it (question 7) |
| A2 | Power domains off: the A55 stops | SCMI power-domain management or the System Manager's logical-machine stop, as an SCMI agent (Arm DEN0056; `imx-sm`) | **Open:** which protocol and which permission the System Manager configuration gives the M7 (question 7) |
| A3 | Keys locked | The enclave | **Open; partly settled (question 4).** A key store is bound to the domain ID and messaging unit that created it (RM00284 Rev. 4.5 §3.22.1, p98), and go-xkms opens its key store from the A55. Deleting or managing keys needs a handle that only the key store's opener obtains (§3.2, p12; §3.2.6.7, p22); RM00284's only "lock" is key-group cache lockdown (§3.2.3.12, p17); and no call closes another caller's key store (§3.22.5.2, p100). So no documented call lets the M7's domain lock or close it. **Open:** whether a cross-domain open is refused outright, and what the shared key-store flag permits (§3.22.3.2, p99). Until it is answered, A3 is A2: with the A55 off, no session uses the keys |
| A4 | Key zeroisation | The enclave's key or key-group deletion | **Settled for keys** (question 5): `hsm_delete_key` with its strict-operation flag, bit 7 (RM00284 Rev. 4.5 §3.2.6.1, p20; §3.2.3.1, p15). An update is durable only once the enclave acknowledges a strict operation, and anything else is lost at reset (§2.4.2, p4), so a wipe that is not committed by a strict operation could come back from NVM at the next boot. The wipe is defined as complete only once the strict operation is acknowledged. **Open:** how to request a key-group delete (§3.2.6.7, p22), and the format of the signed reprovisioning message that wipes a whole store (§3.22.5.3, p100) (question 5); and whether the M7 can reach the A55's key store at all (A3, question 4). Where it cannot, go-xkms deletes the keys at its next start on the M7's signed request (question 4) |
| A5 | Shutdown | SCMI system power, through the System Manager | **Open:** permission for the M7's agent (question 7) |
| A6 | Record | The M7 keeps what it saw and did, for go-trusted-platform to read after recovery | **Read: done** (engineering.md, slice 11b-1): `HSM_RECORD_READ` (`0x7C`), one entry per call, over a RAM store, the TCM behind `hsm_store.h`. **Durable store: open** (slice 11b-3): the M7 has no non-volatile store of its own (ref ADR open question 4; question 12). The durable store is to be option (c), the monotonic counter in the EdgeLock or ATECC608C, named in the ADR. The reader is option (b), xkms evidence through the trusted-firmware `xkms` adapter, on its own command id |

### Who executes each action

The engine (ours, in `src/core/`) decides; `tfw_hsm_port_act` dispatches; the
board's port, `src/hal/cortex-m/imx95/hsm_port.c` (engineering.md, slice 5), calls the client
below. An action whose id the profile leaves zero returns
`TFW_ERR_UNSUPPORTED` and the engine carries on (`hsm_port.h`).

| Action | Decides | Executes | Through |
|---|---|---|---|
| A1 PHYs off | The engine | The System Manager | `tfw_scmi_reset`, held asserted, on the PHYs' reset domain, then `tfw_scmi_power_state_set` off on their power domain, each where its id is set (DEN0056E) |
| A2 A55 off | The engine | The System Manager | `tfw_scmi_lmm_shutdown`, forceful, on the A55's logical machine where its id is set; `tfw_scmi_power_state_set` off on its power domain where the stop is not sent or not acknowledged |
| A3 keys locked | The engine | The enclave, on go-xkms's key store | Open (question 4). Until a call exists, A3 is A2: with the A55 off no session uses the keys |
| A4 keys wiped | The engine, under R3 only | The enclave, on go-xkms's key store: at the M7's own request where the enclave admits it, else at go-xkms's next start on the M7's signed request | Deletion, then the strict operation; done only when it is acknowledged (RM00284 §2.4) |
| A5 shutdown | The engine | The System Manager | SYSTEM_POWER_STATE_SET (DEN0056E, slice 6) |
| A6 record | The engine | The M7 | TCM today, behind `hsm_store.h`; read back over the channel (11b-1, done); the durable store is open, option (c) (11b-3, O4) |

**Lockdown** is A1, A2, A3, then A6, in that order (`src/core/hsm_engine.c`); a port that
cannot perform one answers `TFW_ERR_UNSUPPORTED` and the engine carries on
(`src/core/hsm_port.h`), as the i.MX 95 port does for every action whose id
is zero in `board_profile.h`. It is latched: nothing
but a reset ends it, and no later policy, selection or message lowers it
(section 5, rule R6). A wipe is lockdown with A4 after A2: the A55 is off before a
key is deleted, and no answer from the A55 is waited for. While a wipe is pending
the M7 answers go-xkms's start with it, and go-xkms opens its key store only after
the wipe is done; with no answer from the M7 it opens nothing. The M7 never holds a
go-xkms key and never computes with one: it asks the enclave to delete or lock
what go-xkms created (L2).

**Where the code sits.** Privileged M7 code holds the policy-signature check
and the only mapping of the enclave's interface (trust ADR option (c)); the
SCMI and enclave clients are the board's HAL under `src/hal/cortex-m/imx95/`
(ref ADR decision 2). The actions are reached through one port header,
implemented once per SoC and by the mock at link time, never through a vtable
(CLAUDE.md). The payload reader and the decision engine are portable C in
`src/core/` (question 16); `src/core/hsm_port.h` is that port header.

### The notice to the A55

Before the first action of a response the M7 sends the A55 a tamper-event
record, in the contract of trusted-imx95's
`docs/hsm-self-defence/a55-tamper-response-design.md`. Two messages leave the M7
on a tamper, with one meaning each:

| Message | Authenticated | What it causes |
|---|---|---|
| The tamper-event record, to the board's key service | No: it carries a CRC and no key | Quarantine only: new key operations are refused and the sessions end, until the A55 is reset |
| The signed request, to go-xkms (`ele-cross-domain-lock`) | Yes: signed, with a counter, bound to the device | The lock of the key store, or the deletion of its keys. No other message causes either |

The record (`src/core/hsm_notice.c`) carries one of two codes:

| Code | Sent |
|---|---|
| `TAMPER_ASSERTED` | Once for each response that holds an action other than A6, before its first action |
| `SHUTDOWN_IMMINENT` | Before the first of A2, A3 and A5 in a response |

A wipe and its lockdown are one response. The contract's two zeroisation codes
are never sent: go-xkms learns of a wipe from the M7's signed answer at its
start. While lockdown is latched, each HSM_HEARTBEAT makes the M7 send its
latest code again, so a service that starts late still learns of it. Each
record takes the next sequence number, and the first after a reset of the M7
is 1.

The M7 waits for no answer to the record, and its own actions (A1 to A5) depend
on neither message: a record the port refuses changes no action. The host, QEMU
and i.MX 95 ports refuse it; the i.MX 95's channel is slice 5. The slices are
1, 5 and 7 of [plan 50](../plans/50.md).

### The report

What the device says and to whom.

| Report | To | Path | State |
|---|---|---|---|
| The engine's state (latched, set held, selection, refusals) in every reply to `0x76`–`0x7A` | The caller on the A55: go-trusted-platform's agent and the detector | The channel | On main (slice 4) |
| The record: each signal, decision and action, with its result | go-trusted-platform, after recovery | Read from the M7 after reset, through the channel | The record over a RAM store, slice 11a; the read through the channel, `HSM_RECORD_READ`, slice 11b-1 (done, O9); the engine's call sites, slice 11b-2 (done); the durable store (question 12, O4), slice 11b-3 |
| The policy-set digest and floor as attestation evidence | The verifier go-xkms names | go-xkms's evidence, not ours | Seam to file (section 6) |

A compromised A55 can drop the first two in transit; only a record that
survives reset lets go-trusted-platform see what happened. The record's form is
this row's; the evidence format (EAT, RFC 9711) is go-xkms's and is not
designed here.

## 4. The signed policy and the signed script

Decided in [`adr-response-policy-format.md`](adr-response-policy-format.md);
the shape, in brief:

- **Envelope** (ADR D1): a SUIT envelope (draft-ietf-suit-manifest-38) with the
  payload integrated, authenticated by a `COSE_Sign1_Tagged` (RFC 9052), ES256
  and SHA-256 (draft-ietf-suit-mti-23). One SUIT reader for images, policy
  sets and scripts (L1): `tfw_suit_read_integrated`
  (`src/core/suit_integrated.c`) sits beside `tfw_suit_read`
  (`src/core/suit.c`), so no image link grows.
- **Separation** (D2): a policy class id and a script class id per board, beside
  the image class id, so an image manifest never passes as a policy.
- **Key** (D3): the tenant's ECDSA P-256 public key, read-only in the M7 image
  inside its AHAB container. The private half is never on the device it
  defends: go-xkms runs on this board, and a compromised board must not sign
  itself a laxer policy.
- **Delivery and replay** (D4): envelopes arrive on the inter-core channel from
  go-trusted-platform's agent on the A55 and are kept in TCM. One envelope
  carries the tenant's whole policy set; its sequence number is checked against
  a floor; scripts are named by digest from the set.
- **Withheld:** the built-in default applies (section 5, R1), which only locks
  down.
- **Selected:** the model selects an entry of the verified set. A compromised
  A55 can select the laxest of them, so every signed policy is one the tenant
  accepts.
- **Payload** (D5, D6): deterministic CBOR under this row's CDDL; a script is a
  bounded list of actions, never code.
- **Check** (D7): signature before the payload is parsed, fail closed, existing
  status codes only.
- **Check on the M7:** `tfw_suit_read_integrated` with micro-ecc in software,
  against `tfw_hsm_port_key`; the key is never taken from the channel. Whether
  the enclave's SIGNATURE_VERIFY (`tfw_ele_sign_verify`, on main) replaces the
  software check is question O2.

## 5. The default, and the decision table

**Inputs at a decision:** the signal *s*; the set *D* of signals seen in the
corroboration window *W*; the verdict *V* last received in *W*; the selected,
verified policy *P*, or none.

- **R1.** No *P*: the built-in default. Any signal locks down. It never wipes.
- **R2.** With *P*: the actions *P* names for *s*, except a wipe unless R3
  holds. A signal *P* does not name locks down.
- **R3. Wipe** only if *P* names (*s*, wipe), *V* is "compromised" in *W*,
  *s* is S1, S2, S3, or S5 on the M7's own pin, observed by the M7 itself. A signal the A55 reports (`HSM_REPORT`) runs its rule's other
  actions and never the wipe: the A55 sends both *s* and *V*, so the two are
  one witness (`src/core/hsm_engine.c`, `decide`). Then lockdown follows.
- **R4.** *V* with no signal acts on nothing: it selects, it is recorded.
- **R5.** Heartbeat loss (S6) locks down. No verdict arrives after it, so it
  never wipes on its own.
- **R6.** Lockdown is latched until reset; nothing lowers it.
- **R7.** Every refusal from `tfw_hsm_load` is refused and counted, and the
  previous policy stays: an envelope that fails
  verification, a set below the floor or one the reader refuses, a script the
  current set does not name, a named script that does not read, and a script
  past the last slot (`TFW_ERR_NO_SLOT`). Before `tfw_hsm_load` runs, the
  channel refuses and counts a first chunk whose total is 0 or past the
  buffer (`TFW_ERR_RANGE`, ADR D7 step 1), and the held set stays. A load
  chunk out of sequence, or
  longer than is left, drops the pending envelope with the same refusal
  status and is not counted.

| Signal | *P* | *V* in *W* | *P* names | Response |
|---|---|---|---|---|
| any | none | any | — | lockdown (R1) |
| S1–S5 | yes | none, or not compromised | any | *P*'s actions, wipe excluded; lockdown if *P* names nothing (R2) |
| S1–S3, or S5 on the M7's own pin | yes | compromised | wipe | wipe, committed by a strict operation, then lockdown (R3, A4) |
| S5, A55-reported | yes | compromised | wipe | *P*'s actions, wipe excluded (R3) |
| S1–S5 | yes | compromised | no wipe | *P*'s actions (R2) |
| none | any | any | — | none; selection only (R4) |
| S6 | any | — | — | lockdown, never wipe (R5) |
| bad envelope | any | any | — | refused, counted (R7) |

**The risk the row leaves, and how the code closes it.** S4 and S5 through
Linux are A55-reported, and so is *V*. A compromised A55 that forges S4 and a
"compromised" verdict cannot trigger a wipe: the engine never wipes on a
reported signal (R3), and `tfw_hsm_load` refuses, as `TFW_ERR_UNSUPPORTED`, a
set whose rule pairs S4 with a wipe, because that wipe could never run
(`src/core/hsm_payload.c`, ADR D7 step 7). A forged report can still run the
rule's other actions: lockdown, power and network actions, never key
destruction. Question 15 is answered.

## 6. Seams

| Seam | Other side | Its SPEC row | Ours | What crosses | Issue |
|---|---|---|---|---|---|
| Keys locked or wiped | go-xkms | `ele-cross-domain-lock` (go-xkms#1802) for the lock (A3) and the check at go-xkms's start, `hsm-self-defence` (go-xkms#2655) for the wipe (A4), the tenant's lockdown and the signed unlock | `hsm-self-defence` | The M7's signed lock and wipe request, go-xkms's question at its start and the M7's answer; which key store and key groups are deleted | go-xkms#1802, go-xkms#2655 |
| The tamper-event record | trusted-imx95 | `hsm-self-defence` | `hsm-self-defence` | The 28-byte record of trusted-imx95's contract, from the M7 to the A55; quarantine only | #50 slices 1 and 5; trusted-imx95#26 |
| The policy-set digest and floor in attestation evidence | go-xkms | — | `hsm-self-defence` | The policy-set digest and floor, as evidence for the verifier go-xkms names ("The report", section 3) | to file |
| Policy and script delivery, device provisioning and attestation | go-trusted-platform | `hsm-device-lifecycle` | `hsm-self-defence` | The SUIT envelopes, the tenant key value, its rotation, reading the record A6 | to file |
| Policy format and signing | go-xkms, reached by go-trusted-platform's control plane, off the device | `hsm-self-defence` | `hsm-self-defence` | The payload CDDL, the tool that writes the envelopes, and the signatures over them; no private key here | — |
| M7 logical machine, its SCMI agent, channel and ids, TCM, MU, TRDC isolation of the M7's TCM, SCMI permissions, the loader, the container with the M7 image and the tenant key | trusted-imx95 | its platform-image row (not read here) | `imx95` | The configuration questions 7–9 depend on | to file (imx95 Q19, Q21) |
| System Manager | NXP `imx-sm` | — | `imx95`, `hsm-self-defence` | SCMI calls A1, A2, A5 | none: we consume their published interfaces |
| EdgeLock enclave | NXP | — | `imx95`, `hsm-self-defence` | S3, A3, A4 (RM00284) | none: we consume their published interfaces |
| Detector, model, IMA log | outside the project | — | `hsm-self-defence` | Channel messages S4, S5, S6, *V*, selection | — |
| The SUIT reader | this repository | `ota` | `hsm-self-defence` | One reader for images and envelopes (L1) | — |
| The port | this repository | `cortex-m`, `imx95` (#49) | `hsm-self-defence` | The HAL and boot HAL the M7 runs on | — |

## 7. Slices and tests

The slices, their gates and the test plan (host, QEMU, board) are in
[`engineering.md`](engineering.md).

## 8. Open questions

Each names the document that answers it. The policy format's own questions
are in the ADR; 13 and 14 here are its questions 1 and 5.

1. **Tamper pins:** how many, which pins on the board, how they are armed,
   whether arming burns fuses. **Board part answered** (UM12527 Rev. 1.0
   §2.20, Table 16, p23): two pins, J6 pins 1 and 2, which ship as I2C4
   (reserved for the LCD panel) and become tamper inputs only after a
   resistor rework (R625 and R626 removed, R623 and R624 fitted). UM12527
   names no SoC tamper pad, polarity, active or passive mode or arming, and
   does not say what the rework costs I2C4's other user, the U17 expander
   (Table 9, p13). **Open:** the pads, arming and fuses. IMX95SRM (tamper
   chapter), the fuse map, the board schematic.
2. **How a tamper event reaches the M7:** interrupt, SCMI notification or
   enclave event. IMX95RM (interrupt map), the System Manager interface
   document, IMX95SRM.
3. **Whether the M7 has a messaging unit to the enclave.** IMX95RM (open since
   OTA ADR d12).
4. **Whether the M7's domain can lock or delete keys in a key store go-xkms
   opened from the A55.** **Partly answered** (RM00284 Rev. 4.5): a key store
   is bound to the domain ID and messaging unit that created it, plus an
   optional nonce (§3.22.1, p98; §3.22.2.1, p98); deleting a key or managing
   a key group needs a key-management handle, which only a key-store handle
   yields (§3.2, p12; §3.2.6.7, p22); and one key-store service at a time
   may be open on a key store (§3.22.5.1, p100). A caller on another domain
   or messaging unit, such as the M7's, should therefore fail key-store
   authentication (`HSM_KEY_STORE_AUTH`, §3.41, p141) and never reach a
   delete. "Lock" in RM00284 means only key-group cache lockdown (§3.2.3.12,
   p17), and no call closes another caller's key store (§3.22.5.2, p100).
   **Not documented, so open:** that a cross-domain open is refused
   outright; what `HSM_SVC_KEY_STORE_FLAGS_SHARED` permits and to whom
   (§3.22.3.2, p99); how the per-store session count (§3.22.2.3, p98) fits
   one service per store; whether a second opener is refused while the A55
   holds the service. IMX95SRM.
   **Answered (#50 plan question 5)** for what happens on a wipe: the M7 powers
   the A55 off first; go-xkms deletes the keys at its next start, on the M7's
   signed request, before it opens the key store. The board's A4 answers
   `TFW_ERR_UNSUPPORTED` until slice 11 builds it. **Waits on the i.MX 95
   Security Reference Manual:** whether the M7's domain may delete the keys
   itself, in which case it does so with the A55 off, and where the pending
   request is kept across a full power loss (question 12).
5. **The deletion call, and the strict operation that makes a wipe durable.**
   **Answered for keys** (RM00284 Rev. 4.5): `hsm_delete_key` with flag bit 7,
   `HSM_OP_DEL_KEY_FLAGS_STRICT_OPERATION` (§3.2.6.1, p20; §3.2.3.1, p15).
   An update is durable only once the enclave acknowledges a strict
   operation, and anything else is lost at reset (§2.4.2, p4); closing the
   key-store service drops whatever was not written (§3.22.5.2, p100).
   **Not documented, so open:** how to request a key-group delete:
   `hsm_manage_key_group` lists deletion (§3.2.6.7, p22) but none of its
   flags selects it, and its strict flag has no description (§3.2 macro
   list, p8–9). Wiping a whole store needs a signed reprovisioning message
   (§3.22.1, p98; §3.22.5.3, p100) whose format RM00284 does not give.
   **Answered (#50 plan question 5):** go-xkms makes the deletion on its own key
   store at its next start (question 4); the key-group delete still waits on an
   NXP source for its request.
6. **How the M7 hears of an AHAB failure of a container loaded for the A55.**
   RM00284 Rev. 4.5 does not mention AHAB. The nearest mechanism is
   `hsm_get_event` (§3.30, p110–111): the enclave logs up to eight events
   since power-on, each tagged with the command and the messaging unit (RTD
   or APPS) it concerns, and any session can poll the log. RM00284 does not
   say an AHAB failure is logged, lists no event codes and offers no push
   notification. **Open:** IMX95RM (AHAB chapter).
7. **Which SCMI protocols and resources the M7's agent may use**: A55 power
   domains or logical machine, PHY lines, system shutdown. The System Manager
   interface document; trusted-imx95's configuration. Its
   `system-manager/m7-scmi.txt` gives the M7's agent LPUART7's clock, logical
   machine 2 and power domain 17, and no reset domain
   ([`../imx95/engineering.md`](../imx95/engineering.md), section 9.6). The
   ids A1, A2 and A5 need stay open.
8. **Whether the configuration stops the A55 halting, resetting or writing the
   M7 or its TCM.** IMX95RM (TRDC chapter), the System Manager interface
   document, trusted-imx95 (trust ADR open question 7).
   **Answered (#50 plan question 7):** yes. The M7 is
   closed to the A55 outside development; remoteproc is development-only.
   How the configuration does it stays with IMX95RM and trusted-imx95.
9. **The A55–M7 channel:** which messaging unit and shared memory, and who
   assigns them. IMX95RM (MU chapter), trusted-imx95. What it carries is
   settled (slice 4, §2): the wire-protocol commands `0x76`–`0x7A` and `0x7C`; only the
   transport is open. With the owner: needs IMX95RM and IMX95SRM (#257).
10. **How the Ethernet PHYs are held off.** **What UM12527 gives** (Rev. 1.0):
    the two PHYs (U54, U56) run from the VDD_3V3 rail, which comes up with
    every other rail at power-on (§2.2, Table 6, p11; §2.2.1, p11), and share
    ENET2's MDIO (§2.18, p21). It names no PHY reset line, power switch or
    hold-off pin, and gives no expander pin assignments (§2.5, Table 9,
    p12–13). **Open:** the board schematic, IMX95RM.
11. **Which hotplug events the M7 can see without Linux.** **What UM12527
    gives** (Rev. 1.0): no SoC GPIO, interrupt or presence signal for the
    microSD slot (no card detect, §2.10, p14), for USB (VBUS is managed by
    the PTN5110 and power switches on I2C3, whose alert pin is not described;
    §2.14, Table 14, p18; Table 9, p13) or for M.2 (sideband signals are
    module-dependent; §2.11, p14; §2.12, p15). J17 pins 9 and 10 are spare
    expansion GPIOs (§2.20, Table 17, p24). It says nothing on which domain
    owns any pin. **Open:** the board schematic, IMX95RM.
12. **Durable storage for the lockdown latch, the policy floor and the record**,
    on an M7 with no NVM of its own. IMX95SRM, IMX95RM. RM00284 Rev. 4.5 §3.8
    (p52–55) defines enclave data storage but mentions no core, and RM00284
    never names the M7, so it rules nothing out for the M7; the nearest text
    tracks storage status per messaging unit (§3.22.5.5, p101). Data storage
    is unfit for the floor because it claims no roll-back protection (OTA
    ADR d12). With the owner: needs IMX95RM and IMX95SRM (#257).
13. **The payload CDDL, and whether a script is a list of actions or code.**
    **Answered for the CDDL:** go-xkms's row `hsm-self-defence` owns it (ADR
    question 1). **Open:** what a script may do.
14. **In-band rotation of the tenant key.** go-trusted-platform's
    `hsm-device-lifecycle` row.
15. **May an A55-reported signal corroborate a wipe?** **Answered:** no. The
    engine runs a wipe only for a signal the M7 observes itself
    (`src/core/hsm_engine.c`, `decide`), and the reader refuses a set that
    pairs S4 with a wipe (`src/core/hsm_payload.c`).
16. **Where the enforcement lives:** here, as the row says, or in a
    `trusted-firmware-<application>` repository on the application hooks, as
    `docs/application-sdk/architecture.md` ("Problem") says of application
    logic. **Decided:** here, in `src/core/` beside the
    SUIT reader it consumes: `hsm_payload.c`, `hsm_engine.c` and `hsm.h`,
    with the actions behind one port header, `src/core/hsm_port.h`, that the
    M7 implements later. The engine is portable C with no HAL call, so
    nothing in it is the application's, and the row owns the enforcement and
    the signature check (H20). The mps2-an505 QEMU image links it, and the
    frdm-imx95-m7 image links it in its `soft:HSM=1` CI build only.
17. **The expected values S3 compares, and whether device attestation is
    callable from the M7.** **Partly answered** (RM00284 Rev. 4.5): the
    signed attestation, over a caller nonce of 4 or 16 bytes, reports the
    lifecycle (LMDA), the ROM-patch hash, the first 256 bits of the installed
    enclave firmware's hash, the OEM SRK hash and the committed SRK
    revocation bits (§3.12, p67–69); `hsm_dev_getinfo` returns the same
    fields unsigned and without a nonce (§3.13, p69–71). Any caller with an
    open session may call it, and no domain, messaging-unit or key-store
    restriction is stated (§3.12.4.1, p69), so the M7 can if it has a
    messaging unit (question 3). **Open:** the signing key, its certificate
    chain and the `info_buf` layout; nothing in it hashes the OEM or A55
    image, and "installed FW" is not defined further. IMX95RM.
18. **The trusted-imx95 references themselves:** the CST is not cited by
    this page. The "via OTA ADR d12" citations hold against RM00284 Rev. 4.5
    for §2.4 (fuller in §2.4.2), §3.12, §3.13 and §3.22.1 (p98); §3.8 does
    not support the claim once cited for it, and question 12 does not rest
    on it.
19. **The name of go-xkms's seam row for this one.** **Answered** (#50 plan
    question 5): `ele-cross-domain-lock` (go-xkms#1802) for the lock and the
    start check, and `hsm-self-defence` (go-xkms#2655) for the wipe, the
    tenant's lockdown and the signed unlock.

### Questions of the i.MX 95 port

Marked **[#14]** or **[#15]** where the answer belongs to that ADR, both
ACCEPTED on `main`.

- **O1. The loader.** Row `imx95` (#49) has a remoteproc resource table so Linux can load
  and start the M7, while the ref ADR says the M7 is started by the ROM and
  the System Manager, never by remoteproc. If the A55 can load, stop or
  rewrite the M7, H2 fails and nothing here holds. Is remoteproc
  development-only? (imx95 Q19.) **[#14] [#15]** **Answered** (#50 plan question 7): yes. Outside development the M7 is closed to the
  A55. The boot container's `IMX_BOOT=1` image links no resource table
  (`boards/frdm-imx95-m7/profile.mk`; `scripts/test_provenance.py`
  `ItcmSlotBoard`), and the default image, the development one remoteproc
  loads, keeps it. H2 itself is the System Manager's configuration in
  trusted-imx95.
- **O2. Where the policy signature is checked:** micro-ecc in privileged M7
  code (trust ADR option (c)) or the enclave's SIGNATURE_VERIFY. **[#15]**
  **Answered** (#50 plan question 1): micro-ecc in M7 code
  (`src/crypto/soft/verify_p256.c`).
- **O3. The board id.** **[#14]** **Answered** (imx95 Q20): `0x41`, confirmed
  in [`board-id-registry.md`](../boards/board-id-registry.md).
- **O4. Durable state** for the latch, the floor and the record, on an M7 with
  no NVM (question 12; ADR Q8). **[#14]** Answered: the TCM behind an interface, and the durable store as
  option (c), the monotonic counter in the EdgeLock or the ATECC608C
  ([`adr-a6-durable-store.md`](adr-a6-durable-store.md)). Slice 11b-3 carries it.
- **O5. A3 as A2.** Until the enclave offers a lock on go-xkms's store, is
  powering off the A55 an acceptable "keys locked"?
- **O6. May an A55-reported signal corroborate a wipe?** (question 15,
  ADR Q10.) Answered: no. The engine never wipes on a reported signal
  (`src/core/hsm_engine.c`, `decide`), and the reader refuses a set that
  pairs S4 with a wipe (`src/core/hsm_payload.c`).
- **O7. Tamper pins and fuses.** Arming either is the owner's decision; which,
  and when? Answered (#50 plan question 8): no. No
  bench runs on the FRDM-IMX95 (production), so nothing in this row arms a
  tamper pin or burns a fuse; the tamper-pin rework is not done.
- **O8. Gate #7.** engineering.md gates every slice on the AVR end-to-end gate
  unless lifted for this row; is it lifted for slices 3 to 11?
  Answered (#50 plan question 9): the row closes at
  simulator and CI level; the bench becomes its own row (slice 12 leaves
  this row, engineering.md, Slices).
- **O9. The record's reader.** Does go-trusted-platform read A6 over the
  channel, or does it reach the verifier only as go-xkms's evidence? Answered: option (b), go-xkms's
  evidence through the trusted-firmware `xkms` adapter, on a new command id. The
  command id is `HSM_RECORD_READ` (`0x7C`), slice 11b-1. The evidence through
  the adapter is row `device-security-event-evidence` (#283): the
  version-2 alias certificate carries the record's digest, taken at each
  `ATTEST_CERT`, and the xkms adapter reads the record and checks it against
  that digest (`xkms/avr/record.go`, #1446); see
  `docs/xkms-adapter/engineering.md`, "Requirements:
  device-security-event-evidence".
- **O10.** The policy-format questions, ADR Q1–Q11, stand as written there.
- **O11. The A4 store and the NDA documents.** Questions 4, 5 and 19:
  answered (#50 plan question 5): the A55 off first, then go-xkms deletes the
  keys at its next start on the M7's signed request; until slice 11 the board's
  A4 answers `TFW_ERR_UNSUPPORTED` and sends nothing. The A6
  durable store's questions, `adr-a6-durable-store.md` Q1 to Q4, and the
  ids from IMX95RM and IMX95SRM (#257): answered (#50 plan questions 6 and 10): they wait on the NXP manuals (IMX95RM,
  IMX95SRM).
