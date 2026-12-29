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

The `init` registers `tfw` and panics if the name is already registered.
`RegisterAVRBackend` is exported, but `init` has already called it; a second call returns an error satisfying `errors.Is(err, types.ErrBackendTypeRegistered)`. A value of the wrong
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
att.Ueid                  // claim 256, decoded, type byte included
att.ApplicationEvidence   // the 32 bytes of claim 273, decoded
att.AttestLevel           // from the device's crypto tier
att.Anchored              // false: neither a trust store nor a DeviceIDKey was configured -- not that anchoring failed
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

`AttestationConfig.DeviceIDKey` (`device_id_key`) anchors without a trust store.
It is the provisioned DeviceID public key, a DER SubjectPublicKeyInfo on P-256:
the alias certificate must carry that key and be signed by it, else `AttestKey`
returns `ErrDeviceIDKeyMismatch` or go-xkms's own refusal. An empty value or
another kind of key fails `NewBackend` with `ErrTrustStoreInit`.

A version-2 claims set needs one of the two: with neither configured,
`AttestKey` refuses it with go-xkms's `dice.ErrClaimsSetV2Unanchored`, so
`Anchored` is false only beside a version-1 claims set.

`AttestationConfig.PermittedFlags` (`permitted_flags`) lists the operational
states the check tolerates. The default permits none, so a software root, which
reports `notSecure`, is refused until the caller permits that flag.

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
fails at `Sign`: with `ErrInvalidArgument` when its nonce is not the device's
latest, because the device refuses `ATTEST_CSR` with `TFW_ERR_BAD_ARGC`
(`src/caps/alias.c`, `tfw_alias_measurement_for`), and otherwise with
`ErrPossessionMismatch`.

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
and `avr.DefaultConfig`. The factory `avr.NewKeyProvider` is not re-exported:
`RegisterAVRBackend` registers it. Two errors are not re-exported and need an import of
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
the registered `tfw`, and a Key ID reads `tfw:...`. The adapter registers no other
name. `avr` in the names of this module is the device family, not a backend type:
go-xkms refuses a configuration naming `BackendConfigs["avr"]` with
`ErrFeatureNotCompiled` and a Key ID beginning `avr:` with `ErrInvalidBackendType`,
as long as no other module in the process registers a backend as `avr`.

The key `ListKeys` returns carries `tfw` in `KeyAttributes.Backend`, also from a
backend built with `avr.NewBackend`. A caller that registers such a backend with
go-xkms under a name of its own sets the field to that name before it passes the
attributes to go-xkms, which routes on it.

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
| `Backend.Type()` | `BackendType`, `"tfw"` |
| `Backend.Capabilities()` | go-xkms capabilities, from what the device reported |
| `Backend.Caps()` | the device's CAPS reply, read at construction |
| `Backend.Identity(ctx)` | the element's serial, revision and zone locks, as an `*Identity` |
| `Backend.Health(ctx)` | the device's uptime, free RAM and reset cause, as a `*Health` |
| `Backend.ListKeys(ctx)` | the one key the device holds, its `Backend` field `tfw`; none without a crypto provider or on a tier this host cannot classify |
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

## Exported symbols

Every exported function, type, method, constant and variable of the two public
packages. A row is `pkg.Name`, or `pkg.Type.Method` for a method; names that
share a contract share a row. `make sdk-lint` (through `make api-doc-check`)
fails when a symbol is exported and has no row here, or a row names one that is
gone. `TestAPISurface`, which `make xkms-test` runs, holds the signatures,
struct fields and constant values to the record in `xkms/testdata/api/`.

Until the production release of the platform's version 1 the surface may change
with no migration code; the
record is updated in the same commit.

### `xkms`

