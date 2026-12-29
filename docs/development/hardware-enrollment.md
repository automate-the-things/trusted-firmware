# Hardware enrollment

> **Status: REFERENCE** · Last verified: 2026-12-23
>
> Scope: `make hw-enroll`, `xkms/e2e/hw_enroll_test.go`.
>
> Not a gate. CI has no board and never runs `TestHardwareEnrollment` on one.
> `make xkms-e2e-soft`, in `integration-test-host`, runs the harness's no-board
> tests on `tfwsim`, `tfwsim-auto` and `tfwsim-atecc608a`.

A recorded run shows the certificate each board was issued. `make hw-enroll` makes that run one command. It enrolls a flashed,
provisioned board through device-attest-01, using go-xkms's ACME client and
the same flow as `TestSoftRootEnrollsThroughDeviceAttest01`. It then writes
a run record, which the operator commits.

The harness is `TestHardwareEnrollment` in `xkms/e2e`, and `make hw-enroll`
runs it on a board. `make xkms-test` leaves the `xkms/e2e` package out of its
list: out of the list, not skipped inside it, and
`make xkms-coverage` leaves it out too. `make xkms-e2e-soft` runs by name the
`xkms/e2e` tests that need no board. Run directly with `go test ./e2e` and no
`TFW_HW_DEVICE`, the harness enrolls `tfwsim-atecc608a` over serial and over TCP
and reads back the record each run wrote, which is how a change to it is checked
before a bench run:

```sh
make tfwsim-atecc608a
cd xkms && TFWSIM_DIR=$PWD/../build/host go test -tags codec_json ./e2e/
```

## Which board, which tier

The element tier enrolls by default: a DeviceID key that the device cannot
export signs the evidence. A soft root enrolls only when the run sets
`SOFT_ROOT=1` (see the variables below). It needs an image that links the alias
certificate and `ATTEST_CSR`, as the Mega's default `CRYPTO=auto` does and
`CRYPTO=soft` does not, and a UDS handed over by `tfw-boot`; without one the
device answers `NOT_PROVISIONED`.

| Board | Element | Can enrol |
|---|---|---|
| Arduino Mega 2560 | ATECC608C on the MIKROE-6774 Click board (build name `CRYPTO=atecc608a`) | yes, once the preconditions below are met |
| Arduino Mega 2560 | none: the soft root of the default `CRYPTO=auto` image | yes, with `SOFT_ROOT=1`; no board run is recorded |
| Arduino Nano (ATmega328P) | the same | yes, once the preconditions below are met: its image answers `ATTEST_CSR` (`boards/atmega328p/board_profile.h`), and `size-check` fails any build whose deepest stack path does not fit. It also needs the ISP programmer below. No Nano has enrolled on hardware yet |

The dev-complete criterion is both boards enrolling and
attesting **over Ethernet** against the go-trusted-platform test control
plane. The harness drives a board over serial or over TCP (see Ethernet
below).

## Preconditions

| Precondition | Why |
|---|---|
| ATECC608C on a MIKROE-6774, wired to the board | the element tier; a `SOFT_ROOT=1` run needs none |
| An ISP programmer | `tfw-boot`, which measures the image into the DICE handoff, is written over ISP (`make boot-flash`). The fuses and the platform block are ISP too (`docs/device-provisioning/user.md`). The Nano has no other route |
| A route from the operator's host to the development network | the test control plane, and the Ethernet boards |
| A signed production image: trailer v1 for the board id, signed with the image key the element holds | `tfw-boot` boots nothing else (`docs/secure-boot/user.md`, "Install the application under tfw-boot"). `make firmware` writes no trailer, and this tree holds no signing key: `make image-seal` builds the tool that emits the bytes to sign and lays out the signed trailer. The key is go-xkms's |

## The commands

The order is the one in `docs/secure-boot/user.md`: provision through the
Mega's stock bootloader, then `tfw-boot`, then the signed production image over
ISP. `tfw-boot` has to come after provisioning: until the element holds the
image key it verifies nothing, the provisioning image included. And once it is
on, the stock bootloader is gone, so `make flash` over the serial port has
nothing to talk to.

Flash the provisioning image through the stock bootloader. `make flash` takes
the same `CRYPTO` and `PROVISION` as the build. The image path is made from them
(`FW_DIR` in `mk/firmware.mk`), so leaving them off flashes the default image
instead. The EEPROM block and the fuses go first, over ISP
(`docs/device-provisioning/user.md`, steps 1 and 2, with `EESAVE` programmed).

```sh
make firmware   BOARD=atmega2560 CRYPTO=atecc608a PROVISION=1
make flash      BOARD=atmega2560 CRYPTO=atecc608a PROVISION=1 AVRDUDE_PORT=<port>
```

