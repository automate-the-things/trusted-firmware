# Threat model: trusted-firmware

**The device application framework and SDK**. It holds:

- bare-metal AVR firmware in C, and the AVR wire protocol;
- the Layer 0 `sdk/go`: the host side of the wire protocol, with zero dependencies, which **holds no private key**;
- the `xkms` adapter module (the AVR backend), blank-imported only by go-trusted-platform and go-xkey;
- the Cortex-M7 and Cortex-M33 ports (boards are data);
- the OP-TEE vault TA (SPEC row `optee-vault-ta`, in a cycle with go-enclave `arm-trustzone`);
- the SPEC rows `hsm-self-defence` and `imx95`;
- ESP32 QEMU tests.

Related device repositories: trusted-imx95 (the FRDM-IMX95-PRO HSM; the board has not arrived) and trusted-firmware-bmc (planned: a secure BMC on the ESP32-P4, the first application on this SDK).

**This repository is public**.

**Status:** design-level. Code verification is owed.

## Scope

- **In scope:**
  - the device-side firmware and its keys;
  - the wire protocol;
  - `sdk/go`;
  - the `xkms` adapter;
  - firmware build, signing and update;
  - OP-TEE TA design;
  - CI and the hardware bench: gpu-host .91, 4 lanes, with the Arduino and ESP32 devices on VLAN 101.
- **Out of scope:**
  - the xkms service (go-xkms);
  - trusted-imx95 and trusted-firmware-bmc, which get their own models when their SPEC rows are approved. This model lists the threats they inherit.

## Assets

| Asset | Notes |
|---|---|
| F1: device-held keys | Keys in AVR EEPROM or flash, in Cortex-M secure storage, or in an OP-TEE secure-storage TA. The host SDK holds none, so the device is the custodian. |
| F2: firmware images and their signing key | Whoever signs firmware owns every device. |
| F3: the wire-protocol session | Commands to sign, decrypt and generate. |
| F4: OP-TEE TA signing key and the secure-storage key (HUK-derived) | — |
| F5: the CI host cache of the OP-TEE stack | |
| F6: bench devices on VLAN 101 | Shared hardware that CI lanes flash. |

## Actors

- **Legitimate:**
  - xkms through the adapter;
  - TP (`platform-initrd`) and go-xkey over USB;
  - CI lanes that flash bench devices;
  - device owners.
- **Adversaries:**
  - **a person with physical access to the device** (ISP/JTAG/SWD, fuse readout, glitching, power analysis);
  - a malicious USB host;
  - local malware on the host that talks to the device;
  - an attacker who controls a PR's CI job (cache poisoning);
  - a public reader of the repository;
  - another lane on the shared bench.

## Trust boundaries

1. **Host to device** over the wire protocol (USB or serial; the xkms `usb` transport).
2. **Normal world to secure world** (OP-TEE TA; TrustZone-M on M33).
3. **Build to device**: firmware images and flashing.
4. **PR CI to main CI** through the host cache.
5. **Lane to lane on the bench** (VLAN 101).

## Entry points

- The wire-protocol command parser on the device.
- The bootloader or update path.
- Debug interfaces: ISP, JTAG, SWD, UART.
- TA invocation (GlobalPlatform `TEEC_InvokeCommand`).
- CI jobs.
- Bench flashing.

## Threats

| ID | STRIDE | Threat | Existing control (design) | Gap / question | Risk |
|---|---|---|---|---|---|
| TF-1 | S | **An unauthenticated wire protocol.** Any host process that opens the device can ask it to sign or decrypt. | Not stated in the handbook. | Whether the protocol has a session authentication step (a PIN or a paired host key) and replay protection (counters), or relies on local USB access alone. Since the device is the key custodian, this decides the whole model. | H |
| TF-2 | I | **Physical key extraction from AVR.** Classic AVR parts have no secure element: EEPROM and flash are read through ISP or debugWIRE unless the lock bits are set, and lock bits fall to glitching. | Lock bits (assumed). | State the AVR threat boundary plainly: AVR devices are *not* tamper-resistant, so policy must never treat an AVR key as hardware-protected at the level of a TPM or StrongBox. The `hsm-self-defence` row should state its target. | H (if marketed as an HSM) / M |
| TF-3 | T | **Unsigned or downgradeable firmware updates.** | Not stated. | Secure boot and update-signature checking on each architecture; an anti-rollback counter; who holds the signing key (it should be xkms, with a dogfooded ceremony). | H |
| TF-4 | T | **Command parser memory-safety bugs in C** (bare metal, no MMU on AVR). | — | Fuzz the parser (host-built harness), add length checks, and run static analysis in CI. One overflow gives code execution next to the keys. | H |
| TF-5 | I | **Side channels:** timing and power analysis on non-constant-time crypto on 8-bit parts. | — | Constant-time ECC and AES implementations; record what is out of scope. | M |
| TF-6 | E | **OP-TEE TA:** a TA signing key on a dev default, a vulnerable TA, or REE-supplied parameter confusion (shared-memory TOCTOU). | — | Replace the default TA signing key (OP-TEE ships a well-known dev key) with an xkms-held key; copy shared memory once before checking it; check the parameter types. | H |
| TF-7 | T | **CI cache poisoning.** A same-repo PR job builds the OP-TEE stack into the host cache, and main then reads it. | — | A poisoned TEE build would sign TA images or run on bench devices. Split the PR and main caches, and check digests. | H |
| TF-8 | I | **A public repository holding device secrets**, such as test keys that become production keys, or a fuse map. | Public by decision. | Make sure no production key, fuse value or board secret is ever committed; scan the full history. | M |
| TF-9 | E | **Cross-lane interference on the shared bench** (VLAN 101): one lane reflashes or reads another lane's device, or a device on VLAN 101 reaches other hosts. | Lane cap of 4 on gpu-host .91. | Bench devices hold only test keys. VLAN 101 egress is limited. Each device is reset to a known image before every lane. | M |
| TF-10 | S | **A hostile USB host** (for a device moved between hosts) issues commands or reflashes it. | — | The same answer as TF-1 and TF-3: authenticate the session and sign images. | M |
| TF-11 | E | **The host SDK starts holding a private key** and silently drops the zero-dependency property. | If that changes, go-enclave becomes mandatory. | Add a guard test: `make sdk-verify` already fails on in-house modules; also fail on key-material types. | L |
| TF-13 | S | **Inherited by trusted-firmware-bmc.** A secure BMC on this SDK must meet go-trusted-platform TP-5: Redfish TLS, credential rotation and attested firmware. | Planned. | Model it when its SPEC rows are approved. | — |

