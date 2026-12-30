# AVR Device Backend — Architecture

> **Status: NORMATIVE** · Scope: trusted-firmware · Feature: `xkms-adapter` · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

## The problem

A classic AVR part with a secure element on its I2C bus has a real identity: a
P-256 keypair generated inside the element on a provisioning jig, whose private
half has no path out. That identity is worth the same things every other
hardware identity in this library is worth — an enrolment record, an attestation
level a policy can act on, a device a CA can issue to.

What it is not is a general key store. The part has 2 KB of RAM, no clock, and a
wire protocol with 64-byte payloads. Presenting it as an ordinary backend that
"just happens to be slow" would have callers ask it for an RSA key, a decryption
or a signature over a digest they chose, and get a failure at the point where
they had already committed to it.

## Shape chosen: a read-only key provider that reports from the device's CAPS reply

`xkms/avr` (module `github.com/jeremyhahn/trusted-firmware/xkms`) implements `types.KeyProvider` and `types.AttestingKeyProvider`
(`AttestKey`). Every answer it gives about the device comes from the device's own `CAPS` reply, read once at
construction and cached; every operation the part cannot perform refuses with a
sentinel that says which permanent property of the part or the protocol refuses
it.

```
caller ──opens link──► io.ReadWriter
                          │
             tfw.Device (trusted-firmware/sdk/go)   ◄── owns the wire
                          │
                   avr.Backend  ──► types.KeyProvider, types.AttestingKeyProvider
```

## Where it lives, and how go-xkms finds it

go-xkms defines the plug-in interfaces and implements standards, and a firmware
we wrote ships its xkms integration as an adapter module in its own repository.
So this backend lives in
`trusted-firmware`, in the `xkms/` module, and sits above both of its
dependencies: it imports go-xkms (Layer 3, pinned in `xkms/go.mod`) and
`sdk/go` (Layer 0). `quicbaasd` registers it in its composition (go-quicbaas row
`hardware-backend-composition`), and nothing else imports it. It is a
module of its own, not part of `sdk/go`, because go-xkms and go-trusted-platform
import `sdk/go` and it must stay free of in-house dependencies.

Package `xkms` (`xkms/register.go`) registers the backend in an `init`, through
go-xkms's `RegisterExternalBackend`, under the type `tfw` with `avr.NewKeyProvider`
as the factory. A program that blank-imports the package gets `tfw` as a backend
type that go-xkms's `AutoInitialize` constructs from
`AutoConfig.BackendConfigs["tfw"]`, whose entries are the attached `*tfw.Device`
and an optional `*avr.Config`. It registers no other type: `avr` names the device
family, and go-xkms refuses a configuration or a Key ID that uses it as a backend.

## The link

The backend does not own the link. A device is one physical thing with several
concerns on it, and the code that opened the port is the code that should close
it; `Close` marks the backend closed and leaves the port alone.

It does own the **conversation** over that link, and has to. `tfw.Device`
is a strict request/response client with no locking of its own — one sequence
number, one receive buffer, one event list — while `types.KeyProvider` requires
a thread-safe implementation, so the backend serialises every command on a
mutex, one for each device and shared by every backend built on it, and holds it
across the whole of a multi-frame exchange. For the same
reason it applies `Config.RequestTimeout` to the device rather than only to each
call's context: `Do` derives its read deadline from the device's own timeout and
sees a context only between reads, so a deadline that never reached the device
would not be the deadline the read got.

## The boundary with trusted-firmware

`trusted-firmware` owns the AVR wire protocol, the firmware that speaks it and
the host SDK for it (`sdk/go`). This module sits in the same repository and still
owns none of those: it reaches the wire only through `sdk/go`, at the version
`xkms/go.mod` requires. Every byte that reaches
the wire is put there by an SDK call — there is no frame built here, no command
id declared here, no reply layout parsed here.

That boundary is what decides what this feature contains. Where the SDK has no
call, the capability is absent and says so, rather than being reconstructed from
the firmware's headers. A second copy of a wire format is a copy that drifts,
and the half that drifts is always the one nobody is testing against real
firmware.