Provision the element and **record the `deviceid` line** that `--commit`
prints. The whole procedure, fuses and lock bits included, is in
`docs/device-provisioning/user.md`. `--commit` locks the element for good: run
it on a spare part first. Every flag goes before the port; a flag after it is
not read, and `tfwprov` prints its usage, exits 2 and writes nothing. Commit
only your own reviewed template, never `sdk/go/templates/atecc608a-dice.conf`:
its blocks and lock CRCs are placeholders (`docs/device-provisioning/user.md`,
step 5).

```sh
tfwprov --commit --yes-i-mean-it --config <your-template>.conf <port>   # IRREVERSIBLE
tfwprov --verify --config <your-template>.conf <port>
```

Write the image public key into element slot 2 while the provisioning image
still runs: `--commit` does not write it, the production image refuses the
command, and `tfw-boot` verifies every image against it
(`docs/device-provisioning/user.md`, step 7).

```sh
tfwprov --write-pubkey <image-key-file> --slot 2 <port>
```

Flash `tfw-boot` over ISP. The variables are the Mega's row with the serial OTA
session. `make boot-flash` refuses any configuration that does not fit
(`docs/secure-boot/cli.md`); `BOOT_TIER=atecc608a` alone selects the same row,
because the other three default from it on this board (`mk/boot.mk`). The
programmer and port are avrdude's `-c` and `-P`. It chip-erases the part: the
provisioning image goes, the element keeps its keys and, with `EESAVE`, the
EEPROM keeps its block.

```sh
make boot-flash BOARD=atmega2560 BOOT_TIER=atecc608a BOOT_MEASURE=atecc608a \
     BOOT_SIG=atecc608a BOOT_OTA=1 ISP_PROG=<prog> ISP_PORT=<port>
```

Install the production image over the same ISP, without an erase, so the boot
section stays. It must carry a trailer signed with the image key, or `tfw-boot`
stays in recovery. The build writes no trailer and nothing here signs one:
go-xkms signs the bytes `make image-tbs` writes, and `make image-seal` writes
the signed application region. On this tier the image also carries a SUIT
manifest: `make suit-tbs` and `make suit-envelope` first
(`docs/secure-boot/user.md`, "Install the application under tfw-boot"). Then
set the lock bits (`docs/device-provisioning/user.md`, step 9).

```sh
make image-tbs  BOARD=atmega2560 CRYPTO=atecc608a IMAGE_VERSION=<n>
make image-seal BOARD=atmega2560 CRYPTO=atecc608a IMAGE_SIG=<file>
avrdude -c <prog> -P <port> -p m2560 -D -U flash:w:<image>.region:r
```

`<image>.region` is the file `image-seal` prints. `make flash` is not this
step: it writes the build's unsigned `trusted-firmware.hex`.

Enrol, against the in-process go-xkms server. Its registry holds the DeviceID
you recorded:

```sh
make hw-enroll DEVICE=<port> DEVICEID=<hex X||Y from tfwprov> APP_REFERENCE=<hex 32 bytes>
```

### The application reference

The in-process registry admits a device only if its alias certificate's
measurement (claim 273) equals the 32-byte application reference its record
holds; a mismatch is refused (`dice.ErrApplicationEvidenceMismatch`). Claim
273 is 32 opaque bytes the application supplies through `tfw_app_evidence`,
so two images can report the same value: the check refuses an image whose
value differs, it does not identify an exact image. Identifying one needs
evidence bound to its measured contents (a measured-boot digest of the image
itself), not a value the image states. The reference is the approved image's, recorded once per image at the factory
and never read from the device being enrolled:

1. On a board running the approved image, read its evidence over serial with
   any 32-byte hex nonce:

   ```sh
   tfwctl -json <port> attest-cert <64 hex digits>
   ```

2. Record the `app_evidence` field of the JSON it prints, 64 hex digits: a
   running application's evidence, or the firmware measurement where the image
   supplies none (`sdk/go/cmd/tfwctl/peripherals.go`).
3. Pass it to the run as `APP_REFERENCE` (the harness reads it as
   `TFW_HW_APP_REFERENCE`).

A new device takes the reference of the image it is flashed with, beside the
DeviceID `tfwprov` recorded. An existing device keeps its DeviceID; its record
takes the reference of the image approved for it now, read from a board running
that image, never from the device's own enrolment connection: a device running
another image must be refused, not have its measurement recorded. A new
approved image means a new reference in every record that runs it.

Or enrol against the control plane, which holds its own registry. ACME_ROOTS
is optional; without it the system pool is used.