| Symbol | Signature | Contract |
|---|---|---|
| `xkms.RegisterAVRBackend` | `func RegisterAVRBackend() error` | Registers the backend with go-xkms as `tfw`. The package's `init` has already called it; a second call is refused with `types.ErrBackendTypeRegistered`. |
| `xkms.NewAVRBackend` | `var NewAVRBackend = avr.NewBackend` | Connects a backend to an already-open device. |
| `xkms.DefaultAVRConfig` | `var DefaultAVRConfig = avr.DefaultConfig` | Returns a configuration addressing the identity key of an ordinary device. |
| `xkms.AVRBackendType` | `const AVRBackendType = avr.BackendType` | The one name the backend registers under, `tfw`. |
| `xkms.AVRConfigKeyDevice`, `xkms.AVRConfigKeyConfig` | `const` `"device"`, `"config"` | The keys of the backend's entry in `AutoConfig.BackendConfigs`: the attached `*tfw.Device`, required, and the `*AVRConfig`, optional. |
| `xkms.AVRDefaultKeyCN` | `const AVRDefaultKeyCN = avr.DefaultKeyCN` | The common name of the identity key when the configuration names none. |
| `xkms.AVRDefaultRequestTimeout` | `const AVRDefaultRequestTimeout = avr.DefaultRequestTimeout` | Bounds one command. |
| `xkms.AVRFormatDICE` | `const AVRFormatDICE = avr.FormatDICE` | The attestation format the backend produces. |
| `xkms.AVRAlgorithm` | `type AVRAlgorithm = avr.Algorithm` | Names one algorithm a device may report. |
| `xkms.AVRAlgorithmECDSAP256SHA256`, `xkms.AVRAlgorithmEd25519`, `xkms.AVRAlgorithmHMACSHA256` | `const` of type `avr.Algorithm` | The algorithms this host has a name for. |
| `xkms.AVRAlgorithms` | `type AVRAlgorithms = avr.Algorithms` | What the device's crypto provider can perform, from its CAPS bitmap. |
| `xkms.AVRAttestation` | `type AVRAttestation = avr.Attestation` | What the device answered and what the host made of it. |
| `xkms.AVRAttestationConfig` | `type AVRAttestationConfig = avr.AttestationConfig` | What an alias certificate must prove. |
| `xkms.AVRBackend` | `type AVRBackend = avr.Backend` | One attached device as a key provider. |
| `xkms.AVRConfig` | `type AVRConfig = avr.Config` | Configures the backend. |
| `xkms.AVRDeviceKey` | `type AVRDeviceKey = avr.DeviceKey` | A handle on the device's identity key; not a `crypto.Signer`. |
| `xkms.AVRHealth` | `type AVRHealth = avr.Health` | The device's runtime state. |
| `xkms.AVRIdentity` | `type AVRIdentity = avr.Identity` | The secure element's hardware identity. |
| `xkms.AVRSecurityEventRecord` | `type AVRSecurityEventRecord = avr.SecurityEventRecord` | The device's security-event record, matched to the digest its alias certificate carries. |
| `xkms.ErrAVRNilConfig`, `xkms.ErrAVRNilDevice`, `xkms.ErrAVRInvalidFactoryConfig`, `xkms.ErrAVRMissingKeyCN`, `xkms.ErrAVRInvalidSlot`, `xkms.ErrAVRTrustStoreInit` | `var` = the `avr` error | Construction is refused. |
| `xkms.ErrAVRBackendClosed`, `xkms.ErrAVRInvalidKeyAttributes`, `xkms.ErrAVRUnknownKey` | `var` = the `avr` error | A call the backend cannot take: after `Close`, with nil attributes, or for a key it does not hold. |
| `xkms.ErrAVRSigningUnsupported`, `xkms.ErrAVRDecryptionUnsupported`, `xkms.ErrAVRGenerationUnsupported`, `xkms.ErrAVRDeletionUnsupported`, `xkms.ErrAVRRotationUnsupported` | `var` = the `avr` error | Operations the backend refuses on every device. |
| `xkms.ErrAVRInvalidNonce`, `xkms.ErrAVRInvalidAttestation`, `xkms.ErrAVRPossessionMismatch`, `xkms.ErrAVRMalformedCertificate`, `xkms.ErrAVRSecurityEventMismatch` | `var` = the `avr` error | An attestation or a proof of possession that does not hold. |
| `xkms.ErrAVRProtocolVersion`, `xkms.ErrAVRUnknownCryptoTier`, `xkms.ErrAVRNoDeviceKey`, `xkms.ErrAVRInvalidDevicePoint` | `var` = the `avr` error | A device this host cannot use for an identity. |
| `xkms.ErrAVRDeviceUnreachable`, `xkms.ErrAVRDeviceProtocol`, `xkms.ErrAVRDeviceRefused`, `xkms.ErrAVRCommandUnavailable`, `xkms.ErrAVRNotProvisioned`, `xkms.ErrAVRDeviceCrypto`, `xkms.ErrAVRAuthRequired`, `xkms.ErrAVRDeviceBusy`, `xkms.ErrAVRProtectedRegion`, `xkms.ErrAVRDeviceInternal`, `xkms.ErrAVRUnsupportedByDevice`, `xkms.ErrAVRElementUnreachable`, `xkms.ErrAVRInvalidArgument` | `var` = the `avr` error | A command that failed: no answer, an unreadable one, or the device's own status. |

### `avr` (`xkms/avr`)

