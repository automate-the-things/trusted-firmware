# AVR Device Backend — User Guide

> **Status: NORMATIVE** · Scope: trusted-firmware · Feature: `xkms-adapter` · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

## What this is for

You have a small AVR board running `trusted-firmware` firmware with a secure
element on it. The element holds a P-256 keypair that was generated inside it on
a provisioning bench and cannot be read out. This backend lets a Go program hold
that device as an xkms key provider: read its public identity, and read what the
device says about its own root of trust.

## What you can do with it

- **Find out whether the device's key is really in hardware.** `AttestLevel`
  answers `hardware`, `software` or `unattested`, from the tier the device
  reports about itself.
- **Find out what it can actually compute.** `Algorithms` lists what the
  element's own capability bitmap claims. A typical ATECC608A says ECDSA P-256
  and HMAC-SHA256, and — correctly — not Ed25519: the part has no hardware for
  it.
- **Read the device's public identity, on a bench.** `GetKey` returns a handle
  carrying the P-256 public point, validated against the curve. In the field
  the same key is the one `AttestKey`'s certificate certifies.
- **Ask it to prove it is that device, right now.** `AttestKey` hands it a
  challenge and gets back a certificate the device minted and signed for that
  challenge alone. The challenge is `deviceattest01.DICENonce(keyAuthorization)`
  — hash it with that function, never by hand.
- **Check on the device, over serial.** `Health` gives uptime, free RAM and why the part last
  restarted. A board that keeps reporting a watchdog reset is a board to look
  at.
- **Read the element's serial number, on a bench.** `Identity` also reports
  whether each of the element's two zones is locked. A part with its config zone
  locked and its data zone open is half-provisioned — not a blank, not a
  finished device.

## What you cannot do with it, and why

- **Sign anything of your own.** The protocol has no command that signs a digest
  you supplied, deliberately: a signature over opaque bytes is a signature over
  whatever the holder of those bytes says it is. The device signs only documents
  it builds itself.
- **Generate, delete or rotate the key.** The identity is written on a
  provisioning jig and the element's zones are then locked, irreversibly. A new
  identity means a new part.
- **Decrypt.** The key is a signing identity.
- **Read the element serial from a fielded device.** Those commands are
  compiled out of a production image on purpose. `Identity` works on a
  provisioning image; a device record is keyed on the identity public key
  instead, which a fielded device answers for through `AttestKey`: the alias
  certificate certifies it. `GetKey` reads the same key with `PROV_PUBKEY`,
  which is a provisioning command too.
