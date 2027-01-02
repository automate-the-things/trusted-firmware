# Host SDK — command-line reference

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

Every verb and flag below is taken from the corresponding `main.go`/`main.c`.
`python3 scripts/cli-doc-check.py` fails when the `tfwctl` table and the code
disagree. Build with `make sdk-build` (see `engineering.md`) or
`go build ./cmd/<name>` from `sdk/go`.

## `tfwctl` — the reference client

```
tfwctl [flags] <port> <command> [args]
tfwctl ports
```

### Ports

| `<port>` | Transport |
|---|---|
| a serial port path, as `tfwctl ports` lists it | opened at `-baud`; tfwctl waits `-boot-wait` for the BOOT event, then sends the command |
| `tcp://<host>:<port>` | an Ethernet device: tfwctl **listens** on that address, the device's network-block endpoint (`netcfg set --endpoint`), and runs the command on the first device to connect within `-timeout`. Over Ethernet the device answers only `caps`, `pin`, `app`, the attestation verbs and `ota-stage`, `ota-status`, `ota-activate` and `ota-confirm`; any other verb gets unknown command. An address that is not `host:port` exits 1 |
| `unix:<path>` | an emulator's UART on a Unix socket (QEMU `-serial unix:<path>,server=on`): tfwctl dials it within `-timeout` and talks to it as to a serial port, with `-boot-wait`. An empty path exits 1 |

### Flags

| Flag | Default | Meaning |
|---|---|---|
| `-baud` | `115200` (`serialport.DefaultBaud`) | serial baud rate |
| `-json` | `false` | emit JSON instead of text |
| `-timeout` | `10s` | how long to wait for a reply |
| `-boot-wait` | `2s` (`tfw.DefaultBootWait`) | how long to wait for the firmware's BOOT event after opening the port before sending the first command; `0` disables the wait. Raise this for an `tfw-boot` `BOOT_MEASURE=atecc608a` image |

### Commands

