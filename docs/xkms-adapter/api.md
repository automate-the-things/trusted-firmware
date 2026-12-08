# AVR Device Backend — API

> **Status: NORMATIVE** · Scope: trusted-firmware · Feature: `xkms-adapter` · Last verified: 2026-12-08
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

The `init` panics if the name `tfw` is already registered. `RegisterAVRBackend`
is exported, but `init` has already called it; a second call returns an error
satisfying `errors.Is(err, types.ErrBackendTypeRegistered)`. A value of the wrong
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

port, err := serialport.Open("/dev/ttyUSB0", 115200)   // the caller's link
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
```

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
that is not `tfw.AliasNonceLen` bytes; a well-formed attestation this backend
did not produce is accepted there and fails at `Sign` with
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

The device comes from `trusted-firmware/sdk/go` directly, which this module does
not re-export.

`Config.RequestTimeout` is applied to the device as well as to each call's
context, so a 60-second timeout waits 60 seconds on a device that is slow rather
than the SDK's own 10-second default.

## Backend type

The backend's type, and its keys' store type, is `"tfw"` (`avr.BackendType`,
re-exported as `xkms.AVRBackendType`). go-xkms's own `types.BackendTypeAVR`
(`"avr"`) names its built-in backend, not this one, until go-xkms#1439 step 3; a
Key ID beginning `avr:` does not resolve to this backend, and a Key ID reads
`tfw:...`.

## Exported symbols

Every exported function, type, method, constant and variable of the module's
two public packages, `xkms` and `xkms/avr`. `xkms/e2e` holds only tests and
`xkms/registration` only a test file; neither is API. A row is `pkg.Name`, or
`pkg.Type.Method` for a method. The contract is the first sentence of the doc
comment, which is where to change it. `make sdk-lint` (through
`make api-doc-check`) fails when a symbol is exported and has no row here, or a
row names one that is gone.

### `xkms` (`xkms`)

Every `AVR`-prefixed name is an alias of the `avr` declaration it names, so a
consumer needs one import; the aliases carry no methods of their own.

| Symbol | Signature | Contract |
|---|---|---|
| `xkms.RegisterAVRBackend` | `func RegisterAVRBackend() error` | Registers the AVR backend with go-xkms's registry hook; `init` has already called it. |
| `xkms.NewAVRBackend` | `var NewAVRBackend = avr.NewBackend` | Connects a backend to an already-open device, reading its CAPS reply once. |
| `xkms.DefaultAVRConfig` | `var DefaultAVRConfig = avr.DefaultConfig` | Returns a configuration addressing the identity key of an ordinary device. |
| `xkms.AVRBackendType` | `const AVRBackendType = avr.BackendType` | The go-xkms backend type the AVR backend registers under: `"tfw"`. |
| `xkms.AVRConfigKeyDevice` | `const AVRConfigKeyDevice = avr.ConfigKeyDevice` | The attached `*tfw.Device` in `BackendConfigs["tfw"]`; required. |
| `xkms.AVRConfigKeyConfig` | `const AVRConfigKeyConfig = avr.ConfigKeyConfig` | The backend's `*AVRConfig` in `BackendConfigs["tfw"]`; optional. |
| `xkms.AVRAlgorithmECDSAP256SHA256` | `const = avr.AlgorithmECDSAP256SHA256` | What a secure element performs, and what the DeviceID keypair is. |
| `xkms.AVRAlgorithmEd25519` | `const = avr.AlgorithmEd25519` | In the vocabulary because the wire defines a bit for it, not because the usual part performs it. |
| `xkms.AVRAlgorithmHMACSHA256` | `const = avr.AlgorithmHMACSHA256` | TCG's DICE Symmetric profile; admits a device to a local trust domain only. |
| `xkms.AVRFormatDICE` | `const AVRFormatDICE = avr.FormatDICE` | The attestation format this backend produces, the same string device-attest-01 uses. |
| `xkms.AVRDefaultKeyCN` | `const AVRDefaultKeyCN = avr.DefaultKeyCN` | The common name the identity key is addressed by when the configuration names none. |
| `xkms.AVRDefaultRequestTimeout` | `const AVRDefaultRequestTimeout = avr.DefaultRequestTimeout` | Bounds one command; generous because a software tier derives keys for seconds. |
| `xkms.AVRAlgorithm` | `type AVRAlgorithm = avr.Algorithm` | Names one algorithm a device may report. |
| `xkms.AVRAlgorithms` | `type AVRAlgorithms = avr.Algorithms` | What the device's crypto provider can perform, from its own CAPS bitmap. |
| `xkms.AVRAttestation` | `type AVRAttestation = avr.Attestation` | What the device answered and what the host made of it. |
| `xkms.AVRAttestationConfig` | `type AVRAttestationConfig = avr.AttestationConfig` | What an alias certificate must prove; nil is the unanchored profile. |
| `xkms.AVRBackend` | `type AVRBackend = avr.Backend` | One attached AVR device as a key provider; deliberately not a general signer. |
| `xkms.AVRConfig` | `type AVRConfig = avr.Config` | Configures the backend: key CN, element slot, per-command timeout, attestation. |
| `xkms.AVRDeviceKey` | `type AVRDeviceKey = avr.DeviceKey` | A handle on the device's identity key; not a `crypto.Signer`. |
| `xkms.AVRHealth` | `type AVRHealth = avr.Health` | The device's runtime state; nothing in it is a timestamp. |
| `xkms.AVRIdentity` | `type AVRIdentity = avr.Identity` | The element's hardware identity: serial, die revision, zone locks. |
| `xkms.ErrAVRNilConfig` | `var = avr.ErrNilConfig` | Construction with no configuration. |
| `xkms.ErrAVRNilDevice` | `var = avr.ErrNilDevice` | Construction with no device; there is no degraded mode. |
| `xkms.ErrAVRInvalidFactoryConfig` | `var = avr.ErrInvalidFactoryConfig` | A `BackendConfigs["tfw"]` value of the wrong type. |
| `xkms.ErrAVRMissingKeyCN` | `var = avr.ErrMissingKeyCN` | An empty key common name, refused rather than defaulted. |
| `xkms.ErrAVRInvalidSlot` | `var = avr.ErrInvalidSlot` | A slot the firmware does not assign to the device identity keypair. |
| `xkms.ErrAVRBackendClosed` | `var = avr.ErrBackendClosed` | Use after Close. |
| `xkms.ErrAVRInvalidKeyAttributes` | `var = avr.ErrInvalidKeyAttributes` | Nil key attributes. |
| `xkms.ErrAVRUnknownKey` | `var = avr.ErrUnknownKey` | A common name that is not the one the device's single key is configured under. |
| `xkms.ErrAVRInvalidNonce` | `var = avr.ErrInvalidNonce` | A challenge that is not the 32-byte enrolment width. |
| `xkms.ErrAVRTrustStoreInit` | `var = avr.ErrTrustStoreInit` | An attestation trust store that would not load; fails construction. |
| `xkms.ErrAVRSigningUnsupported` | `var = avr.ErrSigningUnsupported` | The deliberate absence of a command that signs a host-supplied digest. |
| `xkms.ErrAVRInvalidAttestation` | `var = avr.ErrInvalidAttestation` | A PossessionSigner asked for with an attestation it cannot use. |
| `xkms.ErrAVRPossessionMismatch` | `var = avr.ErrPossessionMismatch` | A possession signature that does not verify over the request the caller built. |
| `xkms.ErrAVRDecryptionUnsupported` | `var = avr.ErrDecryptionUnsupported` | The element's key is a signing identity; the wire defines no decryption. |
| `xkms.ErrAVRGenerationUnsupported` | `var = avr.ErrGenerationUnsupported` | Generating the identity keypair is a provisioning operation. |
| `xkms.ErrAVRDeletionUnsupported` | `var = avr.ErrDeletionUnsupported` | The identity lives in a zone locked irreversibly during provisioning. |
| `xkms.ErrAVRRotationUnsupported` | `var = avr.ErrRotationUnsupported` | A new identity means a new part. |
| `xkms.ErrAVRMalformedCertificate` | `var = avr.ErrMalformedCertificate` | Bytes from the device that are not a certificate this host can parse. |
| `xkms.ErrAVRProtocolVersion` | `var = avr.ErrProtocolVersion` | A device speaking a protocol major this host does not. |
| `xkms.ErrAVRUnknownCryptoTier` | `var = avr.ErrUnknownCryptoTier` | A tier this host cannot classify; the level degrades to unattested. |
| `xkms.ErrAVRNoDeviceKey` | `var = avr.ErrNoDeviceKey` | A device with no crypto provider to hold an identity, or an unclassifiable tier. |
| `xkms.ErrAVRInvalidDevicePoint` | `var = avr.ErrInvalidDevicePoint` | A public point the element returned that is not on the curve. |
| `xkms.ErrAVRDeviceUnreachable` | `var = avr.ErrDeviceUnreachable` | A device that did not answer. |
| `xkms.ErrAVRDeviceProtocol` | `var = avr.ErrDeviceProtocol` | A reply this host could not parse. |
| `xkms.ErrAVRDeviceRefused` | `var = avr.ErrDeviceRefused` | A command the device declined. |
| `xkms.ErrAVRCommandUnavailable` | `var = avr.ErrCommandUnavailable` | A command absent from this firmware build; ordinary for provisioning commands. |
| `xkms.ErrAVRNotProvisioned` | `var = avr.ErrNotProvisioned` | A part with no identity yet. |
| `xkms.ErrAVRDeviceCrypto` | `var = avr.ErrDeviceCrypto` | A cryptographic operation the element failed. |
| `xkms.ErrAVRAuthRequired` | `var = avr.ErrAuthRequired` | An operation the device requires authorization for. |
| `xkms.ErrAVRDeviceBusy` | `var = avr.ErrDeviceBusy` | A device already doing something else. |
| `xkms.ErrAVRProtectedRegion` | `var = avr.ErrProtectedRegion` | An access the device's configuration forbids. |
| `xkms.ErrAVRDeviceInternal` | `var = avr.ErrDeviceInternal` | A fault inside the device. |
| `xkms.ErrAVRUnsupportedByDevice` | `var = avr.ErrUnsupportedByDevice` | A capability this part does not have. |
| `xkms.ErrAVRElementUnreachable` | `var = avr.ErrElementUnreachable` | A secure element the firmware could not talk to. |
| `xkms.ErrAVRInvalidArgument` | `var = avr.ErrInvalidArgument` | An argument the device rejected. |

### `avr` (`xkms/avr`)

| Symbol | Signature | Contract |
|---|---|---|
| `avr.NewBackend` | `func NewBackend(ctx context.Context, config *Config, device *tfw.Device) (*Backend, error)` | Connects the backend to an already-open device; reads CAPS, so a silent device fails here. |
| `avr.NewKeyProvider` | `func NewKeyProvider(config map[string]interface{}) (types.KeyProvider, error)` | The go-xkms factory: builds a Backend from AutoInitialize's per-backend map. |
| `avr.DefaultConfig` | `func DefaultConfig() *Config` | Returns a Config addressing the identity key of an ordinary device. |
| `avr.BackendType` | `const BackendType types.BackendType = "tfw"` | The type this backend registers under, and the backend segment of its Key IDs. |
| `avr.FormatDICE` | `const FormatDICE = "dice"` | The attestation format: an X.509 alias certificate carrying the challenge in its UCCS evidence. |
| `avr.DefaultKeyCN` | `const DefaultKeyCN = "avr-device-id"` | The common name the identity key is addressed by when Config names none. |
| `avr.DefaultRequestTimeout` | `const DefaultRequestTimeout = 30 * time.Second` | Bounds one command. |
| `avr.ConfigKeyDevice` | `const ConfigKeyDevice = "device"` | The attached `*tfw.Device` in NewKeyProvider's map; required. |
| `avr.ConfigKeyConfig` | `const ConfigKeyConfig = "config"` | The backend's `*Config` in NewKeyProvider's map; optional, absent selects DefaultConfig. |
| `avr.Algorithm` | `type Algorithm string` | Names one signature algorithm an AVR crypto provider may perform, in the wire's own names. |
| `avr.AlgorithmECDSAP256SHA256` | `const Algorithm = "ecdsa-p256-sha256"` | ECDSA over P-256 with SHA-256: what a secure element performs. |
| `avr.AlgorithmEd25519` | `const Algorithm = "ed25519"` | Ed25519; reported only when the device itself sets the bit. |
| `avr.AlgorithmHMACSHA256` | `const Algorithm = "hmac-sha256"` | The symmetric identity of TCG's DICE Symmetric profile. |
| `avr.Algorithms` | `type Algorithms struct` | What a device's CAPS reply says its crypto provider can actually perform. |
| `avr.Algorithms.Can` | `func (a Algorithms) Can(alg Algorithm) bool` | Reports whether the device can perform alg; false for an algorithm this host cannot name. |
| `avr.Algorithms.Empty` | `func (a Algorithms) Empty() bool` | Reports whether the device claimed no algorithm at all. |
| `avr.Algorithms.Named` | `func (a Algorithms) Named() []Algorithm` | Returns the offered algorithms this host has a name for, in a stable order. |
| `avr.Algorithms.Set` | `func (a Algorithms) Set() tfw.AlgorithmSet` | Returns the raw bitmap. |
| `avr.Algorithms.String` | `func (a Algorithms) String() string` | Renders the set as the SDK does, with the hex form of any unnamed bit. |
| `avr.Algorithms.Unnamed` | `func (a Algorithms) Unnamed() tfw.AlgorithmSet` | Returns the bits the device set that this host has no name for. |
| `avr.Attestation` | `type Attestation struct` | What the device answered and what this host made of it. |
| `avr.AttestationConfig` | `type AttestationConfig struct` | Configures what an attestation must prove: roots, intermediates, permitted flags. |
| `avr.Backend` | `type Backend struct` | One attached AVR device, presented as an xkms key provider. |
| `avr.Backend.Algorithms` | `func (b *Backend) Algorithms() Algorithms` | Reports what the device's crypto provider can perform, from its CAPS bitmap. |
| `avr.Backend.AttestKey` | `func (b *Backend) AttestKey(ctx context.Context, attrs *types.KeyAttributes, nonce []byte) (interface{}, error)` | Asks the device to mint an alias certificate carrying the challenge, and checks what it answered. |
| `avr.Backend.AttestLevel` | `func (b *Backend) AttestLevel() (types.AttestLevel, error)` | Reports what the device's crypto tier establishes about the keys behind it. |
| `avr.Backend.Capabilities` | `func (b *Backend) Capabilities() types.Capabilities` | Reports what this backend can do, from what the device said about itself. |
| `avr.Backend.Caps` | `func (b *Backend) Caps() tfw.Caps` | Returns the device's CAPS reply as read at construction. |
| `avr.Backend.Close` | `func (b *Backend) Close() error` | Marks the backend closed; the link underneath is the caller's and stays open. |
| `avr.Backend.Decrypter` | `func (b *Backend) Decrypter(ctx context.Context, attrs *types.KeyAttributes) (crypto.Decrypter, error)` | Refused: the wire defines no decryption command. |
| `avr.Backend.DeleteKey` | `func (b *Backend) DeleteKey(ctx context.Context, attrs *types.KeyAttributes) error` | Refused: the identity lives in an irreversibly locked zone. |
| `avr.Backend.GenerateKey` | `func (b *Backend) GenerateKey(ctx context.Context, attrs *types.KeyAttributes) (crypto.PrivateKey, error)` | Refused: generating the identity keypair replaces the device's identity. |
| `avr.Backend.GetKey` | `func (b *Backend) GetKey(ctx context.Context, attrs *types.KeyAttributes) (crypto.PrivateKey, error)` | Returns a `*DeviceKey` handle with the public point read from the element. |
| `avr.Backend.Health` | `func (b *Backend) Health(ctx context.Context) (*Health, error)` | Reads the device's runtime state. |
| `avr.Backend.Identity` | `func (b *Backend) Identity(ctx context.Context) (*Identity, error)` | Reads the element's hardware identity; refused on a production image. |
| `avr.Backend.ListKeys` | `func (b *Backend) ListKeys(ctx context.Context) ([]*types.KeyAttributes, error)` | Returns the one key an AVR device holds, or nothing with no crypto provider. |
| `avr.Backend.PossessionSigner` | `func (b *Backend) PossessionSigner(att *Attestation) (crypto.Signer, error)` | Returns the signer that proves possession of the attested key at ACME finalize. |
| `avr.Backend.RotateKey` | `func (b *Backend) RotateKey(ctx context.Context, attrs *types.KeyAttributes) error` | Refused, for the same reason as DeleteKey. |
| `avr.Backend.Signer` | `func (b *Backend) Signer(ctx context.Context, attrs *types.KeyAttributes) (crypto.Signer, error)` | Refused: the wire defines no command that signs a host-supplied digest. |
| `avr.Backend.Type` | `func (b *Backend) Type() types.BackendType` | Returns the backend type identifier. |
| `avr.Config` | `type Config struct` | Configures the AVR backend. |
| `avr.Config.Validate` | `func (c *Config) Validate() error` | Checks the configuration and fills in defaults; an empty KeyCN is refused. |
| `avr.DeviceKey` | `type DeviceKey struct` | A handle on the identity keypair inside the element; deliberately not a `crypto.Signer`. |
| `avr.DeviceKey.CN` | `func (k *DeviceKey) CN() string` | Returns the common name the key is addressed by. |
| `avr.DeviceKey.Equal` | `func (k *DeviceKey) Equal(other crypto.PrivateKey) bool` | Reports whether other is a DeviceKey in the same slot with the same public point. |
| `avr.DeviceKey.Public` | `func (k *DeviceKey) Public() crypto.PublicKey` | Returns the device's identity public key. |
| `avr.DeviceKey.Slot` | `func (k *DeviceKey) Slot() uint8` | Returns the element slot the key lives in. |
| `avr.Health` | `type Health struct` | The device's runtime state: uptime, free RAM, reset cause; never a timestamp. |
| `avr.Identity` | `type Identity struct` | The hardware identity of the secure element, as the element reports it. |
| `avr.Identity.Provisioned` | `func (i Identity) Provisioned() bool` | Reports whether both zones are locked. |
| `avr.Identity.String` | `func (i Identity) String() string` | Renders the identity for a log line. |
| `avr.ErrNilConfig` | `var ErrNilConfig error` | NewBackend was called with no configuration. |
| `avr.ErrNilDevice` | `var ErrNilDevice error` | NewBackend was called with no device. |
| `avr.ErrInvalidFactoryConfig` | `var ErrInvalidFactoryConfig error` | NewKeyProvider was handed a configuration value of the wrong type. |
| `avr.ErrMissingKeyCN` | `var ErrMissingKeyCN error` | Config.KeyCN was set to the empty string. |
| `avr.ErrInvalidSlot` | `var ErrInvalidSlot error` | Config.Slot names a slot the firmware does not assign to the identity keypair. |
| `avr.ErrBackendClosed` | `var ErrBackendClosed error` | The backend has been closed. |
| `avr.ErrInvalidKeyAttributes` | `var ErrInvalidKeyAttributes error` | Nil key attributes were supplied. |
| `avr.ErrUnknownKey` | `var ErrUnknownKey error` | The requested common name is not the one the identity key is configured under. |
| `avr.ErrInvalidNonce` | `var ErrInvalidNonce error` | The attestation challenge is not the enrolment width. |
| `avr.ErrTrustStoreInit` | `var ErrTrustStoreInit error` | The configured attestation trust store could not be loaded. |
| `avr.ErrSigningUnsupported` | `var ErrSigningUnsupported error` | The device cannot sign a digest the host supplied. |
| `avr.ErrInvalidAttestation` | `var ErrInvalidAttestation error` | PossessionSigner was handed something other than an attestation AttestKey produced. |
| `avr.ErrPossessionMismatch` | `var ErrPossessionMismatch error` | The possession signature does not verify over the digest the caller asked to be signed. |
| `avr.ErrDecryptionUnsupported` | `var ErrDecryptionUnsupported error` | The wire protocol defines no decryption command. |
| `avr.ErrGenerationUnsupported` | `var ErrGenerationUnsupported error` | Key generation is refused. |
| `avr.ErrDeletionUnsupported` | `var ErrDeletionUnsupported error` | Key deletion is refused. |
| `avr.ErrRotationUnsupported` | `var ErrRotationUnsupported error` | In-place rotation is refused. |
| `avr.ErrProtocolVersion` | `var ErrProtocolVersion error` | The device speaks a protocol major this host does not. |
| `avr.ErrUnknownCryptoTier` | `var ErrUnknownCryptoTier error` | Caps.CryptoTier is a value this host has no name for. |
| `avr.ErrNoDeviceKey` | `var ErrNoDeviceKey error` | The device reports no crypto provider, or an unclassifiable tier. |
| `avr.ErrInvalidDevicePoint` | `var ErrInvalidDevicePoint error` | The public point the device returned is not a valid P-256 point. |
| `avr.ErrDeviceUnreachable` | `var ErrDeviceUnreachable error` | The byte stream underneath failed, or the device did not answer in time. |
| `avr.ErrDeviceProtocol` | `var ErrDeviceProtocol error` | The device answered with a frame this host could not read. |
| `avr.ErrDeviceRefused` | `var ErrDeviceRefused error` | The device answered and refused. |
| `avr.ErrCommandUnavailable` | `var ErrCommandUnavailable error` | This firmware build has no handler for the command. |
| `avr.ErrNotProvisioned` | `var ErrNotProvisioned error` | The device has no provisioned identity. |
| `avr.ErrDeviceCrypto` | `var ErrDeviceCrypto error` | The device's crypto provider failed. |
| `avr.ErrAuthRequired` | `var ErrAuthRequired error` | The command needs an authenticated session. |
| `avr.ErrDeviceBusy` | `var ErrDeviceBusy error` | A peripheral on the device was busy. |
| `avr.ErrProtectedRegion` | `var ErrProtectedRegion error` | The target is platform-reserved on the device. |
| `avr.ErrDeviceInternal` | `var ErrDeviceInternal error` | The firmware reported an internal error. |
| `avr.ErrUnsupportedByDevice` | `var ErrUnsupportedByDevice error` | The firmware has the handler and refuses on this build or this part. |
| `avr.ErrElementUnreachable` | `var ErrElementUnreachable error` | The secure element did not answer its bus. |
| `avr.ErrInvalidArgument` | `var ErrInvalidArgument error` | An argument the wire cannot carry. |
| `avr.ErrMalformedCertificate` | `var ErrMalformedCertificate error` | The bytes the device returned are not a certificate this host can parse. |
