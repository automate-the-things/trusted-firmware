# Threat model

> **Status: NORMATIVE** · Scope: the firmware, its protocol and its device identity
> · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

This document says what the device defends against, what it does not, and which
gaps are structural rather than unfinished. A trusted-computing claim that does
not say where it stops is not a claim anyone can act on.

## Attacker classes

| Attacker | Has | Defended |
|---|---|---|
| **Serial peer** | Can send arbitrary bytes to the UART | Partly — see below |
| **Network** | Reaches the gateway, and on an image with a network link the device's TCP connection | On a serial-only image, yes, by construction: it speaks no IP. On a network image, partly: see [the network link](#the-network-link) |
| **Malicious host** | Owns the machine the device is plugged into | No. A host that can command a device can command it |
| **Physical** | Holds the board | Partly. Lock bits raise the cost; they do not stop a determined attacker |
| **Compromised gateway** | Relays for many devices | Partly — see "containment" |

## What the protocol layer defends against today

**Malformed and hostile input.** The framer is a bounded state machine over a
fixed buffer. Ten million random bytes cannot overrun it, wedge it, or make it
report a frame that was not there, and that is asserted under
AddressSanitizer rather than assumed. Every payload read and write is
range-checked with a sticky failure, so a handler that forgets to check still
cannot corrupt anything.

**Structurally impossible frames.** A frame whose opcode claims a status byte
its length leaves no room for is rejected after the CRC and before any accessor
sees it. The CRC does not catch this: a sender can be internally consistent and
still wrong.

**Truncation and desynchronisation.** A partial frame is abandoned after an
idle window rather than absorbing the next good frame's opening bytes.

## What it does not defend against, today

**The serial link is unauthenticated for driving pins.** Anyone who can reach
the UART can drive every pin. For a lighting controller that is a nuisance;
for an actuator it is not. The operator session below does not close that: it
protects the operations it lists, not the command channel in general.