| Command | Args | Does |
|---|---|---|
| `ping` | `[text]` | echoes `text` through the device |
| `caps` | — | protocol/firmware version, board id, pins, sched slots, max payload, root of trust, features, algorithms |
| `pin` | `<pin>` | one pin's descriptor: flags, port.bit, ADC channel, PWM support |
| `sys` | — | uptime, free RAM, last reset cause, framer error counters |
| `app` | — | the application: name, profile, state, version, ABI, the CAPS bits it needs; an image with none answers unknown command |
| `app-cmd` | `<op> [hex-args]` | one application command, APP_CMD: `op` is 0-255, decimal or `0x` hex; `hex-args` is even-length hex of at most 63 bytes. Prints the reply as lowercase hex, `{"reply": "<hex>"}` with `-json`. A bad op or args exits 1 with nothing sent. The device answers unknown command with no application linked, bad state when it is not running, unsupported for an op it lacks and auth required when it wants a session. Serial only: a `tcp://` device is still sent the command and answers unknown command |
| `reset` | `[soft\|boot]` | restart; `boot` enters the bootloader (default `soft`) |
| `mode` | `<pin> <in\|out\|pullup>` | configures a pin's direction |
| `read` | `<pin>` | digital read; prints `0` or `1` |
| `write` | `<pin> <0\|1>` | digital write |
| `timer` | `<pin> <0\|1> <duration>` | drives a pin to the given level; the **device** reverts it after `duration` (Go duration syntax, e.g. `5s`) |
| `timer-cancel` | `<pin> [apply]` | cancels a pin's timer; `apply` drives the pin to the level it would have reverted to |
| `timer-query` | `<pin>` | whether a timer is active, held level, remaining duration |
| `ota-stage` | `<image>`, or `--activate[=now] --sig=<128 hex digits>\|--sig-file=<path> <image>` | stages the image file through `Device.Upload`: `OTA_BEGIN`, `OTA_DATA` in `OTAChunk` pieces (after a failed `OTA_DATA` it resumes from the count `OTA_STATUS` reports) and `OTA_END`, then prints `OTA_STATUS`'s state and received count; tfwctl does not parse the image, the device gates it, and a refusal prints its status and exits non-zero. `--activate` then sends `OTA_ACTIVATE` mode 0 on the same connection before `OTA_STATUS`; `--activate=now` sends mode 1, prints `activated; the device resets now` and sends no frame after its reply: the one way on a board that resets on open (the Mega 2560). A progress line `ota-stage: <sent>/<total> bytes` goes to stderr while the image is sent. `--activate` needs the row key's authorization (as `ota-activate`), sent as `OTA_AUTH` before `OTA_ACTIVATE`; without one, or a signature without `--activate`, tfwctl sends nothing and exits 1 |
| `ota-status` | | `OTA_STATUS`: the staging session's state and received count, printed as `ota-stage` prints them. A board built without a stager answers device status 4, `TFW_ERR_UNKNOWN_CMD`: tfwctl prints `tfwctl: unknown command` on stderr and exits 1 |
| `ota-activate` | `--sig=<128 hex digits>\|--sig-file=<path> [now]` | sends the row key's ES256 authorization (64 bytes r\|\|s; a file holds them raw or as hex; tfwctl signs nothing) as `OTA_AUTH`, then `OTA_ACTIVATE`: the staged, verified image is taken at the next reset (`activated; taken at the next reset`), or with `now` the device resets after its reply (`activated; the device resets now`); `--json` prints `activated` and `reset_now`. Without a signature tfwctl sends nothing and exits 1. A refusal prints `tfwctl: <error>` and exits 1; on a board that resets on open the session is gone and the device answers `TFW_ERR_BAD_STATE` |
| `ota-confirm` | `--sig=<128 hex digits>\|--sig-file=<path>` | `OTA_AUTH` with the row key's authorization (as `ota-activate`), then `OTA_CONFIRM`: confirms the running trial image, which tfw-boot settles at the next reset; prints `confirmed; settled at the next reset` (`--json`: `confirmed`). Without a signature, or with any other argument, tfwctl sends nothing and exits 1; a device refusal prints `tfwctl: <error>` and exits 1 |
| `ota-info` | `<slot>` | `OTA_INFO` for the slot (decimal or `0x` hex, 0-255): slot count, active slot, flags, floor, state, image version and the measurement in hex (`--json`: `slots`, `active`, `flags`, `floor`, `state`, `image_version`, `measurement`). A bad slot or a device refusal prints `tfwctl: <error>` and exits 1. Serial only: a `tcp://` device answers unknown command |
| `netcfg set` | `--mac <mac> --ip <addr> --mask <addr> --gateway <addr> --endpoint <addr:port>`, or `--mac <mac> --dhcp --endpoint <addr:port>`; either with `[--serial <device serial, hex> --operator-key <PEM file>]` | on an image that links the operator auth session (the element tier, except the ATmega328P's, and the ESP32-P4 `hmac-p256` build) the block is written only inside one: `--serial` and `--operator-key` (given together, or the verb exits 1) open it first in the same connection, the exchange `auth` makes; without them the device's refusal (`StatusErrAuthRequired`) says to give both. Writes the 32-byte network block an Ethernet build dials with, through `Device.WriteNetConfig`, then prints it (`--json`: `dhcp` (boolean), `mac`, `ip`, `mask`, `gateway`, `endpoint`). `--dhcp` sets `NetConfig.DHCP` and writes the address, mask and gateway as `0.0.0.0` for a `DHCP=1` build to lease; given with `--ip`, `--mask` or `--gateway` it is refused, exit 1, with nothing written. tfwctl only parses each flag into its `tfw.NetConfig` field; a flag left out stays zero, and the SDK's `*tfw.NetConfigError` (MAC not 6 bytes or multicast, an address not IPv4, endpoint `0.0.0.0` or port 0) is printed as `tfwctl: <error>`, exit 1, with nothing written. The device dials with the new block from its next boot or link retry |
| `netcfg get` | — | reads the block back through `Device.ReadNetConfig` and prints it as `netcfg set` does; a block the device would treat as absent (no `TFNC` magic, another version, a CRC mismatch, a zero endpoint) is the SDK's `*tfw.NetConfigError`, exit 1 |
| `analog` | `<pin>` | one ADC conversion; prints the raw count (`--json`: `pin`, `raw`) |
| `adc-ref` | `<vcc\|external\|internal>` | selects the ADC reference; prints `adc reference -> <ref>` (`--json`: `reference`) |
| `pwm` | `<pin> <duty 0-255>` | PWM output at that duty; prints `pin <n> <- duty <d>` (`--json`: `pin`, `duty`) |
| `tone` | `<pin> <hz>` | a square wave at `hz` (0-65535); prints `pin <n> <- <hz> Hz` (`--json`: `pin`, `hz`) |
| `notone` | `<pin>` | stops the pin's tone; prints `pin <n> tone off` (`--json`: `pin`) |
| `pulse-in` | `<pin> <0\|1> <timeout>` | the width of one pulse at that level, waiting up to `timeout` (Go duration, e.g. `50ms`); prints `<width> us` (`--json`: `pin`, `us`) |
| `pulse-capture` | `<pin> <0\|1> <max-edges> <timeout>` | up to `max-edges` (0-255) edge intervals from the first at that level; prints them in microseconds on one line, space separated (`--json`: `pin`, `edges_us`) |
| `eeprom-read` | `<addr> <count>` | `count` (0-255) bytes from `addr`; prints them as hex (`--json`: `addr`, `hex`). On the Mega 2560 and 32U4 element tier, and on the ESP32-P4 `hmac-p256` build, a read below the reserved boundary, `0x140`, needs an `auth` session |
| `eeprom-write` | `<addr> <hex bytes>` | writes the bytes at `addr`; prints `wrote <n> bytes at 0x<addr>` (`--json`: `addr`, `bytes`) |
| `i2c` | `<addr7> <hex\|-> <read-count>` | one transfer on the generic bus: writes the hex (`-` for none), then reads `read-count` bytes; prints them as hex (`--json`: `addr`, `hex`) |
| `i2c-config` | `<clock hz>` | the generic bus's clock (without it, the first `i2c` runs at 100 kHz, or at the element's rate when a secure element answered at boot); prints `i2c clock -> <hz> Hz` (`--json`: `hz`) |
| `spi` | `<cs pin> <hex>` | one full-duplex transfer with that chip select; prints the bytes read as hex (`--json`: `cs`, `hex`) |
| `spi-config` | `<mode 0-3> <clkdiv 0-3> <msb\|lsb>` | the SPI mode, clock divider and bit order (the default is mode 0, slowest, msb); prints them (`--json`: `mode`, `clkdiv`, `lsb_first`) |
| `1wire-reset` | `<pin>` | a 1-Wire reset; prints `presence` or `no device` (`--json`: `pin`, `present`) |
| `1wire-write` | `<pin> <hex>` | writes the bytes on the pin's 1-Wire bus; prints `wrote <n> bytes` (`--json`: `pin`, `bytes`) |
| `1wire-read` | `<pin> <count>` | reads `count` (0-255) bytes; prints them as hex (`--json`: `pin`, `hex`) |
| `attest` | `<16 hex bytes>` | runtime evidence for that nonce, which is the caller's (tfwctl never makes one); prints it as hex (`--json`: `evidence`, `len`) |
| `attest-cert` | `<32 hex bytes>` | the alias certificate for that nonce; prints the DER as hex (`--json`: `certificate`, `len`, and `app_evidence`, 32 bytes: a running application's evidence, or, where none supplied any, the firmware measurement in claims versions 1 and 2 and 32 zero bytes in version 3. A version 3 certificate from an image that links no application has no such digest, and `app_evidence` is left out; any other certificate whose evidence cannot be read exits 1) |
| `attest-csr` | `--nonce <32 hex bytes>` | the possession signature for that challenge; prints r\|\|s as hex (`--json`: `signature`, `len`). Without `--nonce`, or with any other argument, exits 1 |
| `auth` | `<device serial, hex> <key.pem> [-- <verb> <args...>]` | only on an image that links the operator auth session (as `netcfg set`): authenticates with the operator key (a PEM EC private key file, read by `externalECKeySigner`) against the device serial, opening `eeprom-read` below `0x140` and `reset boot` until the device resets; prints `authenticated` (`--json`: `authenticated`). A verb after `--` runs in the same connection, the one way on a board that resets on reopen (the Mega 2560) |
| `hsm-heartbeat` | — | `HSM_HEARTBEAT`: the A55 is alive; prints the engine's state (below) |
| `hsm-report` | `<ima\|hotplug\|n>` | `HSM_REPORT` of signal S4 (`ima`, an IMA violation), S5 (`hotplug`) or the signal byte `n`; prints the state |
| `hsm-verdict` | `<clear\|compromised\|n>` | `HSM_VERDICT`, the verifier's verdict (or the byte `n`); prints the state |
| `hsm-select` | `<index>` | `HSM_SELECT`: applies that policy (0-255) of the held set; prints the state |
| `hsm-load` | `<envelope file>` | `HSM_LOAD` of a signed policy set or script envelope, chunked; tfwctl does not parse it, the device verifies it and its verdict comes back with the last chunk; prints the state |
| `hsm-record` | `<index>` | one entry (0-255) of the A6 record (below) |
| `hsm-records` | — | the A6 record, first entry to last (below) |
| `ports` | — | lists serial ports this host can see; no device connection made |

A pin is decimal. Another number argument (address, count, index, signal,
verdict) is decimal or `0x` hex. A bad argument, a missing one or a device
refusal prints `tfwctl: <error>` on stderr and exits 1. A missing port or verb
prints the usage and exits 2. Success exits 0.

The `hsm-*` verbs that change the engine print its state as
`flags 0x<ff> (<set held, locked, wiped or none>)`, `selected <n>`,
`refused <n>` (`--json`: `flags`, `set_held`, `locked`, `wiped`, `selected`,
`refused`). `hsm-record` and `hsm-records` print `count <n>, dropped <n>` and
one line per entry: its index, `at <t>`, its kind (`signal`, `decision` or
`action`) with its byte, and `result <n>` (`--json`: `count`, `dropped`,
`entries` of `index`, `at`, `kind`, `what`, `result`).

An unsolicited boot event seen during any exchange prints a note to stderr:
the device reset underneath the command and any assumed state is stale. The
BOOT event connecting itself waits for (`-boot-wait`) is not this — it is
expected, consumed before the first command is sent, and never printed.

### Examples

```sh
tfwctl <serial-port> ping hello
tfwctl -json <serial-port> caps
tfwctl <serial-port> pin 13
tfwctl <serial-port> timer 13 1 5s
tfwctl -timeout 30s <serial-port> reset boot
tfwctl ports
```

## `tfwprov` — provisioning, with a guard

```
tfwprov [flags] <port>                                        # --dry-run, --verify or --commit
tfwprov --bake-eeprom --serial HEX [flags] --out FILE          # no port
tfwprov --bake-netblock --mac MAC --endpoint A.B.C.D:PORT [flags] --out FILE   # no port
tfwprov --write-pubkey FILE --slot N [--baud N] [--timeout D] <port>
```

**`--commit` is irreversible on the part.** A secure element's locks cannot be
undone, and neither can the eFuse key of a part that burns its own UDS (the
ESP32's `hmac-p256` tier). Run it on a spare part first.

Every flag goes before the port. `tfwprov` parses with Go's `flag` package,
which stops at the first argument that is not a flag, so a flag after the port
is a second positional argument and nothing is written: `--dry-run`,
`--verify` and `--commit` print the usage and exit 2, `--write-pubkey` exits 1.
`-flag` and `--flag` are the same flag; this page writes `--flag`.

### Modes

`tfwprov` picks its mode in this order. `--force` is refused first. Then
`--write-pubkey` or `--slot` selects the key-write mode, then `--bake-eeprom`
or `--bake-netblock` the bake mode, and otherwise exactly one of `--dry-run`,
`--verify` and `--commit` runs against a port.

| Mode | Takes |
|---|---|
| `--dry-run` | a port, and `--config` on a secure element: prints the element's state and the plan, with both lock steps marked `IRREVERSIBLE`. On an eFuse-UDS part, prints whether it holds a UDS, and the one burn, marked the same. Writes nothing |
| `--verify` | a port, and `--config` on a secure element: checks that both zones are locked and the DeviceID slot holds a key, prints that key, and says the config blocks are not read back. On an eFuse-UDS part, checks that it holds a UDS and prints its DeviceID point. Writes nothing |
| `--commit` | a port, `--yes-i-mean-it`, and `--config` on a secure element: writes the config blocks and locks the config zone (skipped when it is already locked), generates the DeviceID key, seeds the UDS, locks the data zone and prints the DeviceID point. On a part whose config zone alone is locked, the new key replaces any key an unfinished run made, and a point that run printed is no longer the part's; `--dry-run` and `--commit` both say so. On an eFuse-UDS part, burns the UDS key once and prints the DeviceID point. **Irreversible.** Refuses a part whose data zone is locked or that already holds a UDS |
| `--bake-eeprom`, `--bake-netblock` | no port and no template, `--out FILE`: writes a `.eep` image of the platform block, of the network block at `0x140`, or of both. Touches no device. Does not combine with `--dry-run`, `--verify` or `--commit` |
| `--write-pubkey FILE --slot N` | a port and no template: writes a P-256 public key into one element slot and checks its read-back |

Only the three wire modes first print what the part is: `--dry-run`,
`--verify` and `--commit` call `ProvInfo` and print the tier. A secure element
answers with its revision, serial and zone locks, printed next. An eFuse-UDS
part answers `UNSUPPORTED`, which selects its steps: no flag does.
An element with older firmware answers `UNSUPPORTED` too, and the tier line
names both. `--write-pubkey` sends `ProvInfo` only after the write is answered
`UNSUPPORTED`, so that its error can say which part it is. The tiers side by
side are in
[the provisioning CLI](../device-provisioning/cli.md#the-two-tiers).

### Flags

| Flag | Default | Used by | Requires, refuses |
|---|---|---|---|
| `--dry-run` | `false` | its mode | `--config` on a secure element. Refuses `--record` |
| `--verify` | `false` | its mode | `--config` on a secure element |
| `--commit` | `false` | its mode | `--yes-i-mean-it`, refused before the template is read or the port opened without it; `--config` on a secure element |
| `--yes-i-mean-it` | `false` | `--commit` | refused with a bake mode and with `--write-pubkey` |
| `--config FILE` | `""` | the wire modes | the provisioning template, `key = value` (see `sdk/go/templates`). Required by all three on a secure element and refused by all three on an eFuse-UDS part, each after `ProvInfo` and before any write. Refused with a bake mode and with `--write-pubkey` |
| `--baud N` | `115200` (`serialport.DefaultBaud`) | the wire modes, `--write-pubkey` | serial baud rate. Refused with a bake mode |
| `--timeout D` | `30s` | the wire modes, `--write-pubkey` | how long to wait for a reply, a Go duration. Refused with a bake mode |
| `--force` | `false` | none | always refused, naming `--yes-i-mean-it` |
| `--record FILE` | `""` | `--bake-eeprom`, `--commit`, `--verify` | the [provisioning record](../device-provisioning/cli.md#the-provisioning-record). Refused with `--dry-run`, with `--bake-netblock` alone and with `--write-pubkey` |
| `--bake-eeprom` | `false` | its mode | `--serial` and `--out` |
| `--serial HEX` | `""` | `--bake-eeprom` | the 16-byte device serial; required. All zero is refused |
| `--pubkey-hash HEX` | `""` | `--bake-eeprom` | the 32-byte SHA-256 of the bootloader's Ed25519 public key. Omitted, the hash is baked as zero with a warning: harmless on `BOOT_SIG=atecc608a`, and on `BOOT_SIG=ed25519-donna` `tfw-boot` refuses every image. An explicit all-zero value is refused |
| `--operator-pubkey HEX` | `""` | `--bake-eeprom` | the 64-byte P-256 operator public key, X‖Y, the trust anchor of `AUTH_CHALLENGE`/`AUTH_RESPONSE` on the element tier. A point off the curve is refused. Omitted, the key is baked as zero with a warning, and the device refuses every `AUTH_RESPONSE` |
| `--bake-netblock` | `false` | its mode | `--mac`, `--endpoint` and `--out`, and either `--ip` with a netmask and `--gateway`, or `--dhcp`. With `--bake-eeprom`, one image of both blocks, `[0x000, 0x0C0)` and `[0x140, 0x160)` |
| `--mac MAC` | `""` | `--bake-netblock` | `aa:bb:cc:dd:ee:ff`, six bytes, unicast; required |
| `--ip ADDR` | `""` | `--bake-netblock` | IPv4, `a.b.c.d/prefix`, or `a.b.c.d` with `--mask`; required without `--dhcp`, refused with it |
| `--mask ADDR` | `""` | `--bake-netblock` | a contiguous IPv4 netmask. Refused beside a `/prefix` on `--ip`, and with `--dhcp` |
| `--gateway ADDR` | `""` | `--bake-netblock` | IPv4, `0.0.0.0` for none; required without `--dhcp`, refused with it |
| `--endpoint ADDR:PORT` | `""` | `--bake-netblock` | the host the device connects to; required. Address `0.0.0.0` and port 0 are refused |
| `--dhcp` | `false` | `--bake-netblock` | sets flags bit 0; the address, mask and gateway are written as `0.0.0.0` for a `DHCP=1` build to lease |
| `--out FILE` | `""` | the bake modes | the `.eep` file to write; required |
| `--write-pubkey FILE` | `""` | its mode | `--slot` and one port. The file is the raw 64-byte X‖Y or one PEM `PUBLIC KEY` block holding a P-256 point; anything else is refused before the port opens. Refuses every flag but `--slot`, `--baud` and `--timeout` |
| `--slot N` | `-1` (none) | `--write-pubkey` | the slot, `2` (image signing) or `15` (secure boot); any other is refused before the port opens. Without `--write-pubkey`, refused |

A bake flag given without its mode is refused, never ignored: `--serial`,
`--pubkey-hash`, `--operator-pubkey` or `--out` beside `--dry-run`, `--verify`
or `--commit`, and the `--bake-netblock` flags without `--bake-netblock`.
A bake mode takes no positional argument.

### Exit codes

| Code | When |
|---|---|
| `0` | the mode finished; also `-h` or `--help`, which prints the usage |
| `1` | `tfwprov: <error>` on stderr: every refusal above, a template that does not load, a port that does not open, a refusal by the part, a `--verify` that finds a problem, and a `--write-pubkey` or bake mode given the wrong number of positional arguments |
| `2` | the usage on stderr: a flag `tfwprov` does not define or a flag value that does not parse; or, with no `--write-pubkey`, `--slot` or bake mode, not exactly one of `--dry-run`, `--verify` and `--commit`, or not exactly one positional argument |

A `ProvInfo` failure other than `UNSUPPORTED` adds
`(is this device running a PROVISION=1 image?)`.

### Examples

From `sdk/go`:

```sh
tfwprov --dry-run --config <your-template>.conf <serial-port>
tfwprov --commit --yes-i-mean-it --config <your-template>.conf <serial-port>   # IRREVERSIBLE; spare part first
tfwprov --commit --yes-i-mean-it --config <your-template>.conf --record device.json <serial-port>   # IRREVERSIBLE
tfwprov --verify --config <your-template>.conf <serial-port>
# an eFuse-UDS part takes no template
tfwprov --dry-run <serial-port>
tfwprov --commit --yes-i-mean-it --record device.json <serial-port>   # IRREVERSIBLE; spare part first
tfwprov --verify --record device.json <serial-port>
```

Commit only your own reviewed template, never `sdk/go/templates/atecc608a-dice.conf`: its blocks and lock CRCs are placeholders.
Full procedure, ordering, and what each zone lock means: `docs/device-provisioning/user.md`.

## `tfwsim` — the firmware, built for the host

Not a Go command; a C binary built by `make tfwsim` into `build/host/tfwsim`.
Argument parsing is literal comparisons, not a flag library.

| Invocation | Does |
|---|---|
| `tfwsim` | speaks the protocol on stdin/stdout |
| `tfwsim --pty` | the same, on a pty whose path is printed to stderr — lets a serial client open it like a real device |
| `tfwsim --eth` | also an Ethernet device: it dials the endpoint in its EEPROM network block over a host TCP socket and serves the Ethernet allow-list there, as an `ETH=1` image does (`tools/tfwsim/eth_socket.c`); the protocol stays on stdin/stdout or the pty for everything else. From a Go test, `tfwsim.StartElementEthernet` listens on a loopback port, writes that port into the block, starts the element-tier simulator with `--eth` and returns both links |
| `tfwsim --uds HEX64` | plays a soft tfw-boot holding that UDS and hands off the CDI and DeviceID seed it derives. On the software tier, without it the device is unprovisioned. On the element tier (`tools/tfwsim/tier_atecc608a.c`) that handoff takes the place of `--boot-tier`'s and its measurement is `--image-hash`, or zeros without one; `tfwsim-auto` with no element fitted runs its software root from it |
| `tfwsim --boot-key FILE [--app-image FILE] [--boot-floor N]` | the software tier only: runs the real tfw-boot in front of the firmware (`tools/tfwsim/boot_host.c`). `FILE` is the 64-byte raw P-256 public key, X then Y; `--app-image` is the factory image, body then trailer; `--boot-floor` is the anti-rollback floor (default 0). A boot pass that ends in recovery ends tfwsim with exit status 3 |
| `tfwsim --netcfg-addr` | prints the EEPROM address this build reads the network block at (`TFW_NETCFG_ADDR`, e.g. `0x0140`) and exits 0; `tfwsim.StartElementEthernet` asks it before writing the block |

```sh
make tfwsim
build/host/tfwsim --pty
# in another shell, against the printed pty path:
tfwctl <pty-path> ping hi
```

### `tfwsim-atecc608a` — the element tier

`make tfwsim-atecc608a` (or `make tfwsim CRYPTO=atecc608a`) builds
`build/host/tfwsim-atecc608a`: the same firmware with the real ATECC608A driver
and provider, and `test/model/atecc608a.c` as the I2C bus. It takes `--pty`,
`--eth`, `--netcfg-addr` and the identity options below. A start with no
options is a blank, unprovisioned
part. An unknown option, a malformed value or an unreadable file exits with
status 2 and a message. The software `tfwsim` rejects `--eeprom`, `--eeprom-bin`,
`--provision-element`, `--image-hash`, `--boot-tier` and `--no-element`; the
element tier rejects the `--boot-key` options.

| Option | Provides |
|---|---|
| `--eeprom FILE` | the platform EEPROM block, as Intel HEX (what `tfwprov --bake-eeprom` writes); unaddressed bytes stay erased (`0xFF`) |
| `--eeprom-bin FILE` | the same, as a raw image from address 0 (at most the mock's 1024 bytes) |
| `--provision-element` | the TEST DeviceID key in slot 0 (real P-256; private key = SHA-256 of `tfwsim-atecc608a TEST DeviceID key v1`) and a TEST UDS, seeded directly into the model |
| `--image-hash HEX64` | an tfw-boot handoff block (FWHash and a non-zero CDI) for that SHA-256, built by `tfw_boot_handoff_build` |
| `--boot-tier soft\|element` | the tier the handoff names; default `element` |
| `--uds HEX64` | a soft tfw-boot's handoff, with the CDI and DeviceID seed derived from that UDS |
| `--no-element` | no element fitted: the model NACKs every transfer, as an empty bus does |

**Test identity only, never to be trusted**: the model does real P-256, so the
evidence verifies, but its private key is derived from a published string and
anyone can sign as this device. The binary also has the operator-signature auth
session compiled in. See
`docs/dice-attestation/user.md#produce-real-dice-evidence-with-no-hardware`.
Go tests should use `sdk/go/tfwsim` rather than launching it by hand.

### `tfwsim-prov` — the element tier as a provisioning jig image

`make tfwsim-prov` builds `build/host/tfwsim-prov`: `tfwsim-atecc608a`'s object
list plus `src/caps/provision.c` and `src/caps/provision_atecc.c` with `TFW_FEATURE_PROVISION=1`, as
`PROVISION=1` selects them for a board, and `tools/tfwsim/reboot.c`. It takes
the same options. Started without `--provision-element` its element is blank,
so `tfwprov --commit` runs the real `PROV_*` sequence against the model. A
`RESET` restarts the firmware in place with the EEPROM and the element kept,
and from that boot on `ATTEST` signs with the key `PROV_GENKEY` made. Go tests
start it with `tfwsim.StartProvisioningWith`.