Where this backend is constructed and called during enrolment, and what
go-quicbaas and go-trusted-platform owe it, is
[`../device-onboarding/architecture.md`](../device-onboarding/architecture.md).

## Why `Capabilities.Keys` is false

`Keys` reads as "generates and stores keys". This backend does neither: the
identity is created on a provisioning jig, inside an element whose zones are
then locked irreversibly, by firmware that is replaced before the part ships.

The backend declares no `Capabilities.KeyAlgorithms` either. go-xkms's
`BuildAlgorithmsResponse` builds its algorithm list from each backend's
`KeyAlgorithms`, so it advertises nothing on this device's behalf. A host that
negotiated a peer onto an algorithm the element cannot perform would fail at the
moment it mattered most.

Callers that want to know what the device can perform call `Backend.Algorithms`,
which answers from the device's own capability bitmap.

## Why `Capabilities.Attestation` reads `CAPS`

go-xkms hands `Attestation` to its clients as it stands, so a `true` the part
cannot honour is the same late failure as `Keys`. It is true only when four
things in the `CAPS` reply agree: `FeatureAttest`, the firmware built with
attestation at all; `FeatureAliasCert`, because `ATTEST_CERT` is compiled in
only beside an asymmetric key; the ECDSA P-256 bit, the one alias signature
algorithm `AttestKey` accepts; and a tier with a key. `FeatureAttest` alone does
not count: it is the evidence frame, which an HMAC signer serves too. A firmware
older than the algorithm bitmap claims no algorithm and so no attestation.
`AttestKey` gates on the same answer (see
[`AttestKey` gates on `CAPS`](#attestkey-gates-on-caps)).

## Attestation

`AttestKey` asks the device to mint an alias certificate for a challenge —
`ATTEST_CERT`, which the SDK pages internally — and checks what came back.

```
verifier nonce = SHA-256(ACME key authorization)       32 bytes
        │        deviceattest01.DICENonce
        ▼
   device mints and signs an alias certificate, carrying the nonce in
   the eat_nonce claim of tcg-dice-UCCS-evidence
        │
        ▼
   parse → dice.Verify (P-256 device-signed leaf, UCCS extension,
   constant-time nonce compare, anchor when roots or a DeviceID key are configured)
```

The nonce check is **unconditional**. The device has no clock, so that nonce is
the only thing separating a live answer from a replayed recording, and a
mismatch refuses. Anchoring is conditional, because the anchor, a trust store or
the provisioned key in `AttestationConfig.DeviceIDKey`, belongs to whoever
configured it and a device on a bench may have neither; `Attestation.Anchored`
reports which happened and never conflates "no anchor configured" with
"anchored". A version-2 claims set is the exception: go-xkms never accepts one
unanchored, so with no anchor configured `AttestKey` refuses it.

This host never hashes the key authorization. `deviceattest01.DICENonce` is the
one place that hashing happens, so a device, a provisioning tool and a verifier
cannot each hash something slightly different — a trailing newline, the token
rather than the whole authorization — and produce a mismatch whose cause is
invisible from either end. A caller that passes a raw key authorization is
refused for its width.

### How `AttestKey` verifies

`checkAliasCertificate` parses the certificate and, when
`AttestationConfig.DeviceIDKey` is set, refuses a leaf that does not carry that
key. It then makes one `dice.Verify` call with the issued nonce, the configured
roots, the pinned key as the leaf's signer, the permitted flags and
`RequireDeviceSignedLeaf`. The decoded `dice.ClaimsSet` and UEID it returns are
handed to the caller in `Attestation`. The UEID and the measurement (the
application's evidence, else the firmware's) are CWT claims 256 and 273 inside
the `tcg-dice-UCCS-evidence` extension; claim 273 is decoded by go-xkms's
`dice.ApplicationEvidence`, the decoder its enrolment server uses, so a claim
that server would refuse is refused here too. When the verified claims set
carries a security-event digest, `AttestKey` reads the record beside the
certificate and compares the two. It reads none with `CertificateOnly` set, and
with `NetworkLink` alone it refuses the evidence, since that link carries no
record ([`api.md`](api.md#attestation)). Nothing about
the DICE formats is
reimplemented here.

`RequireDeviceSignedLeaf` is needed because the alias certificate is signed by
the DeviceID key in the same element and that key's certificate is not in the
chain, so the generic device-residency rule has no certificate to check the
signature algorithm on. Without it an alias signed with ECDSA-SHA384 would pass a
backend documented to accept the one algorithm the element emits.

The alias certificate carries the critical `tcg-dice-UCCS-evidence` extension
and a non-critical `DiceTcbInfo` (`flags` and `vendorInfo`). `dice.Verify` with
`RequireDeviceSignedLeaf` is the one check.

### Possession and finalize

Finalize needs a signature by the attested key over a request the device builds.
The protocol has no command that signs a host-supplied digest, so
`Backend.PossessionSigner(att)` returns a `crypto.Signer` that asks the device for
`Device.AttestCSR` with the attestation's nonce and returns the signature only if
it verifies, under the attested key, over the SHA-256 digest it was asked to sign.
A hash other than SHA-256, or a digest that is not 32 bytes, is refused with
`ErrSigningUnsupported` before the device is asked. Any other digest — another
document, another nonce, a request for another identity — fails the
verification and is refused with `ErrPossessionMismatch`. `PossessionSigner` refuses a device
without the `FeatureAttestCSR` bit with `ErrUnsupportedByDevice`, before the
challenge is answered.

## Rejected alternatives

**A `crypto.Signer` whose `Sign` always fails.** It would put the discovery that
this device cannot sign at the end of a protocol exchange the caller had already
committed to. `GetKey` returns a `*DeviceKey` that fails the `crypto.Signer`
assertion instead, which puts the discovery where a negotiation can still act on
it.

**Returning an unverified certificate when no anchor is configured.** A
certificate with a version-1 claims set is returned, but only after every check that does not need an anchor
has passed — the challenge above all. What is optional is anchoring, not
freshness. A `nil` trust store never means "skip the nonce". A version-2 claims
set is refused.

**Inferring hardware backing from the attestation feature bit.** The bit says a
command is compiled in. The crypto tier says what the root of trust is. Only the
second is an attestation claim, and a device can report the first with the
second set to software.

**Treating an unrecognised crypto tier as at least as strong as the last one
this host knows.** Tiers extend and never renumber, so a larger number carries
no promise. An unknown tier reports `AttestLevelUnattested` and an error.

**Refusing to attach to a device whose tier or protocol minor is newer than this
host.** That would take a fleet down on a host upgrade alone. A newer minor is
tolerated; an unknown tier attaches and degrades. Only a protocol **major**
mismatch refuses, because past that the frames themselves may not parse.

## `AttestKey` gates on `CAPS`

`AttestKey` answers from the cached `CAPS` before it builds a frame, so it agrees with
`Capabilities().Attestation` and keeps the invariant that
[a refusal costs no round trip](engineering.md#invariants). `CAPS` still says
which refusal applies. With no `FeatureAttest` the firmware was built without
the command: `ErrCommandUnavailable`, a build to change. With `FeatureAttest`
but no `FeatureAliasCert`, P-256 bit or tier with a key: `ErrUnsupportedByDevice`,
a part or tier to change. With a full `CAPS` the request goes to the wire and the
device's own refusal maps as it does without the gate, because `CAPS` is stale only across a
reflash and a new backend reads it again. The tier with no key is still refused
first (`ErrNoDeviceKey`). In `xkms/avr/attestation_test.go`,
`TestAttestKeyRefusesWhereCAPSSaysTheDeviceCannotAttest` pins both pre-frame
refusals with no request sent,
`TestAttestKeyMapsTheDeviceRefusalWhereCAPSSaysItCan` pins the reflash case, and
`TestAttestKeyRefusesWhenTheDeviceHasNoProvider` pins the no-key refusal.