```sh
make hw-enroll DEVICE=<port> ACME_DIRECTORY=https://<control plane>/acme/directory ACME_ROOTS=<pem>
```

The control plane anchors the evidence on its own record, so this run needs
neither `APP_REFERENCE` nor, for a version-1 device, `DEVICEID`. A version-2
device (alias template v2, whose alias certificate the DeviceID key signs over
itself) still needs `DEVICEID` here: the adapter on this host anchors that
certificate on the provisioned DeviceID key before any request leaves, and
with no local anchor it refuses the version-2 claims set
(`dice.ErrClaimsSetV2Unanchored`).

| Variable | Meaning |
|---|---|
| `DEVICE` | required. The board. Its form picks the transport: a `host:port` is TCP, the address this host listens on; anything else is a serial port |
| `DEVICEID` | the 64-byte X‖Y DeviceID key, in hex: 128 digits, without the `04` prefix of an uncompressed point. Any other value is refused before the run. Required with the in-process server; with `ACME_DIRECTORY`, required for a version-2 device (the local anchor, above) and optional for version 1 |
| `APP_REFERENCE` | the in-process server only. The approved image's 32-byte application reference, in hex: `app_evidence` from `tfwctl -json <port> attest-cert <nonce>` (above). Passed as `TFW_HW_APP_REFERENCE`; missing or not 32 bytes fails the run |
| `HW_TFM` | `1` enrols [a TF-M board](#a-tf-m-board). `DEVICEID` is then always required, and `SOFT_ROOT` changes nothing |
| `DEVICEID_CERT` | with `HW_TFM=1` only. A PEM file of the board's DeviceID certificate, then the root it chains to. Required with `ACME_DIRECTORY` |
| `ACME_DIRECTORY` | an external ACME directory URL. Unset, the in-process server |
| `ACME_ROOTS` | a PEM file of the roots the directory's TLS chains to |
| `SOFT_ROOT` | `1` admits a soft root: the relying party permits `notSecure`, which a soft root's alias certificate sets, and with no `DEVICEID` the in-process registry takes the DeviceID the device attests on the run's connection, trust on first use, since a soft root has no `tfwprov` provisioning; that run passes only on a software root (the alias certificate classifies as software-rooted and its signed flags carry `notSecure`). With a provisioned `DEVICEID` the pin anchors the chain, so either root enrols: a `CRYPTO=auto` board whose secure element answers enrols on its hardware root. Unset, a soft root is refused. Any other value fails the run |
| `BOOT_WAIT` | serial only. How long to wait for the board's BOOT event after the port opens (Go duration). Raise it for a `BOOT_MEASURE=atecc608a` boot |
| `CONNECT_WAIT` | TCP only. How long to wait for the board to connect (Go duration). Default `1m` |
| `HW_ENROLL_RECORDS` | where the record goes. Default `docs/development/enrollment-runs` |

Without `DEVICE`, the target fails and says what to set. It never falls back to
the simulator. A missing `DEVICEID`, a port that does not open, a refusal or a
certificate that does not match the attested key or the ueid also fail the
run. None of these is a skip.

`TFW_HW_RESET` (`make hw-test HW_RESET=`) is how `hw-test`'s seam, `sdk/go/internal/peer`, resets the board: unset, by DTR; `qmp:<socket>`, by QMP `system_reset` to a QEMU board (`integration-test-cortex-m-wire`); `cmd:<command>`, a command that resets the board (a probe's reset or a relay); anything else fails naming the variable. `hw-enroll` does not read it.

Take the control plane's address and the board's addresses from the bench,
never from this tree. `make releasability` refuses them.

## A TF-M board

On a board that runs our firmware as TF-M's non-secure image, the DeviceID key
signs the alias certificate and the evidence, and the certificate's subject is
another key, the per-boot alias key. go-xkms admits a raw DeviceID key only for
a certificate that carries it, so such a board is registered by a DeviceID
certificate for the key. The board sends neither, so both come from its
provisioning record.

Against the in-process server, the run can issue that certificate itself:

```sh
make hw-enroll HW_TFM=1 DEVICE=<port> DEVICEID=<hex X||Y> APP_REFERENCE=<hex 32 bytes>
```

It checks that `DEVICEID` signed the board's alias certificate, then issues the
DeviceID certificate under a root made for the run, as a provisioning CA would.

Against a control plane, name the certificate its record of the board holds:

```sh
make hw-enroll HW_TFM=1 DEVICE=<port> DEVICEID=<hex X||Y> DEVICEID_CERT=<pem> ACME_DIRECTORY=https://<control plane>/acme/directory ACME_ROOTS=<pem>
```

