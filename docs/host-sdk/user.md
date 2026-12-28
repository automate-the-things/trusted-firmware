# Host SDK — using it

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

Task-oriented. Full flag reference: `cli.md`. Design rationale: `architecture.md`.

## Build the tools

```sh
make sdk-build     # go build ./... in sdk/go: checks that everything builds
cd sdk/go && go build ./cmd/tfwctl ./cmd/tfwprov   # writes the binaries
```

## Talk to a board over serial

```sh
tfwctl <serial-port> ping hello
tfwctl <serial-port> caps        # what the board is and what it can do
tfwctl <serial-port> pin 13
```

No board handy? List what the host can see:

```sh
tfwctl ports
```

### Boards that auto-reset on open

Every classic Arduino resets when a serial port raises DTR, which is the
default `stty` behaviour every OS uses when a program opens the port. Opening
the port therefore restarts the board and drops it into its bootloader
for roughly a second before the firmware you flashed even starts running.

Nothing to do about this: the SDK's `Device` waits up to ~2 seconds after
connecting for the firmware's own BOOT event before sending the first
command, so `tfwctl <serial-port> ping hello` succeeds on the very first
invocation rather than only the second. If the adapter you use does *not* reset the
board — DTR wired off, or a board that was already running — no BOOT event
ever comes and the wait simply falls through once the bound elapses; nothing
fails, the exchange just pays that bound once, at connect.

The ~2 second default is sized for the stock Arduino bootloader, which runs
briefly and jumps. **`tfw-boot` built with `BOOT_MEASURE=atecc608a` is
different**: it measures the whole application through the element, one SHA
command per 64-byte block. The driver allows the element up to 36 ms to run
each command (`TFW_ATECC_T_SHA`), and sending the block over the bus comes on
top. So anything but a small image can legitimately take several seconds
before the application starts and sends BOOT — longer than the
default bound. Pass a larger bound sized to the image you flashed when talking
to such a build: `tfwctl -boot-wait 10s ...`, or `tfw.WithBootWait` when using
the SDK directly.

**A BOOT event from a PREVIOUS session does not fool this.** Closing a port
does not stop the device transmitting — `tfwctl reset soft` followed by the
port closing, as one invocation does, leaves that BOOT event sitting wherever
the OS queues unread bytes, and the very next open would otherwise hand it
straight back as if it were fresh. `serialport.Open` purges that backlog
before returning the port (`ResetInputBuffer`, `TCIFLUSH`), and `Device`
independently asks the conn to purge itself too, on top of that — belt and
suspenders, because the second one works for any conn that offers the same
purge method, not only one this package opened. Neither is a wall-clock
guess: a purge discards whatever is ALREADY there at the moment it runs and
nothing else, so it cannot be tuned into discarding a genuine event no
matter how fast a board answers — which several boards this project supports
do, the ATtiny85 (no bootloader at all) among them.

## Talk to a device over Ethernet, or to an emulator's UART

```sh
tfwctl -timeout 90s tcp://:<port> caps
```

Over `tcp://` tfwctl does not dial: it **listens** on that address, which is
the endpoint you wrote into the device's network block (`netcfg set
--endpoint`), and runs the command on the first device to connect within
`-timeout`, because the device opens the connection. Over Ethernet the device
answers only its allow-list — `caps`, `pin`, `app`, the attestation verbs and
`ota-stage`, `ota-status`, `ota-activate` and `ota-confirm`. `pin` only
describes a pin: the verbs that set, read or drive one (`mode`, `read`,
`write`, `analog`, `pwm`, `tone`, the pulse verbs), the timers, `ota-info` and
provisioning stay on serial. Port forms:
[cli.md](cli.md#ports); setting the device up:
[the Ethernet transport guide](../ethernet-transport/user.md).

`unix:<path>` dials an emulator's UART on a Unix socket (QEMU `-serial
unix:<path>,server=on`) and talks to it as to a serial port, with
`-boot-wait` ([cli.md](cli.md#ports)).

## Try it with no hardware at all

`tfwsim` is the real firmware, compiled to run on this machine. Build it once,
then point `tfwctl` at its pty:

```sh
make tfwsim
build/host/tfwsim --pty &   # prints the pty path to stderr
tfwctl <pty-path> caps
```

This is also how the SDK's own cross-implementation tests run — see
[engineering.md](engineering.md#test-strategy).

For DICE evidence — `ATTEST` and `ATTEST_CERT` — build the element-tier
simulator instead, `make tfwsim-atecc608a`, and start it with an identity:
`tfwsim` has no `ATTEST_CERT`, and answers `ATTEST` only with `--uds`. From a
Go test, `tfwsim.StartElement(t)` does both; see `api.md` and
`docs/dice-attestation/user.md`. Its evidence is a TEST identity: the
signatures verify, but the key is derived from a published string, so the
evidence proves nothing about a device.

For the Ethernet link, `tfwsim --eth` is the peer: it dials the endpoint in its
network block and serves the allow-list there, as an Ethernet build does; from
a Go test, `tfwsim.StartElementEthernet(t)` listens, starts it and returns both
links ([cli.md](cli.md#tfwsim--the-firmware-built-for-the-host)).

## Drive an output for a fixed time, safely

```sh
tfwctl <serial-port> mode 13 out
tfwctl <serial-port> timer 13 1 5s
```

The device — not this command, not your shell — reverts pin 13 after 5
seconds. You can unplug the host immediately after the command returns and the
pin still reverts on time; that's the property `TimerSet` exists to provide.
Check on it, cancel it early, or apply the final level:

```sh
tfwctl <serial-port> timer-query 13
tfwctl <serial-port> timer-cancel 13 apply
```

## Provision a secure element

`tfwprov` writes the config zone, locks it, generates the DeviceID key and UDS
inside the element, and locks the data zone — irreversibly, once you pass
`--commit --yes-i-mean-it`. Always in this order, every flag before the port:

**Do not commit `sdk/go/templates/atecc608a-dice.conf` to a part.** Its
`block2`, `block3` and both lock CRCs are placeholders that encode no slot
policy, and `--commit` writes the blocks of an unlocked part before it locks
them. Commit only your own reviewed template. The locks cannot be undone.

```sh
tfwprov --dry-run --config <your-template>.conf <serial-port>
tfwprov --commit --yes-i-mean-it --config <your-template>.conf <serial-port>   # IRREVERSIBLE; spare part first
tfwprov --verify --config <your-template>.conf <serial-port>
```

A flag after the port is not read: `tfwprov` prints its usage, exits 2 and
writes nothing.

A part that burns its own UDS (the ESP32 `hmac-p256` tier) has no element and
no template: `tfwprov` refuses `--config` on it. There `--commit
--yes-i-mean-it` burns the UDS eFuse key once, and nothing can undo it. Run
`--dry-run` first; it prints whether the part already holds a UDS
([cli.md](cli.md#modes)).

The device must be running a provisioning image (`PROVISION=1`); a production build
answers "unknown command" for every provisioning verb by design. Full
procedure, what's reversible and what isn't, and how to read the template:
`docs/device-provisioning/user.md`.

## Write your own host program

Import `tfw` and `serialport` directly rather than shelling out to
`tfwctl`; see `api.md` for the connect/call/error-match pattern and
`engineering.md` for every method's invariants. `tfw.New` waits for the BOOT
event as described above by default; pass `tfw.WithBootWait(0)` if you know
your adapter never resets the board and would rather not pay any bound at
connect at all.

## Flashing a board

Not this SDK's job. `avrdude` is the tool, called from the top-level
Makefile: `docs/development/flashing.md`.
