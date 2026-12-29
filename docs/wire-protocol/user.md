# Wire protocol — user guide

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

Task-oriented usage of the wire protocol from a host. For the reference
client's flags, see `cli.md`; for the full command inventory, `api.md`.

## Connect and discover

Every session starts the same way: open the port, issue `CAPS` once, and
cache the answer. Everything else — which pins do PWM, whether attestation
is available, how large a payload the device accepts — follows from it.

```go
conn, _ := serialport.Open("<port>", serialport.DefaultBaud)
dev := tfw.New(conn)
caps, err := dev.Caps(context.Background())
```

A `*ProtocolVersionError` here means the device's protocol major differs
from this host's — the frames themselves may not parse the same way, and
nothing beyond `CAPS` should be trusted. `caps` is still returned alongside
the error so the mismatch can be logged.

Equivalently from the shell: `tfwctl <port> caps`.

## Prove the path works

`PING` echoes a payload through framing, dispatch and back, touching no
hardware — the first thing to run against an unfamiliar device or a new
transport.

```sh
tfwctl <port> ping hello
```

## Read a pin's descriptor before using it

`CAPS` with a one-byte pin index returns that pin's flags, port/bit, ADC
channel and PWM state, so a host discovers a board instead of hardcoding
one. Check `PWM` before assuming a pin can carry a duty cycle: a pin whose
compare unit was spent on the millisecond tick reports no PWM flag and a
distinct `PWMSystemTick` value — not the same as "no compare unit at
all," and not something a different pin can fix.

```sh
tfwctl <port> pin 13
```

## Drive a pin and let the device revert it

`TIMER_SET` drives a pin to a level and has the **device** revert it after a
duration — the deadline is owned by the device so a host that crashes with a
load energised does not leave it energised.

```sh
tfwctl <port> timer 13 1 5s            # drive pin 13 high for 5s, then low
tfwctl <port> timer-query 13           # active? held level? time remaining?
tfwctl <port> timer-cancel 13 apply    # end it now: drive pin 13 low
tfwctl <port> timer-cancel 13          # drop the timer, leave the pin as it is
```

Without `apply` the pin stays at the held level and nothing reverts it later, so
a load that must not stay energised needs `apply`.

## Stage an image, then activate it

`OTA_END` finishes the stream and checks the image's trailer and SHA-256 in
the external store; the signature and the floor are checked by tfw-boot;
the session keeps its measurement in RAM, and it takes nothing. `OTA_ACTIVATE`
is the separate step that does: the device re-verifies the staged image, writes
the store's `MARK`, and takes the image at the next reset, or resets now.
Activating is the control plane's call, so the two are separate verbs
(`../ota/user.md`). The device answers
`OTA_ACTIVATE` with `TFW_ERR_AUTH_REQUIRED` unless an `OTA_AUTH` carrying the
row key's ES256 signature (64 bytes r||s; `../ota/api.md`, "Authorization by
the row key") immediately precedes it. While an activation is pending, the same
request repeated is accepted without one, and a request with the other mode
answers `TFW_ERR_BAD_STATE`. On an image that links the operator session,
`OTA_ACTIVATE` needs that session open too. tfwctl sends the `OTA_AUTH` from
`--sig=<128 hex digits>` or `--sig-file=<path>` (raw bytes or hex) and signs
nothing; without one it sends nothing and exits 1.

```sh
tfwctl <port> ota-stage image.bin              # stage only
tfwctl <port> ota-activate --sig-file=<sig>    # taken at the next reset
tfwctl <port> ota-activate --sig-file=<sig> now  # the device resets now
tfwctl <port> ota-stage --activate=now --sig-file=<sig> image.bin
```

The session's verified state lives in RAM, so a board that resets when its
port is opened (the Mega 2560 over USB serial) has lost it by the time a
separate `ota-activate` run speaks, and answers `TFW_ERR_BAD_STATE`. There,
stage with `--activate` or `--activate=now` and a signature, which sends
`OTA_AUTH` and `OTA_ACTIVATE` on the same connection.

## Handle events

A device may send an unsolicited event. `TFW_EVENT_BOOT` (`tfw.EventBoot`)
means it restarted underneath the host and every cached assumption
(including `Caps`) needs re-fetching. `TFW_EVENT_DEADMAN` and
`TFW_EVENT_COUNTER_WRAP` are reserved ids that no build sends. Events
accumulate on the `Device` and are read with `Events()`:

```go
for _, ev := range dev.Events() {
    if len(ev.Payload) == 0 {
        continue // tfw-boot's events carry no payload
    }
    switch ev.Payload[0] {
    case tfw.EventBoot:
        caps, _ = dev.Caps(ctx) // re-establish everything
    }
}
```

Events never arrive mid-reply: the device only emits one when no response is
in flight, so a host never has to reassemble a reply with an event spliced
into it.

## Recognise what a status means before acting on it

Every response carries a `Status`. A caller checking a specific failure uses
`errors.Is` against the returned error (which is the `Status` itself, or a
wrapping error type — see `../host-sdk/architecture.md`); a caller logging an
unrecognised value gets a readable "unrecognised status N" rather than a
crash, which is what lets an old host talk to a device with a newer status
vocabulary. See `api.md` for the full status table.

## Provisioning is a separate, guarded tool

`tfwprov`, not `tfwctl`, and only against a device built with
`TFW_FEATURE_PROVISION` — a fielded device has no provisioning handler at
all and answers `TFW_ERR_UNKNOWN_CMD`. See `../device-provisioning/user.md`.
