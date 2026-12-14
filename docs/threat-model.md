# trusted-firmware threat model

trusted-firmware is a device application framework and SDK. It includes:

- bare-metal firmware for AVR, Cortex-M7 and Cortex-M33 boards, and the device wire protocol;
- a host-side Go SDK for that protocol, with no dependencies;
- an adapter that lets go-xkms use a device as a key backend;
- an OP-TEE trusted application that acts as a key vault on Arm TrustZone.

This threat model is built from the product design. It covers the firmware and SDK as an operator deploys a device and as host software uses it. A control marked **planned** is part of the design; do not rely on it until the release notes for your version say it is available.

## Security properties the product provides

- **The device is the key custodian.** Private keys are generated and held on the device. The host SDK holds no private key.
- **A minimal host SDK.** The SDK has no third-party dependencies, which keeps the attack surface on the host small.
- **A choice of tamper class.**
  - An AVR target offers lock-bit protection only.
  - A Cortex-M33 target offers TrustZone-M isolation.
  - The OP-TEE vault offers TrustZone isolation, with secure storage keyed from the hardware unique key.
- **go-xkms integration.** A device appears as a go-xkms backend, so its keys are governed by go-xkms key policy and audit.

## Scope

### Deployment models

- A USB- or serial-attached device used by go-xkms, go-xkey or a platform boot image.
- An OP-TEE vault trusted application on an Arm board with TrustZone.
- Supported architectures: AVR, Cortex-M7 and Cortex-M33. A board is described by data.

### Assets

| Asset | Notes |
|---|---|
| Device-held keys | In EEPROM or flash, in Cortex-M secure storage, or in OP-TEE secure storage. |
| Firmware images and their signing key | Whoever signs firmware controls the device. |
| The wire-protocol session | Commands to sign, decrypt and generate keys. |
| The trusted application's signing key and secure-storage key | — |

### Actors

- **Legitimate:** go-xkms through the adapter; go-xkey and platform boot images over USB; device owners.
- **Adversaries:**
  - a person with physical access to the device, through debug ports, fuse readout, glitching or power analysis;
  - a malicious USB host;
  - local malware on the host that talks to the device.

### Trust boundaries

1. **Host to device,** over the wire protocol (USB or serial).
2. **Normal world to secure world** (OP-TEE, TrustZone-M).
3. **A firmware image to the device,** at update time.

### Entry points

- The device's command parser.
- The bootloader and update path.
- Debug interfaces: ISP, JTAG, SWD and UART.
- Invocation of the trusted application.

## Threats

| ID | STRIDE | Threat | How the product mitigates it | Residual risk | What the operator must do |
|---|---|---|---|---|---|
| T1 | Spoofing | Any host process that can open the device asks it to sign or decrypt. | Access is limited to processes that can open the device node, as the host operating system allows. When the device is a go-xkms backend, go-xkms key policy applies. **Planned:** session authentication (a PIN or a paired host key), replay counters, and a PIN or presence requirement on sensitive commands. | Until session authentication is in place, local access to the device node is the access control. | Restrict the device node to the service account with udev rules. Dedicate each device to one host. |
| T2 | Information disclosure | Keys are extracted physically from an AVR device. | Lock bits. **Planned:** key policy carries the device's tamper class, so an AVR key cannot satisfy a "hardware-protected" requirement. | **AVR devices are not tamper-resistant.** Lock bits can be defeated by glitching. | Use a Cortex-M33 or TrustZone target for high-value keys. Physically secure AVR devices. |
| T3 | Tampering | Unsigned or older firmware is installed on a device. | **Planned:** signed images on every architecture, an anti-rollback counter, and a firmware signing key held in go-xkms. | — | Flash devices only from trusted hosts. Lock the debug and programming interfaces after provisioning. |
| T4 | Tampering | A memory-safety bug in the C command parser gives code execution next to the keys. | **Planned:** bounds checks on every command, and fuzzing of the parser with a host-built harness. | AVR has no memory protection, so a parser bug is a key-compromise bug. | Expose a device only to trusted hosts. |
| T5 | Information disclosure | Timing or power analysis recovers keys. | **Planned:** constant-time ECC and AES implementations. | Power analysis on 8-bit parts is not defended against. | Control physical access to devices that hold valuable keys. |
| T6 | Elevation of privilege | The trusted application is signed with a well-known development key, or confused by parameters from the normal world. | **Planned:** the trusted application signed with a product key held in go-xkms; shared memory copied before it is checked; parameter types checked on every invocation. | A board that still uses OP-TEE's default development key accepts any trusted application signed with it. | Replace OP-TEE's default trusted-application signing key in every image you build. |
| T7 | Spoofing, Tampering | A device moved to a hostile USB host is commanded or reflashed. | The same controls as T1 and T3. | — | Treat a device that has been on an untrusted host as compromised: re-provision it. |
| T8 | Elevation of privilege | Debug interfaces are left open in deployment. | — | An open JTAG, SWD or ISP port gives full device access. | Disable or fuse debug interfaces, and set lock bits, before deployment. |
| T9 | Information disclosure | Host software built on the SDK starts handling private keys. | The SDK holds no private key by design. **Planned:** a guard that fails the SDK build if key-material types appear. | — | Keep private keys on the device or in go-xkms. |

## Out of scope

- The go-xkms service.
- Applications built on this SDK, such as a secure BMC or a board-specific HSM, which have their own models.
- Host operating-system security.
- Laboratory-grade physical attacks on AVR parts, which are not defended against.
- The build and release process of the firmware.