**Some operations require an operator session, on an image that links it.**
Those images are the `atecc608a` tier, except the ATmega328P's
(`TFW_FEATURE_AUTH_SESSION` 0 in its `board_profile.h`); the `auto` tier, where
the gate holds only while the element is the tier in use; the `optiga` tier; and
the ESP32-P4 PoE board. `AUTH_CHALLENGE`/`AUTH_RESPONSE` (0x61/0x62, issue #4)
let a host prove it holds an operator private key: the device issues a
single-use nonce, the host signs `domain||device_serial||nonce` with the
operator key, and the device verifies the P-256 signature against the operator
public key `tfwprov` baked into the platform-reserved EEPROM block. The secure
element does the verification. On the ESP32-P4 it is software, after a check
that the key is the one
[bound to the eFuse secret](../esp32-p4/architecture.md#25-the-operator-session-bound-to-the-efuse-uds).

The session gates:

- `EEPROM_READ` below `EEPROMReservedEnd`. The region holds a hash, a serial and
  the operator public key. A public key does not need secrecy once trusted, but
  a host that has not yet proven it holds the matching private key has no
  business confirming what the anchor even is;
- `EEPROM_WRITE` to the network block;
- `RESET` mode 1, described below;
- `OTA_ACTIVATE` and `OTA_CONFIRM`, which on every tier also need the row key's
  signature from `OTA_AUTH`;
- what an application chooses to put behind `tfw_app_session_ok()`.

`EEPROM_WRITE` below `EEPROMReservedEnd` is refused on every tier, session or
not.

**Residual gap: without the session, the network block has no operator gate.**
The ATmega328P's image does not link the session, so the device accepts a new
network block from any host on its serial port, without the operator key
([#233](../../../../issues/233), [#55](../../../../issues/55);
[ethernet-transport/user.md](../ethernet-transport/user.md)). The same holds on
the soft and `CRYPTO=none` tiers
([ADR](../ethernet-transport/adr-network-peer-binding.md)).

`RESET` mode 1 ("bootloader") is gated by the same session
(`TFW_ERR_AUTH_REQUIRED` without one, checked before anything else about the
request, so an unauthenticated peer learns nothing from the answer). Mode 1
leaves a one-shot request that makes a `tfw-boot` built with `BOOT_OTA=1` open
its OTA session on a healthy device (see
[../secure-boot/api.md](../secure-boot/api.md#update-session-request)). One
built without it ignores the request. Mode 0 is never gated.

What the gate protects is the entry; the OTA session itself is unauthenticated,
and is bounded instead. It ends after an idle timeout, in empty polls and,
independently, in bytes received, so a flood of junk is bounded too; only
accepted `OTA_*` frames restart it. It ends after a ceiling nothing restarts
(60 s of loop iterations, or the application size plus framing and slack in
bytes). And it ends after the first `OTA_END` that fails to verify. The ceiling
matters because an accepted frame is well-formed, not authenticated: a peer that
speaks the grammar can drip valid frames inside every idle window. `tfw-boot`
then falls through to a normal verified boot, and grants nothing, since every
image is signature- and floor-checked. The operator session is lost with the
reset it triggers.

On the soft and `CRYPTO=none` tiers the gate is the permissive no-op, so any
peer on the serial link can request the OTA session. Of the soft rows in
`BOOT_SUPPORTED`, only one, the MPS2 AN505 on QEMU, has a session to open. There
a request alone costs a 10 second delay, and a hostile peer that goes on to send
`OTA_BEGIN` can destroy the running application: pages written before the
session ends are not restored on a single-slot row, so the device falls through
into recovery and needs a signed image. It can never make the device run an
unsigned one.

An operator session lasts until the device resets or its connection ends; there
is no separate inactivity timeout. On a serial-only image the one UART is the
one connection. On an image with a network link, a frame from another connection
closes the session.

**The soft and `CRYPTO=none` tiers have no operator session.**
`AUTH_CHALLENGE`/`AUTH_RESPONSE` are not compiled in there (the same
`TFW_ERR_UNKNOWN_CMD` any other absent feature gets), and the operations above
are ungated by it. The software P-256 verifier in `tfw-boot`
(`BOOT_SIG=p256-soft`, `mk/boot.mk`) checks images, and opens no operator
session. A verifier reading a soft-tier device's `CAPS` already knows this, since
the feature bit is clear. An `auto` image has the bit set on either root, so
there the tier `CAPS` reports is what says whether the gate holds.

### The network link

**The link has no TLS, and the device does not authenticate its peer.** Anyone
on the path can read the traffic or drop the connection. The evidence does not
depend on the link: it is signed over the verifier's nonce.

- An image with a W5100 or W5500, and the STM32H5's with its own Ethernet MAC,
  listens on nothing. It opens one TCP connection to the endpoint in its network
  block, and a peer there gets [an allow-list](../ethernet-transport/cli.md):
  `CAPS`, `APP_INFO`, the three attestation reads and the `OTA_*` staging,
  activation and authorization commands. Pins, EEPROM, `RESET` and the operator
  session stay on serial. What such a peer can do, and what bounds it, is in
  [the peer-binding ADR](../ethernet-transport/adr-network-peer-binding.md).
- The ESP32-P4 PoE board serves the wire protocol
  [on a TCP port](../multi-arch/adr-esp-idf-integration.md), to one host at a
  time.

## What the DeviceID key will sign

Whoever holds the serial line can ask the device for a signature, so what its
identity keys sign for that line is the whole of what it can obtain. For the
line they sign three structures and no others:

1. the `ATTEST` evidence frame, bytes `[0, 73)`, with a 16-byte host nonce;
2. the alias `TBSCertificate` (`ATTEST_CERT`), with a 32-byte host nonce;
3. a PKCS#10 `CertificationRequestInfo` (`ATTEST_CSR`, issue #30), with a
   32-byte host `b`.

On a board with one key the DeviceID key signs all three: there the alias key
is the DeviceID key. Behind the TF-M partition (`src/tz/dice_core.c`) the
DeviceID key signs the first two only. The third names the per-boot alias key
as its subject and is signed with that key, inside the partition, so it proves
possession of the key the certificate certifies (`test/unit/test_dice_core.c`).

**The three-structure limit is the serial interface's.** The partition has an
interface of its own, which non-secure code on the chip can call, and there the
two keys differ:

- The DeviceID key signs the frame and the alias certificate, both built inside
  the partition. No message makes it sign bytes the caller chose.
- The alias key signs the request, and also any 32-byte digest a caller gives
  `ALIAS_SIGN` (`include/tfw/dice_psa.h`). Our non-secure firmware never sends
  that message (`src/tz/dice_client_psa.c`), so no serial command reaches it.

So a signature by the alias key shows that this boot's key made it. It does not
show that the partition built what was signed. The checks are split:

- **The partition checks the message** (`src/tz/tfm/dice_partition.c`): its type
  is one of the six listed, and its vectors have that type's count and sizes. It
  copies the input once into secure memory before use. It does not check what an
  `ALIAS_SIGN` digest is of, nor that a request's nonce has a certificate minted
  for it. The non-secure firmware checks the second.
- **The verifier checks the meaning** (go-xkms, held by
  `xkms/avr/tz_partition_attest_test.go`): the DeviceID certificate registered
  for the device issued the alias certificate; the request verifies under its
  own key, which is the alias certificate's subject; its nonce is this order's;
  and its application evidence and claims are the certificate's.

**The serial line gets signatures over fixed templates with fixed-width host
fields only.** Each structure is built on the device from a template in its own
flash and its own state; the host's only input is a nonce whose width the
dispatcher enforces, inside a field that no value of it can resize or retag. No
serial command signs a host-supplied digest, and none takes a host-supplied
subject, name or extension — a signing oracle over arbitrary bytes is what this
rule exists to prevent. Adding a fourth structure, or any host field that is not
fixed-width, changes this section first.

The three cannot be confused for one another. The frame opens `0x01`, which no
DER SEQUENCE does; the TBS has its `[0]` version tag at offset 4 where the CRI
has INTEGER 0; and the CRI's empty subject `30 00` at offset 7 lies where a
TBS must carry an AlgorithmIdentifier with a mandatory OID. So a signature over
one is never a valid signature over another (`test/unit/test_csr.c` checks all
six directions).

What a hostile host *can* obtain from `ATTEST_CSR` is a CSR naming this device
— the key its alias certificate names, a subjectAltName `permanentIdentifier`
holding the hex of its own UEID, its own measurement — for any `b` it likes.
That is a statement the device makes about itself and nothing else. It proves
possession of the key, not authority to enrol it: the ACME server must still
check that the SAN is the identifier being finalized and that `b` is the value
its own challenge bound
(`docs/dice-attestation/adr-possession-at-acme-finalize.md`). Among the
AVR boards, the ATmega2560's `atecc608a` and `auto` images and the ATmega328P's
element image build the command. The ATmega32U4 and the ATtiny85 do not, so
neither can prove possession at finalize at all.

## Structural limits that will not be fixed

**No AVR in this family has a memory protection unit.** Once the application
runs, it can read all of SRAM. A CDI that transits SRAM is readable by
application code. The element tier therefore keeps its signing key inside the
ATECC608A and zeroizes its CDI buffer as soon as derivation is done. The soft
tier cannot: its CDI keys `tfw_crypto_hmac` and gates every signature (with
`SOFT_ID=hmac`, the ATmega32U4's default, it is the HMAC signing key itself), so
it stays resident in SRAM for the life of the process. Its P-256 DeviceID's seed and
scalar are derived from the UDS for each signature and zeroed after it
(`src/crypto/soft/id_p256.c`). Neither tier derives a per-boot Alias key
(see `docs/dice-attestation/architecture.md`).

**Lock bits are a procedural claim, not a silicon one.** They protect against
external ISP readout, and only if the factory flow actually burns them. They do
nothing about application code reading EEPROM, which is why the EEPROM region
holding platform material is protocol-write-protected rather than merely
documented.

**No secure clock exists.** Certificate validity carries no information and
freshness comes entirely from a verifier-supplied nonce. Any design that needs
the device to know the date is wrong.

**Evidence is bound to a nonce, not to a transport channel.** The platform
binds TLS channel data into a quote's qualifying data so it cannot be replayed
onto another connection. The device has no TLS, on serial or on TCP. The
transcript binding covers the device's segment; the gateway's mTLS terminates at the gateway.
This is weaker than an x86_64 node and is stated here rather than discovered.

## Containment: the gateway relays, it never re-signs

Device evidence is signed by the device and passed through verbatim. A
compromised gateway can therefore lie about **which devices exist** — it can
withhold or invent membership — but it cannot forge **what a given device
measured**. That boundary is deliberate and must be preserved by anything built
on top: a gateway that re-signed evidence would collapse it.

## Why DICE devices do not join the public network directly

The network's admission control rests on a manufacturer-issued endorsement that
cannot be minted. Self-provisioned device identities are cheap to mint if the
provisioning CA leaks, which makes them a Sybil vector against a global network
rather than a local one. Devices attest locally and reach the wider network
through a gateway that is itself attested.

## The deployed product

trusted-firmware is a device application framework and SDK. It includes:

- bare-metal firmware for AVR, Cortex-M and ESP32 boards, and the device wire protocol;
- a host-side Go SDK for that protocol, with few third-party dependencies;
- an adapter that exposes a device to go-xkms as a read-only key provider (in progress);
- two OP-TEE trusted applications for Arm TrustZone-A (in progress): one seals
  and unseals bytes, the other is a vault that stores them.

This threat model describes the product design. Where a control is planned, or
has run only on an emulator, the text says so. The [README](../../README.md)
lists the state of each feature.

## Security properties the product provides

- **The device is the key custodian.** Private keys are held on the device, and the host SDK holds none. A secure element generates its key, and the ESP32's `hmac-p256` tier derives its key from a secret the part draws itself. The AVR soft root derives its key from a secret that [provisioning draws on the host](../device-provisioning/user.md), writes into `tfw-boot` and does not keep. With `SOFT_ID=hmac` the key is symmetric, and [the verifier holds it too](../dice-attestation/architecture.md#the-two-profiles).
- **A device proves which device it is.** Its DeviceID key signs evidence over
  the verifier's nonce and the firmware measurement, and signs
  [only fixed structures](#what-the-deviceid-key-will-sign). Row T13 says what
  that proof is worth.
- **A minimal host SDK.** The SDK has few third-party dependencies, which keeps the attack surface on the host small.
- **A choice of tamper class.**
  - An AVR target offers lock-bit protection only. On the element tier the
    signing key stays inside the ATECC608A.
  - A Cortex-M7 target has no TrustZone-M. It offers MPU guard regions around
    the null page, the stack and `tfw-boot`, run on QEMU only. All its code is
    privileged: the split between privileged and unprivileged code is
    [not built](../cortex-m/adr-trust-model-vs-tf-m.md). The i.MX 95's M7 does
    not use `tfw-boot`, and
    [its enclave tier has not run](../boards/frdm-imx95-m7.md#security-facilities).
  - A Cortex-M33 target offers TrustZone-M isolation when it is built with TF-M
    as its secure world, run on QEMU only. The default image
    [does not separate the application from `tfw-boot`](../cortex-m/architecture.md#trust-boundaries).
  - An ESP32-P4 target (in progress) derives its DeviceID key through the HMAC
    peripheral, from an eFuse secret that
    [software does not read](../esp32-p4/architecture.md#21-the-p-256-deviceid-on-the-p4).
  - The OP-TEE trusted applications offer TrustZone-A isolation, run on
    [QEMU only](../optee-trustzone/architecture.md#boundary). The vault keeps
    bytes in secure-world RAM behind a handle and holds no key. The sealing
    application derives its key on each call from the TA unique key. Neither
    uses secure storage.
- **go-xkms integration (in progress).** The adapter exposes the device to
  go-xkms as a [read-only key provider](../xkms-adapter/architecture.md). It
  reports the device's identity and attestation. It does not generate, rotate or
  delete keys, decrypt, or sign arbitrary digests.

### Cryptography

No page of this repository claims a FIPS 140 validation for any implementation
below, so treat each as not validated.

| Use | Algorithm | Approved by FIPS |
|---|---|---|
| Image signature, DeviceID signature, operator session | ECDSA P-256 with SHA-256, in a secure element or SoC peripheral, or in software (micro-ecc) | Yes, FIPS 186-5 |
| Secure boot v2 on the ESP32-P4, which is ESP-IDF's | RSA-3072 with SHA-256 | Yes, FIPS 186-5 |
| Firmware measurement | SHA-256 | Yes, FIPS 180-4 |
| DICE derivation, and the evidence of a `SOFT_ID=hmac` device | HMAC-SHA-256 | Yes, as a MAC (FIPS 198-1). Its use as the DICE derivation is **not claimed as a FIPS-approved KDF** |
| Sealed blob of the OP-TEE trusted application | AES-256-GCM | Yes, FIPS 197 and SP 800-38D |
| Key of that blob | HKDF-SHA-256 (RFC 5869) | **Not claimed as FIPS-approved** for this use |
| `BOOT_SIG=ed25519-donna`, a size measurement that [no supported row](../secure-boot/cli.md) ships | Ed25519 | Yes, FIPS 186-5 |

The algorithms are described in
[dice-attestation](../dice-attestation/architecture.md),
[secure-boot](../secure-boot/architecture.md),
[esp32-p4](../esp32-p4/architecture.md) and
[optee-trustzone](../optee-trustzone/api.md#the-trusted-application).

## Scope

### Deployment models

- A USB-, serial- or Ethernet-attached device (Ethernet is in progress) used by go-xkms (through the read-only adapter), go-xkey or a platform boot image.
- The OP-TEE trusted applications on an Arm system with TrustZone-A. Today that is QEMU `virt`, and no board.
- Supported architectures: AVR (shipped); Cortex-M (Cortex-M7 and Cortex-M33 first) and ESP32 (both in progress). A board is described by data.

### Assets

| Asset | Notes |
|---|---|
| Device-held keys | In a secure element, EEPROM or flash, in Cortex-M secure storage, or derived from an ESP32 eFuse secret. |
| Firmware images and their signing key | Whoever signs firmware controls the device. The key is [held in go-xkms](../ota/architecture.md#ownership), never here or on a device. |
| The wire-protocol session | Commands to read and write EEPROM, drive pins, request attestation evidence (`ATTEST`, `ATTEST_CERT`, `ATTEST_CSR`) and start an update. No command decrypts, or signs a host's digest. |
| Signing key and sealing key of the trusted applications | On QEMU the signing key is upstream's development key; who signs beyond QEMU is [open](../optee-trustzone/architecture.md#open-questions-for-the-owner). The sealing key is derived on each call and never stored. |

### Actors

- **Legitimate:** go-xkms through the adapter; go-xkey and platform boot images over USB; device owners.
- **Adversaries:**
  - a person with physical access to the device, through debug ports, fuse readout, glitching or power analysis;
  - a malicious USB host;
  - local malware on the host that talks to the device;
  - a normal-world client on the Arm system that runs the trusted applications;
  - whoever obtains the firmware signing key.

### Trust boundaries

1. **Host to device,** over the wire protocol (USB, serial or TCP): T1, T7, T10 and T13.
2. **Normal world to secure world** (OP-TEE, TrustZone-M): T11 and T12.
3. **A firmware image to the device,** at update time: T3 and T14.

### Entry points

- The device's command parser: T10 for malformed input, T1 for well-formed commands.
- The bootloader and update path: T3 and T14.
- Debug interfaces: ISP, JTAG and SWD: T2 and T15. UART carries the wire protocol, and so does TCP on an image with a [network link](#the-network-link): T1 and T10.
- Invocation of the trusted application: T11.

## Threats

The IDs are stable. T4, T5, T6 and T8 are not used, and no row is missing.

| ID | STRIDE | Threat | How the product mitigates it | Residual risk | What the operator must do |
|---|---|---|---|---|---|
| T1 | Spoofing | Any host process that can open the device asks it for attestation evidence or to drive its pins. | The host operating system limits who can open the device node. The DeviceID key signs [three fixed structures only](#what-the-deviceid-key-will-sign). | [The link is unauthenticated for driving pins](#what-it-does-not-defend-against-today). The operator session exists on some images only, and there it gates reserved EEPROM, the network block, entry to the update session and activation, not the pins. | Restrict the device node to the service account with udev rules. Dedicate each device to one host. |
| T2 | Information disclosure | Keys are extracted physically from an AVR device. | Lock bits. On the element tier the signing key stays in the ATECC608A. | **AVR devices are not tamper-resistant.** Lock bits can be defeated by glitching. The Cortex-M33 and TrustZone-A alternatives have run on QEMU only. | Use a Cortex-M33 or TrustZone target for high-value keys. Physically secure AVR devices. |
| T3 | Tampering | Unsigned or older firmware is installed on a device. | On a board with a verifying `tfw-boot`, [the image's signature and a rollback floor](../secure-boot/architecture.md#trust-boundaries) are checked before it runs. | A board without `tfw-boot` does not have this check. It does not stop a write over a programming interface (T15). Where `tfw-boot` has an OTA session and the image has no operator session, a peer can [destroy the application](#what-it-does-not-defend-against-today), not replace it. | Flash devices only from trusted hosts. Lock the debug and programming interfaces after provisioning. |
| T7 | Spoofing, Tampering | A device moved to a hostile USB host is commanded or reflashed. | None against the host itself. With a verifying `tfw-boot`, the host cannot install unsigned or older firmware over the wire protocol (T3). | [A hostile host can command the device](#attacker-classes) while it is attached. A host wired to ISP or debug pins can reflash it (T15). | Treat a device that has been on an untrusted host as compromised: re-provision it. |
| T9 | Information disclosure | Host software built on the SDK starts handling private keys. | The SDK holds no private key by design. | The SDK cannot constrain the application that imports it. An operator session needs the operator's private key on the host's side. | Keep private keys on the device or in go-xkms. |
| T10 | Tampering, Denial of service | A peer sends malformed frames to the command parser. | A bounded framer, range-checked payloads and an idle window: [what the protocol layer defends against](#what-the-protocol-layer-defends-against-today). | The parser checks form, not origin: a well-formed command is obeyed (T1). | As T1. |
| T11 | Spoofing, Elevation of privilege | A normal-world client that should not reach the secure world invokes it. | The vault [refuses public and user logins](../optee-trustzone/api.md#the-vault-trusted-application) and binds each item to its client. The TF-M partition's DeviceID key signs [the evidence frame and the alias certificate only](#what-the-deviceid-key-will-sign); a non-secure caller can have its alias key sign a digest. | The sealing application [accepts any client](../optee-trustzone/api.md#the-trusted-application). On Linux the vault's client is a group, so its members share items. Both secure worlds have run on QEMU only. | Give each vault client its own group. Restrict the TEE device node. |
| T12 | Tampering | An older trusted application, or older secure storage, is put back. | OP-TEE verifies a trusted application's signature when it loads it. None keeps anything [in secure storage](../optee-trustzone/architecture.md#open-questions-for-the-owner), and the vault's items end at reboot, so there is no stored state to put back. | Run on QEMU only, with upstream's development signing key. Who signs beyond QEMU is open. | Do not deploy an image signed with the development key. Control who can write the normal world's file system. |
| T13 | Spoofing | A counterfeit or re-flashed device presents itself as genuine. | The DeviceID key signs [evidence over the verifier's nonce](#what-the-deviceid-key-will-sign), with the firmware measurement. [A device with no registry entry is refused](../device-onboarding/architecture.md#trust-boundaries). | The proof is only as good as the enrolment record, and no real board has a recorded enrolment run ([#7](../../../../issues/7)). With `SOFT_ID=hmac` the [verifier holds the same key](../dice-attestation/architecture.md#the-two-profiles). | Enrol each device on a trusted bench. Verify evidence with a fresh nonce, and compare the measurement. |
| T14 | Spoofing, Tampering | The firmware signing key is lost or stolen. | The key is [held in go-xkms](../ota/architecture.md#ownership), one per board id. The device holds the public half only. | A thief can sign an image that every device of that board id accepts. Without the key, no update can be signed. There is [no key rotation over the wire](../secure-boot/architecture.md#what-this-deliberately-does-not-do). | Protect and back up the key under go-xkms policy. After a loss or theft, re-provision the devices with a new key. |
| T15 | Tampering, Information disclosure | A person with the board reads or writes it over ISP, JTAG or SWD. | On AVR, [lock bits](fuses-and-lockbits.md#what-lock-bits-do-and-do-not-do) stop external access. `make lock-check` verifies them. | Lock bits are [procedural](#structural-limits-that-will-not-be-fixed), and a chip erase clears them. On Cortex-M this project's tools [set no debug lock](../cortex-m/engineering.md). On ESP32 closing JTAG is [undecided](../esp32-p4/engineering.md). | Set the lock bits on AVR. Physically secure every other board. |

## Out of scope

- The go-xkms service: covered by the go-xkms project's own threat model. The [adapter page](../xkms-adapter/architecture.md) draws the boundary.
- Applications built on this SDK, such as a secure BMC or a board-specific HSM: covered by each application's own threat model. T9 covers what the SDK leaves to them.
- Host operating-system security: covered by the threat model of the platform that runs the host. T1 and T7 say what a hostile host can do to the device.
- Laboratory-grade physical attacks on AVR parts, which are not defended against: see T2 and [the structural limits](#structural-limits-that-will-not-be-fixed).
- The build and release process of the firmware: [releasing.md](../development/releasing.md) says how a release is cut and its tags signed, [reproducible-builds.md](../development/reproducible-builds.md#what-a-verifier-does-with-this) how to rebuild an image and compare it with a device's evidence, and [secure-boot](../secure-boot/user.md#install-the-application-under-tfw-boot) how an image is signed. T14 covers the signing key.
