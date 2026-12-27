# AVR Device Backend — API

> **Status: NORMATIVE** · Scope: trusted-firmware · Feature: `xkms-adapter` · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

## Transports

| Transport | Reachable |
|---|---|
| Embedded Go API | **yes** |
| REST | no |
| gRPC | no |
| MCP | no |
| CLI | no |
| SDK (`sdk/go`) | no — `sdk/go` is Layer 0 and carries no AVR backend symbols; the wire client is `tfw.Device` |
| Go module `github.com/jeremyhahn/trusted-firmware/xkms` | **yes** — `avr.NewBackend`, `avr.NewKeyProvider`, and the `AVR`-prefixed re-exports in package `xkms` |
| go-xkms backend registry | **yes** — registered as type `tfw` by `xkms/register.go` |
| ACME `device-attest-01` | indirectly — the caller forwards `Attestation.Chain` (leaf first, the device's `CertificateDER` verbatim) as the `x5c` of `dice`-format evidence |

The backend is not served over a network transport by this repository. It
registers with go-xkms, so a daemon that links package `xkms` and puts an attached
`*tfw.Device` in `AutoConfig.BackendConfigs["tfw"]` can construct it; opening the
port is the host program's job. A daemon configuration that names a device's
serial port, and the lifetime of the link over it, is a decision for the daemon's
owner — which port belongs to which tenant, what happens when the device is
unplugged mid-request, whether one process may hold two devices.

## Registration

```go
import (
    tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
    _ "github.com/jeremyhahn/trusted-firmware/xkms" // registers "tfw" in init
    "github.com/jeremyhahn/trusted-firmware/xkms/avr"
    goxkms "github.com/jeremyhahn/go-xkms/pkg/xkms"
)

err := goxkms.AutoInitialize(&goxkms.AutoConfig{
    BackendConfigs: map[goxkms.BackendType]map[string]interface{}{
        goxkms.BackendType(avr.BackendType): {
            avr.ConfigKeyDevice: tfw.New(port), // required: *tfw.Device
            avr.ConfigKeyConfig: avr.DefaultConfig(), // optional: *avr.Config
        },
    },
    // ... the rest of go-xkms's configuration
})
```

The `init` registers both `tfw` and `avr` and panics if either name is already
registered. `RegisterAVRBackend` and `RegisterAVRLegacyBackend` are exported, but
`init` has already called them; a second call returns an error satisfying `errors.Is(err, types.ErrBackendTypeRegistered)`. A value of the wrong
type under either key fails with `ErrInvalidFactoryConfig`, and a missing device
with `ErrNilDevice`.

## Embedded Go API

```go
import (
    tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
    "github.com/jeremyhahn/trusted-firmware/sdk/go/serialport"
    "github.com/jeremyhahn/trusted-firmware/xkms/avr"
    "github.com/jeremyhahn/go-xkms/pkg/types"
)

port, err := serialport.Open("<port>", 115200)   // the caller's link
if err != nil {
    return err
}
defer port.Close()

backend, err := avr.NewBackend(ctx, avr.DefaultConfig(), tfw.New(port))
if err != nil {
    return err
}
defer backend.Close()

level, err := backend.AttestLevel()          // what the device's tier establishes
algs := backend.Algorithms()                 // what the element can actually perform
key, err := backend.GetKey(ctx, &types.KeyAttributes{CN: avr.DefaultKeyCN})
```

### Attestation

```go
// The challenge is SHA-256 of the ACME key authorization. Hash it HERE and
// nowhere else -- one function so a device, a provisioning tool and a verifier
// cannot each hash something slightly different.
nonce := deviceattest01.DICENonce(keyAuth)

result, err := backend.AttestKey(ctx, &types.KeyAttributes{CN: avr.DefaultKeyCN}, nonce)
if err != nil {
    return err                                // a device that cannot answer is not a pass
}
att := result.(*avr.Attestation)

att.CertificateDER        // forward these bytes verbatim; never re-encode them
att.Chain                 // x5c, leaf first: CertificateDER, then the configured Intermediates
att.Claims.Nonce          // the challenge, already matched in constant time
att.Claims.Other[256]     // the ueid, as the raw CBOR the device encoded
att.Claims.Other[273]     // the measurement (application evidence, else the firmware's), likewise
att.AttestLevel           // from the device's crypto tier
att.Anchored              // false means no roots were configured -- not that anchoring failed
att.SecurityEvents        // the security-event record, checked against the claims set's digest; nil on version 1
```

`Attestation.SecurityEvents` (`*avr.SecurityEventRecord`: `Entries`, `Count`,
`Dropped`, `ClaimsSet`, `Digest`) is read only when the verified claims set
carries `submods` with the record's Detached Submodule Digest (`"a6"`, #283);
a version-1 claims set sends no `HSM_RECORD_READ` and leaves it nil. A backend
whose device is reached over the Ethernet link sets
`AttestationConfig.NetworkLink` (`network_link`): that link's allow-list
(`src/proto/link_eth.h`, SPEC ethernet-transport) keeps `HSM_RECORD_READ`
serial-only, so `AttestKey` cannot deliver the record a version-2 claims set
describes there and refuses it with `ErrSecurityEventsUnavailable`. A caller
that wants the certificate alone, an enrolment, sets
`AttestationConfig.CertificateOnly` (`certificate_only`): `AttestKey` then
reads no record on any link, verifies the version-2 claims set whole, digest
claim included, and leaves `SecurityEvents` nil; the record is read over
serial (`tfwctl hsm-records`). The record
is read under the same hold of the wire as the certificate, and its Claims-Set
(go-xkms `securityevent.Encode`) must digest to the claim, compared in constant
time. On a mismatch, or replies that disagree on `Count` or `Dropped`,
`AttestKey` takes the certificate and the record once more and then refuses
with `ErrSecurityEventMismatch`.

Anchoring is configured, not passed per call:

```go
cfg := avr.DefaultConfig()
cfg.Attestation = &avr.AttestationConfig{
    TrustStore:    &truststore.Config{ExternalRootPaths: []string{"/etc/xkms/avr-roots.pem"}},
    Intermediates: [][]byte{deviceIDCertDER},   // the device has nowhere to keep these
}
```

A trust store that will not load fails `NewBackend`, not the first attestation:
discovering it later would mean discovering it in front of a device waiting to
enrol.

`xkms/avr` reaches the wire only through the SDK's root package. The `serialport` subpackage above is the
caller's choice and brings `go.bug.st/serial` into the caller's graph, not into
this one — any `io.ReadWriter` will do, including a pty or a subprocess pipe.

`backend` satisfies both `types.KeyProvider` and `types.AttestingKeyProvider`,
so it composes anywhere either interface is accepted. It is safe to use from
several goroutines: every command is serialised on the link, and a multi-frame
exchange such as `AttestKey` stays contiguous.

### Finalize

`backend.PossessionSigner(att)` returns the `crypto.Signer` that proves possession
of the attested key. It asks the device for `Device.AttestCSR` and returns a
signature only when it verifies over the digest it was asked to sign. A hash
other than SHA-256 or a digest that is not 32 bytes returns
`ErrSigningUnsupported` before the device is asked; any other digest returns
`ErrPossessionMismatch`. `PossessionSigner` returns `ErrInvalidAttestation` for
a nil `att` or one without a certificate, a key that is not P-256, or a nonce
that is not `tfw.AliasNonceLen` bytes, and `ErrUnsupportedByDevice` for a device
whose CAPS lists no `ATTEST_CSR`. An attestation this backend did not produce
fails in one of three ways: `PossessionSigner` returns `ErrInvalidAttestation`
when the alias certificate's issuer is not in its chain; `Sign` returns
`ErrInvalidArgument` when its nonce is not the device's latest, because the
device refuses `ATTEST_CSR` with `TFW_ERR_BAD_ARGC` (`src/caps/alias.c`,
`tfw_alias_measurement_for`); otherwise `Sign` returns `ErrPossessionMismatch`.

### Through package `xkms`

A consumer that wants one import for the backend uses the root package, which
aliases the `avr` declarations rather than copying them:

```go
import (
    tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
    xkms "github.com/jeremyhahn/trusted-firmware/xkms"
)

backend, err := xkms.NewAVRBackend(ctx, xkms.DefaultAVRConfig(), tfw.New(port))
if errors.Is(err, xkms.ErrAVRNoDeviceKey) {
    // a part with no crypto provider to hold an identity
}
```

Each `avr.<Name>` is `xkms.AVR<Name>` and each `avr.Err<Name>` is
`xkms.ErrAVR<Name>`; `NewAVRBackend` and `DefaultAVRConfig` are `avr.NewBackend`
and `avr.DefaultConfig`. Two errors are not re-exported and need an import of
`xkms/avr`: `avr.ErrDeviceIDKeyMismatch` and `avr.ErrSecurityEventsUnavailable`.
The device comes from `trusted-firmware/sdk/go` directly, which this module does
not re-export.

`Config.RequestTimeout` is applied to the device as well as to each call's
context, so a 60-second timeout waits 60 seconds on a device that is slow rather
than the SDK's own 10-second default.

## Backend type

The backend's type, and its keys' store type, is `"tfw"` (`avr.BackendType`,
re-exported as `xkms.AVRBackendType`), the name this adapter registers with
go-xkms. go-xkms has no type of its own for this device: consumers name
the registered `tfw`, and a Key ID reads `tfw:...`. The adapter also registers
`"avr"` (`avr.LegacyBackendType`, `xkms.AVRLegacyBackendType`, built by
`avr.NewLegacyKeyProvider`), so a configuration naming `BackendConfigs["avr"]`
and a stored Key ID beginning `avr:` still resolve: that backend reports `avr` as
its type and its key's store type.

## Other exported names of `xkms/avr`

| Name | What it is |
|---|---|
| `Algorithm` | a signature algorithm name (string) |
| `AlgorithmECDSAP256SHA256`, `AlgorithmEd25519`, `AlgorithmHMACSHA256` | `"ecdsa-p256-sha256"`, `"ed25519"`, `"hmac-sha256"` |
| `Algorithms` | the device's CAPS algorithm bitmap |
| `Algorithms.Can(alg)` | whether the device can perform `alg` |
| `Algorithms.Named()`, `Algorithms.Unnamed()` | the algorithms this host names, in a stable order; the bits it does not |
| `Algorithms.Empty()`, `Algorithms.Set()`, `Algorithms.String()` | no algorithm claimed (firmware before the bitmap); the raw bitmap; the SDK's rendering |
| `FormatDICE` | the attestation format `AttestKey` produces |
| `DefaultRequestTimeout` | 30 s, the bound on one command |
| `Config.Validate()` | checks a configuration and fills in its defaults |
| `Backend.Type()` | the name the backend was constructed under, `tfw` or `avr` |
| `Backend.Capabilities()` | go-xkms capabilities, from what the device reported |
| `Backend.Caps()` | the device's CAPS reply, read at construction |
| `Backend.Identity(ctx)` | the element's serial, revision and zone locks, as an `*Identity` |
| `Backend.Health(ctx)` | the device's uptime, free RAM and reset cause, as a `*Health` |
| `Backend.ListKeys(ctx)` | the one key the device holds, or none without a crypto provider |
| `Backend.GenerateKey`, `DeleteKey`, `RotateKey`, `Decrypter` | refused: `ErrGenerationUnsupported`, `ErrDeletionUnsupported`, `ErrRotationUnsupported`, `ErrDecryptionUnsupported` |
| `Identity` | `Serial`, `SerialBytes`, `Revision`, `ConfigLocked`, `DataLocked` |
| `Identity.Provisioned()`, `Identity.String()` | both zones locked; a log line |
| `Health` | `Uptime`, `FreeRAM`, `ResetCause` |
| `DeviceKey.Public()`, `Slot()`, `CN()`, `Equal(other)` | the identity public key, its element slot, its common name; same slot and point |

| Error | Text |
|---|---|
| `ErrNilConfig` | `avr backend: nil configuration` |
| `ErrNilDevice` | `avr backend: nil device` |
| `ErrInvalidFactoryConfig` | `avr backend: invalid factory configuration` |
| `ErrMissingKeyCN` | `avr backend: key common name is required` |
| `ErrInvalidSlot` | `avr backend: invalid element slot` |
| `ErrBackendClosed` | `avr backend: closed` |
| `ErrInvalidKeyAttributes` | `avr backend: invalid key attributes` |
| `ErrUnknownKey` | `avr backend: unknown key` |
| `ErrInvalidNonce` | `avr backend: attestation nonce is not the enrolment width` |
| `ErrTrustStoreInit` | `avr backend: trust store initialization failed` |
| `ErrSigningUnsupported` | `avr backend: the device signs no host-supplied digest` |
| `ErrInvalidAttestation` | `avr backend: not an attestation this backend produced` |
| `ErrPossessionMismatch` | `avr backend: the device signed a different possession request` |
| `ErrDeviceIDKeyMismatch` | `avr backend: the alias certificate does not carry the provisioned DeviceID key` |
| `ErrSecurityEventsUnavailable` | `avr backend: the security-event record the claims set describes cannot be read over this link` |
| `ErrSecurityEventMismatch` | `avr backend: the security-event record does not match the digest the alias certificate carries` |
| `ErrDecryptionUnsupported` | `avr backend: decryption not supported` |
| `ErrGenerationUnsupported` | `avr backend: key generation is a provisioning operation` |
| `ErrDeletionUnsupported` | `avr backend: the element's key cannot be deleted` |
| `ErrRotationUnsupported` | `avr backend: key rotation not supported` |
| `ErrMalformedCertificate` | `avr backend: device returned an unparseable certificate` |
| `ErrProtocolVersion` | `avr backend: device speaks an unsupported protocol version` |
| `ErrUnknownCryptoTier` | `avr backend: unrecognised crypto tier` |
| `ErrNoDeviceKey` | `avr backend: device has no crypto provider` |
| `ErrInvalidDevicePoint` | `avr backend: device returned an invalid public point` |
| `ErrDeviceUnreachable` | `avr backend: device did not answer` |
| `ErrDeviceProtocol` | `avr backend: unreadable reply from device` |
| `ErrDeviceRefused` | `avr backend: device refused the command` |
| `ErrCommandUnavailable` | `avr backend: this firmware carries no handler for the command` |
| `ErrNotProvisioned` | `avr backend: device has no provisioned identity` |
| `ErrDeviceCrypto` | `avr backend: device crypto provider failed` |
| `ErrAuthRequired` | `avr backend: command requires an authenticated session` |
| `ErrDeviceBusy` | `avr backend: device peripheral busy` |
| `ErrProtectedRegion` | `avr backend: target is platform-reserved on the device` |
| `ErrDeviceInternal` | `avr backend: device reported an internal error` |
| `ErrUnsupportedByDevice` | `avr backend: unsupported on this build or part` |
| `ErrElementUnreachable` | `avr backend: secure element did not answer its bus` |
| `ErrInvalidArgument` | `avr backend: argument outside the range the wire carries` |

The device's wire status maps onto the device errors in `xkms/avr/device.go`;
a status with no mapping is `ErrDeviceRefused`.
