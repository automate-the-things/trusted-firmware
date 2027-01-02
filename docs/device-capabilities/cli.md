# Device capabilities: CLI

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-27
>
> Conflicts with this document are defects. Fix them here first.

`tfwctl` (`sdk/go/cmd/tfwctl/main.go`) is the reference client:
`tfwctl [flags] <port> <command> [args]`. It talks to one board at a time;
`ports` lists the serial ports the host can see and takes no port argument.
`<port>` is one of three transports (`main()` in `main.go`):

| `<port>` | transport |
|---|---|
| a serial device path | serial, at `--baud` |
| `tcp://host:port` | Ethernet: `tfwctl` listens at that address, the device's network-block endpoint, and runs the command on the first device to connect within `--timeout` (`listenForDevice`). Over Ethernet the device answers only CAPS, APP_INFO, the attestation commands, OTA staging, OTA_AUTH, OTA_ACTIVATE and OTA_CONFIRM (`tfw_link_eth_allows`) |
| `unix:<path>` | an emulator's UART on a Unix socket (QEMU `-serial unix:<path>,server=on`): `tfwctl` dials it within `--timeout` (`dialUnix`) |

```sh
tfwctl --baud 115200 --timeout 10s --boot-wait 2s --json <port> <command> [args]
```

| flag | default | does |
|---|---|---|
| `--baud` | 115200 (`serialport.DefaultBaud`) | serial baud rate |
| `--json` | off | emit JSON instead of text |
| `--timeout` | 10s | how long to wait for a reply |
| `--boot-wait` | 2s (`tfw.DefaultBootWait`) | how long to wait for the firmware's BOOT event after opening a serial or Unix port, before the first command; `0` turns the wait off. Raise it for a tfw-boot `BOOT_MEASURE=atecc608a` image, which can take several seconds to measure a large application |

## Verbs this feature exposes today

Every command in this capability set has a verb. `ports` is handled in
`main()` before a port is opened; ping, caps, pin, sys, app and reset and the
GPIO and scheduler verbs are dispatched in `run()` in
`sdk/go/cmd/tfwctl/main.go`.

| verb | args | does |
|---|---|---|
| `mode` | `<pin> <in\|out\|pullup>` | set a pin's direction |
| `read` | `<pin>` | read the level on a pin |
| `write` | `<pin> <0\|1>` | drive a pin |
| `timer` | `<pin> <0\|1> <duration>` | drive a pin, the device reverts it after `duration` |
| `timer-cancel` | `<pin> [apply]` | cancel a pin's timer; `apply` sets the final level first |
| `timer-query` | `<pin>` | report a pin's timer state |
| `caps` | — | what the device is and what it can do |
| `pin` | `<pin>` | one pin's descriptor: port, ADC channel, PWM state |
| `sys` | — | uptime, free RAM, last reset cause, framer error counters |
| `app` | — | the application: name, profile, state, version, ABI, the CAPS bits it needs |
| `ping` | `[text]` | echo `text` through the device |
| `reset` | `[soft\|boot]` | restart; `boot` enters the bootloader |
| `ports` | — | list serial ports visible to this host |

## Examples

```sh
tfwctl <port> caps
tfwctl <port> pin 13
tfwctl <port> mode 7 out
tfwctl <port> write 7 1
tfwctl <port> read 2
tfwctl <port> timer 7 0 5s          # drive pin 7 low for 5s, device reverts it high
tfwctl <port> timer-query 7
tfwctl <port> timer-cancel 7 apply
tfwctl --json <port> sys
tfwctl <port> ping hello
tfwctl <port> reset soft
tfwctl unix:<path> caps
tfwctl --boot-wait 0 <port> caps     # no BOOT wait: the adapter does not reset the board
tfwctl ports
```

Duration parsing for `timer` accepts Go's `time.ParseDuration` syntax
(`5s`, `500ms`, `1m30s`). Pin arguments are the number silkscreened on the
board, decimal only. `--json` applies to every verb except `ports`; text
output is the default.

## The rule this CLI is measured against

Every command a production image answers is reachable from `tfwctl`; one that is
not is a gap in `tfwctl`. The provisioning commands (`PROV_*`), which only a
provisioning image has, are `tfwprov`'s.

The peripheral verbs below are dispatched in `runPeripheral` in
`sdk/go/cmd/tfwctl/peripherals.go`, which `run()` falls through to; `netcfg`
is dispatched in `run()` to `runNetcfg` in `sdk/go/cmd/tfwctl/netcfg.go`.

| verb | args | does |
|---|---|---|
| `analog` | `<pin>` | one conversion, raw counts |
| `adc-ref` | `<vcc\|external\|internal>` | select the converter's reference |
| `pwm` | `<pin> <duty 0-255>` | set a duty cycle |
| `tone` | `<pin> <hz>` | square wave on the board's one tone pin |
| `notone` | `<pin>` | stop it |
| `pulse-in` | `<pin> <0\|1> <timeout>` | measure one pulse |
| `pulse-capture` | `<pin> <0\|1> <max-edges> <timeout>` | intervals the host decodes into bits |
| `eeprom-read` | `<addr> <count>` | hex out |
| `eeprom-write` | `<addr> <hex>` | refused below the reserved boundary |
| `netcfg set` | `--mac <mac> --ip <addr> --mask <addr> --gateway <addr> --endpoint <addr:port>`, or `--mac <mac> --dhcp --endpoint <addr:port>`; optional `--serial <hex> --operator-key <PEM file>` | the network block at `0x140`, encoded and checked by the SDK (`tfw.NetConfig`); with `--serial` and `--operator-key`, written inside an operator auth session |
| `netcfg get` | | the network block read back and decoded |
| `i2c` | `<addr7> <hex\|-> <read-count>` | `-` writes nothing |
| `i2c-config` | `<clock hz>` | reconfigure the bus clock; without it, the first `i2c` runs at 100 kHz, or at the element's rate when a secure element answered at boot |
| `spi` | `<cs pin> <hex>` | full duplex; the reply is the same length |
| `spi-config` | `<mode 0-3> <clkdiv 0-3> <msb\|lsb>` | without it, the first `spi` runs at mode 0, slowest divider, MSB-first |
| `1wire-reset` | `<pin>` | presence pulse |
| `1wire-write` | `<pin> <hex>` | |
| `1wire-read` | `<pin> <count>` | |

Addresses and counts accept `0x` prefixes. Payloads are hex without
separators. `--json` applies to every verb except `ports`.

The other verbs `tfwctl` has (`app-cmd`, `ota-*`, `hsm-*`, `attest`,
`attest-cert`, `attest-csr`, `auth`) belong to other features and are documented there.

`TestEveryPeripheralVerbIsDispatched` in `sdk/go/cmd/tfwctl/sim_test.go`
(built with `-tags tfwsim`) holds the regression: it drives every
verb of `runPeripheral` against `tfwsim` and fails on `unknown command "<verb>"`, which is what a
verb silently losing its dispatch would otherwise look like — the SDK method
keeps working and only the CLI loses it.