`DEVICEID_CERT` is one PEM file of two certificates: the board's DeviceID
certificate, then the root that signed it. The adapter anchors on these two.
The run refuses a file that is missing, holds a private key, lacks either
certificate, or whose DeviceID certificate is for another key than `DEVICEID`
or is not signed by that root, all before it opens the board. It then refuses a
board whose alias certificate `DEVICEID` did not sign. With `ACME_DIRECTORY`
and no `DEVICEID_CERT` the target refuses to start: a control plane does not
know a root made for the run.

The control plane's device record has to hold:

- the same DeviceID certificate, with its root among the DICE roots the control
  plane trusts. The certificate is a CA certificate that may sign certificates,
  its subject is the issuer name of the board's alias certificate, and its TCG
  ueid extension names the board's ueid;
- the approved image's application reference
  ([above](#the-application-reference)), which this host does not send;
- leave to accept `notSecure`, while the board runs TF-M's test keys.

The flow runs without a board in `xkms/e2e/endorsed_enroll_test.go`.

`make hw-test HW_TFM=1` enrols the board too, always with a certificate it
issues itself, and refuses to start without `DEVICEID` or `APP_REFERENCE`. The
wire rows that image answers run first: the capability and identity rows, and
with `CRI_DIGEST=<hex>` the two that check the request's signature over that
digest. `HW_TEST_RUN` names others
([which rows run on a board](testing.md#which-rows-run-on-a-board)).

## The run record

Each run writes `docs/development/enrollment-runs/<board>-<transport>-<UTC>.md`.
Commit that file. It holds:

- a table with the board (from `CAPS`), transport, firmware version, crypto
  tier and attest level (from the evidence), device identity (the ueid), which
  ACME server, the evidence verdict, and the UTC time;
- the issued chain in PEM, leaf first. Against the in-process server the chain
  includes its issuing CA. Against a control plane it is the leaf alone, because
  go-xkms's `Client.DeviceAttest` returns only the leaf.

It records no address, port or URL.

## Ethernet

The device dials the host, never the reverse (`sdk/go/tcp.go`). So over
Ethernet `DEVICE` is the address the harness listens on, and the board's
network block names that address as its endpoint
(`docs/ethernet-transport/user.md`). The harness accepts the first device that
connects and enrolls it through the same flow and the same go-xkms ACME client
as over serial. Which device connected is read from its evidence, never from
its source address.

```sh
make hw-enroll DEVICE=192.0.2.1:7000 DEVICEID=<hex X||Y from tfwprov> APP_REFERENCE=<hex 32 bytes>
make hw-enroll DEVICE=192.0.2.1:7000 ACME_DIRECTORY=https://<control plane>/acme/directory ACME_ROOTS=<pem>
```

`192.0.2.1` stands for the operator host's address on the board's network
(RFC 5737 documentation range); take the real one from the bench. A port that
cannot be bound, or no device connecting within `CONNECT_WAIT`, fails the run.

The Ethernet link's allow-list (`src/proto/link_eth.h`) leaves out the
security-event record read, `HSM_RECORD_READ`, so it stays on serial. The
harness builds its backend with `avr.AttestationConfig.CertificateOnly` on
every transport (an enrolment asks for the certificate alone), and over TCP
also with `avr.AttestationConfig.NetworkLink`. A device minting a version-2
claims set enrolls without the record; the record is read over serial
(`tfwctl hsm-records`). Read the application reference over serial too.

`hw-enroll` only listens on `DEVICE` and writes no network block, so behind a
published port `DEVICE` is the listen address, a wildcard included:
`make hw-enroll DEVICE=0.0.0.0:7000` while the board dials `192.0.2.1:7000`.
`make hw-test` both listens and builds a block, so it takes the two apart:
`HW_ETH` is the endpoint the board dials and `HW_ETH_LISTEN`, which defaults
to it, is where the suite listens, as in
`make hw-test BOARD=atmega2560 PORT=<dev> HW_ETH=192.0.2.1:7020 HW_ETH_LISTEN=0.0.0.0:7020`.

On a run with no `TFW_HW_DEVICE` the TCP target is `tfwsim.StartElementEthernet`: the
simulator boots with a network block whose endpoint is a loopback listener,
dials it, and is enrolled over that connection. Its record says `tcp`.

`make integration-test-boot-enrol` runs `make hw-enroll DEVICE=127.0.0.1:0 SOFT_ROOT=1` against the soft-root Mega under simavr: the listener binds a port the kernel picks and logs `hw-enroll listening on port <n>`, which the recipe reads from that run's own log (each invocation has its own directory under `build/integration/boot-enrol`), and the recipe bridges the simulated device's TCP connection to that port: a rehearsal of the bench run, not a board record.