## Related boundary items

- **Boundary violations:** V25 (the AVR backend still sits in go-xkms `pkg/backend/avr`; ownership is here).
- **Cycles:** `optee-vault-ta` with go-enclave `arm-trustzone`; trusted-imx95 `device-lifecycle` with go-xkms `hardware-root-endorsement`.

## Recommendations (InfoSec proposes; Software applies)

1. **Write the wire-protocol security section:** session authentication, replay counters, and which commands need a PIN or presence (TF-1).
2. **State the tamper class per architecture** in the SPEC: AVR not tamper-resistant; M33 with TrustZone-M; i.MX95 with EdgeLock. Have xkms key policy carry that class so an AVR key cannot satisfy a "hardware" requirement (TF-2).
3. **Signed images on every architecture,** an anti-rollback counter, and the signing key in xkms (TF-3).
4. **Fuzz the C parser in CI** with a host-built harness (TF-4).
5. **Replace the OP-TEE dev TA key** before any non-bench build (TF-6).
6. **Split the PR and main caches** (TF-7).

## Code verification owed

- [ ] Wire-protocol handshake and command authorisation (TF-1).
- [ ] Bootloader and update signature checks (TF-3).
- [ ] Parser bounds checking (TF-4).
- [ ] The OP-TEE TA key in the build (TF-6).
- [ ] The state of the cache split at the current CI template.
- [ ] A full-history scan for key-shaped material (TF-8).

## Basis, method and common threats

### Basis and limits

- **These models are design-level:** they were built from the design documents, not from a read of the source code. Each ends with a list of code verification still owed.
- **No secret values appear in any model.** Paths, shapes and evidence only.
- **Unconfirmed items stay here.** A threat in a model is a hypothesis until it is verified.

### Method

- **Decomposition.** For each model: the assets, the actors, the trust boundaries and the entry points.
- **Threats.** STRIDE per boundary crossing and per entry point. Each threat names its existing control (as the design states it), its gap, and a risk rating.
- **Risk rating.** Impact × likelihood at the project's current stage (alpha, not yet exposed to customers unless stated):
  - **H**: key or tenant-data compromise, or a cross-tenant break, reachable by a realistic actor;
  - **M**: needs an insider, a prior foothold or an unusual configuration, or a lower-impact break;
  - **L**: defence in depth, or hygiene.
- **Recommendations** prefer go-enclave (in-memory material), go-xkms (keys and certificates), go-quicbaas (credentials resolved at use time) and go-trusted-platform (attestation decides who receives what).

### Threats common to every model

These hold for all ten models and are not repeated in each one.

| ID | Threat | Evidence | Risk |
|---|---|---|---|
| C-1 | **Release tampering.** Releases are unsigned and replaceable, and a release tag has been moved once already. A consumer pinned by tag can receive different code. | | H |
| C-2 | **Unsigned history on main.** The signatures rule was removed from the P1 rulesets, and one ruleset requires no signed commits. A forged or unsigned commit is not stopped at merge. | | M |
| C-3 | **Review gate not enforced.** A required check that the ruleset does not require can be bypassed by merge. | Check every P1 ruleset the same way. | M |
| C-4 | **Rewritten or hidden history still served.** Old lineages, blobs included, are still fetchable by SHA from GitHub, and fold refs sit outside the branch view. Secrets removed by a rewrite remain public. | | M |
| C-5 | **CI host trust.** Host-local caches and shared builders written by PR jobs and read by main, and build entitlements on the host. | | M |
| C-6 | **Agentic SDLC injection.** Lane briefs and self-check lists can quote text from fork PRs and review titles, so a crafted title becomes an instruction to a coding agent. | | M |
| C-7 | **Dependency vulnerabilities and private modules.** Known-vulnerable modules, and builds that need private modules (reproducibility and exposure). | mcp-go SSRF | M |
| C-8 | **Duplicated security primitives.** Parallel transports, storage engines, locked memory and SPKI-pin copies outside their owning project mean a fix in the owner does not reach the copy. | V23, V27, V31, V33, V41 | M |
| C-9 | **FIPS posture drift.** FIPS is activated at runtime, so a non-FIPS curve or KDF can be selected silently when activation is missing. | | L |