| Symbol | Signature | Contract |
|---|---|---|
| `avr.NewBackend` | `func NewBackend(ctx context.Context, config *Config, device *tfw.Device) (*Backend, error)` | Connects the backend to an already-open device. |
| `avr.NewKeyProvider` | `func NewKeyProvider(config map[string]interface{}) (types.KeyProvider, error)` | The backend's go-xkms factory: builds a `Backend` from `AutoInitialize`'s configuration map. |
| `avr.BackendType` | `const BackendType types.BackendType = "tfw"` | The one name the backend registers under. |
| `avr.ConfigKeyDevice`, `avr.ConfigKeyConfig` | `const ConfigKeyDevice = "device"`, `const ConfigKeyConfig = "config"` | The keys `NewKeyProvider` reads from its configuration map. |
| `avr.DefaultKeyCN` | `const DefaultKeyCN = "avr-device-id"` | The common name of the identity key when `Config` names none. |
| `avr.DefaultRequestTimeout` | `const DefaultRequestTimeout = 30 * time.Second` | Bounds one command. |
| `avr.FormatDICE` | `const FormatDICE = "dice"` | The attestation format the backend produces. |
| `avr.Algorithm` | `type Algorithm string` | Names one signature algorithm a crypto provider may perform. |
| `avr.AlgorithmECDSAP256SHA256`, `avr.AlgorithmEd25519`, `avr.AlgorithmHMACSHA256` | `const` `Algorithm` `"ecdsa-p256-sha256"`, `"ed25519"`, `"hmac-sha256"` | The algorithms this host has a name for. |
| `avr.Algorithms` | `type Algorithms struct` | What a device's CAPS reply says its crypto provider can perform. |
| `avr.Algorithms.Can` | `func (a Algorithms) Can(alg Algorithm) bool` | Reports whether the device can perform `alg`. |
| `avr.Algorithms.Empty` | `func (a Algorithms) Empty() bool` | Reports whether the device claimed no algorithm at all. |
| `avr.Algorithms.Named` | `func (a Algorithms) Named() []Algorithm` | The algorithms the device offers that this host has a name for, in a stable order. |
| `avr.Algorithms.Unnamed` | `func (a Algorithms) Unnamed() tfw.AlgorithmSet` | The bits the device set that this host has no name for. |
| `avr.Algorithms.Set` | `func (a Algorithms) Set() tfw.AlgorithmSet` | The raw bitmap. |
| `avr.Algorithms.String` | `func (a Algorithms) String() string` | Renders the set as the SDK does, an unnamed bit in hex. |
| `avr.Config` | `type Config struct` | Configures the backend. |
| `avr.DefaultConfig` | `func DefaultConfig() *Config` | A `Config` addressing the identity key of an ordinary device. |
| `avr.Config.Validate` | `func (c *Config) Validate() error` | Checks the configuration and fills in the defaults of zero fields. |
| `avr.AttestationConfig` | `type AttestationConfig struct` | Configures what an attestation must prove. |
| `avr.Attestation` | `type Attestation struct` | What the device answered and what this host made of it. |
| `avr.SecurityEventRecord` | `type SecurityEventRecord struct` | The device's security-event record, read beside the alias certificate whose claims set carries its digest. |
| `avr.Backend` | `type Backend struct` | One attached device, presented as an xkms key provider. |
| `avr.Backend.Type` | `func (b *Backend) Type() types.BackendType` | Always `BackendType`, `tfw`. |
| `avr.Backend.Caps` | `func (b *Backend) Caps() tfw.Caps` | The device's CAPS reply as it was read at construction. |
| `avr.Backend.Capabilities` | `func (b *Backend) Capabilities() types.Capabilities` | What the backend can do, derived from what the device said about itself. |
| `avr.Backend.Algorithms` | `func (b *Backend) Algorithms() Algorithms` | What the device's crypto provider can perform. |
| `avr.Backend.AttestLevel` | `func (b *Backend) AttestLevel() (types.AttestLevel, error)` | What the device's crypto tier establishes about the keys behind it. |
| `avr.Backend.AttestKey` | `func (b *Backend) AttestKey(ctx context.Context, attrs *types.KeyAttributes, nonce []byte) (interface{}, error)` | Asks the device for an alias certificate carrying the challenge, and checks what it answered. |
| `avr.Backend.PossessionSigner` | `func (b *Backend) PossessionSigner(att *Attestation) (crypto.Signer, error)` | The signer that proves possession of the attested key at ACME finalize. |
| `avr.Backend.GetKey` | `func (b *Backend) GetKey(ctx context.Context, attrs *types.KeyAttributes) (crypto.PrivateKey, error)` | A handle on the device's identity key, with the public point read from the element. |
| `avr.Backend.ListKeys` | `func (b *Backend) ListKeys(ctx context.Context) ([]*types.KeyAttributes, error)` | The one key the device holds, with `tfw` in `KeyAttributes.Backend` ([Backend type](#backend-type)); none when the device reports no crypto provider or a tier this host cannot classify. |
| `avr.Backend.Health` | `func (b *Backend) Health(ctx context.Context) (*Health, error)` | Reads the device's runtime state. |
| `avr.Backend.Identity` | `func (b *Backend) Identity(ctx context.Context) (*Identity, error)` | Reads the element's serial number, die revision and zone lock state; writes nothing. |
| `avr.Backend.Signer` | `func (b *Backend) Signer(ctx context.Context, attrs *types.KeyAttributes) (crypto.Signer, error)` | Refused: `ErrSigningUnsupported`. |
| `avr.Backend.Decrypter` | `func (b *Backend) Decrypter(ctx context.Context, attrs *types.KeyAttributes) (crypto.Decrypter, error)` | Refused: `ErrDecryptionUnsupported`. |
| `avr.Backend.GenerateKey` | `func (b *Backend) GenerateKey(ctx context.Context, attrs *types.KeyAttributes) (crypto.PrivateKey, error)` | Refused: `ErrGenerationUnsupported`. |
| `avr.Backend.DeleteKey` | `func (b *Backend) DeleteKey(ctx context.Context, attrs *types.KeyAttributes) error` | Refused: `ErrDeletionUnsupported`. |
| `avr.Backend.RotateKey` | `func (b *Backend) RotateKey(ctx context.Context, attrs *types.KeyAttributes) error` | Refused: `ErrRotationUnsupported`. |
| `avr.Backend.Close` | `func (b *Backend) Close() error` | Marks the backend closed; the link belongs to the caller and stays open. |
| `avr.DeviceKey` | `type DeviceKey struct` | A handle on the identity keypair inside the device's element. |
| `avr.DeviceKey.CN` | `func (k *DeviceKey) CN() string` | The common name the key is addressed by. |
| `avr.DeviceKey.Slot` | `func (k *DeviceKey) Slot() uint8` | The element slot the key lives in. |
| `avr.DeviceKey.Public` | `func (k *DeviceKey) Public() crypto.PublicKey` | The device's identity public key. |
| `avr.DeviceKey.Equal` | `func (k *DeviceKey) Equal(other crypto.PrivateKey) bool` | Reports whether `other` is a `DeviceKey` in the same slot with the same public point. |
| `avr.Health` | `type Health struct` | The device's runtime state. |
| `avr.Identity` | `type Identity struct` | The hardware identity of the secure element, as the element reports it. |
| `avr.Identity.Provisioned` | `func (i Identity) Provisioned() bool` | Reports whether both zones are locked. |
| `avr.Identity.String` | `func (i Identity) String() string` | Renders the identity for a log line. |
| `avr.ErrNilConfig`, `avr.ErrNilDevice`, `avr.ErrInvalidFactoryConfig`, `avr.ErrMissingKeyCN`, `avr.ErrInvalidSlot`, `avr.ErrTrustStoreInit` | `var` `error` | Construction is refused. |
| `avr.ErrBackendClosed`, `avr.ErrInvalidKeyAttributes`, `avr.ErrUnknownKey` | `var` `error` | A call the backend cannot take: after `Close`, with nil attributes, or for a key it does not hold. |
| `avr.ErrSigningUnsupported`, `avr.ErrDecryptionUnsupported`, `avr.ErrGenerationUnsupported`, `avr.ErrDeletionUnsupported`, `avr.ErrRotationUnsupported` | `var` `error` | Operations the backend refuses on every device. |
| `avr.ErrInvalidNonce`, `avr.ErrInvalidAttestation`, `avr.ErrPossessionMismatch`, `avr.ErrDeviceIDKeyMismatch`, `avr.ErrMalformedCertificate`, `avr.ErrSecurityEventsUnavailable`, `avr.ErrSecurityEventMismatch` | `var` `error` | An attestation or a proof of possession that does not hold. |
| `avr.ErrProtocolVersion`, `avr.ErrUnknownCryptoTier`, `avr.ErrNoDeviceKey`, `avr.ErrInvalidDevicePoint` | `var` `error` | A device this host cannot use for an identity. |
| `avr.ErrDeviceUnreachable`, `avr.ErrDeviceProtocol`, `avr.ErrDeviceRefused`, `avr.ErrCommandUnavailable`, `avr.ErrNotProvisioned`, `avr.ErrDeviceCrypto`, `avr.ErrAuthRequired`, `avr.ErrDeviceBusy`, `avr.ErrProtectedRegion`, `avr.ErrDeviceInternal`, `avr.ErrUnsupportedByDevice`, `avr.ErrElementUnreachable`, `avr.ErrInvalidArgument` | `var` `error` | A command that failed: no answer, an unreadable one, or the device's own status. |