- **Use the bench calls over Ethernet.** The Ethernet link admits `CAPS`,
  `APP_INFO`, `ATTEST`, `ATTEST_CERT`, `ATTEST_CSR` and the OTA commands,
  nothing else. Over it `Identity`, `Health` and `GetKey` answer
  `ErrCommandUnavailable`, and the connection stays usable: the next
  `AttestKey` succeeds. Building the backend (`CAPS`), `AttestKey` and
  `PossessionSigner` work on it as on serial.
  The security-event record is serial-only: over Ethernet set
  `AttestationConfig.NetworkLink`, and `CertificateOnly` for an enrolment (see
  [`api.md`](api.md#attestation)).
- **Finalize after another attestation.** The device keeps its latest
  certificate's nonce only, so a possession signer for an earlier attestation
  is refused (`ErrInvalidArgument`) once the device has attested to a new
  nonce, over either link. Finalize an enrolment before re-attesting the
  device.

## Reading an error

- `avr backend: this firmware carries no handler for the command` — the ordinary
  answer from a **production** image. Provisioning commands are compiled out on
  purpose: a device that could be re-provisioned over its own serial line would
  have no identity worth trusting. It is not a fault.
- `avr backend: device has no provisioned identity` — the part is blank. It
  refuses to speak for an identity it does not have, which is the right answer:
  evidence that verifies against a shared key proves nothing while looking
  exactly like evidence that proves something.
- `avr backend: device did not answer` — the link. Check the port, the baud
  rate, and whether something else has the device open.
- `avr backend: device speaks an unsupported protocol version` — the firmware's
  protocol **major** differs from this host's. Nothing past the capability reply
  can be trusted to mean what it appears to mean. Upgrade one end.
- `avr backend: unrecognised crypto tier` — the firmware is newer than this
  host. The device still attaches, and `AttestLevel` answers `unattested` with
  this error. No key of it is listed or attested until the host learns the tier
  (the next entry). Upgrade the host.
- `avr backend: device has no crypto provider` — there is no identity key this
  host can address: the device reports no crypto provider, or a crypto tier this
  host does not recognise. `ListKeys` returns none, and `GetKey` and `AttestKey`
  answer this error. On an unrecognised tier, upgrade the host.
- `avr backend: command requires an authenticated session` — the firmware
  answers this command only inside an authenticated session.
- `avr backend: target is platform-reserved on the device` — the write names a
  region the firmware reserves for the platform, and it refuses it.
- `avr backend: secure element did not answer its bus` — the element did not
  acknowledge on its bus: unpowered, absent, or clocked too fast for the wake
  pulse. Look at the bus, not the host.
- `avr backend: device peripheral busy` — a peripheral on the device was busy.
  Try again.
- `avr backend: device refused the command` — the device answered with a status
  this host has no name for: the firmware is newer than this host.
- `avr backend: unreadable reply from device` — a truncated reply, a bad
  checksum or a malformed frame. Usually the link: noise, the wrong baud rate,
  or another reader on the port.
- `avr backend: device crypto provider failed` and
  `avr backend: device reported an internal error` — the device answered and
  says it failed. Note its `Health` and look at the board.
- `avr backend: device returned an invalid public point` — the key the device
  reported is not on P-256. It is refused rather than stored.
- `avr backend: argument outside the range the wire carries` — the call's
  argument cannot be carried, refused before it left the host or by the device
  on arrival.

## When an attestation is refused

The backend checks the alias certificate with go-xkms's `dice.Verify` and hands
its error back unwrapped. The message is
go-xkms's, not this backend's; what each check means to you:

- **The nonce.** The certificate answers some other challenge, compared in
  constant time. The device has no clock, so that nonce is the only thing
  separating a live answer from a recording; this is refused and never
  downgraded to a warning.
- **The device-resident key.** The certificate's key or signature is not what an
  ATECC608A makes. It holds a key only on P-256 and signs only ECDSA-SHA256; the
  backend requires the leaf itself to be device-signed, so an alias signed any
  other way is refused.
- **The chain.** You configured roots and this device does not descend from
  them.
- **The anchor.** The certificate carries a version-2 claims set, the one with
  the security-event digest, and you configured neither a trust store nor
  `DeviceIDKey`. Configure one ([`api.md`](api.md#attestation)).
- **The operational flags.** The certificate claims a state outside the flags
  you permitted (`PermittedFlags` in the attestation configuration).

The backend's own refusals here are these:

- `avr backend: device returned an unparseable certificate` — the bytes the
  device sent are not DER this host can parse, or the certificate's measurement
  claim (273) is missing or not in the shape the firmware emits.
- `avr backend: attestation nonce is not the enrolment width` — the challenge is
  not 32 bytes. Most likely a raw key authorization instead of
  `DICENonce` of one, or the device's *other* nonce: the 16-byte one belongs in
  the evidence frame and means runtime freshness, not enrolment.
- `avr backend: the alias certificate does not carry the provisioned DeviceID key`
  — the certificate's subject key is not the DeviceID key
  `AttestationConfig.DeviceIDKey` pins: the device that answered is not the one
  the configured key was recorded for. Check that the port or address reaches
  the device you mean, and that the key is from that device's provisioning
  record. If both are right, do not enrol or trust the device.
- `avr backend: unsupported on this build or part` — the device's
  `CAPS` lists no alias certificate on an ECDSA P-256 signer, such as the
  ATmega32U4 software-tier image, whose HMAC identity has no public half to
  certify. This is a part or tier to change, not a build.
- `avr backend: the security-event record does not match the digest the alias certificate carries`
  — the record the device returned is not the one its certificate describes, on
  two tries.
- `avr backend: the security-event record the claims set describes cannot be read over this link`
  — `NetworkLink` is set and the device keeps a record, which is read over serial
  only. Set `CertificateOnly` for an enrolment.

Once the chain and the measurement verify, the SDK reads the security-event
digest from the claims set (`tfw.AliasUCCS` and `tfw.SecurityEventDigest`). It
reads the set whole, and its errors begin `tfw: malformed evidence:`:

- `no tcg-dice-UCCS-evidence extension` — the device put its challenge
  somewhere other than where the specification says. There is no fallback to
  another field, deliberately.
- `tcg-dice-UCCS-evidence is not a UccsEvidence`,
  `trailing bytes after the UccsEvidence` — the extension is there and is not
  what the specification says it holds.
- `without oemid (258) and hwmodel (259) the set is version 1 or 2, and is not what the device writes:`
  and a reason, or another claims-set reason — the claims set is not one the
  firmware emits.

## A note about time

The device has no clock. Nothing it reports is a timestamp, and `Health.Uptime`
is not one either — it says how long the part has been running. Freshness is always a
nonce the verifier chose.
