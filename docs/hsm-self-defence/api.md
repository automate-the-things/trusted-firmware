# HSM self-defence: API

> **Status: NORMATIVE** · Scope: trusted-firmware, SPEC row `hsm-self-defence` (#50) · Last verified: 2027-01-02
> Conflicts with this document are defects. Fix them here first.

The `HSM_*` commands on the wire and in `sdk/go`. The frames around them, the
other commands and the vectors are those of [the wire protocol](../wire-protocol/).
What the commands drive is in [architecture.md](architecture.md); how to use
them is in [user.md](user.md).

## Which image answers

The commands are in an image built with `TFW_FEATURE_HSM`. Any other image
answers `TFW_ERR_UNKNOWN_CMD` (4).

| Image | Build | Tenant key |
|---|---|---|
| mps2-an505, on QEMU | `CRYPTO=soft`; the board's `profile.mk` sets `HSM := 1` | the test key of `testdata/suit_vectors.h` |
| frdm-imx95-m7 | `HSM=1 CRYPTO=soft`; `HSM` is 0 by default. CI builds it, and it has not run on the board | all zero, so every complete envelope that reaches the signature check is refused |
| `tfwsim-atecc608a`, `tfwsim-manifest` | the host simulators (`mk/host.mk`) | the test key |

The commands are for the serial link. They are not on the Ethernet allow-list
(`src/proto/link_eth.h`): a peer on a link that applies the list gets
`TFW_ERR_UNKNOWN_CMD`.

## Wire

Multi-byte values are little-endian. The ids are in `include/tfw/protocol.h`,
the payload bounds in `src/core/commands.def` and the handlers in
`src/core/hsm_cmd.c`.

| Id | Command | Request | Reply |
|---|---|---|---|
| `0x76` | `HSM_HEARTBEAT` | none | the state |
| `0x77` | `HSM_REPORT` | `[signal:1]` | the state |
| `0x78` | `HSM_VERDICT` | `[verdict:1]` | the state |
| `0x79` | `HSM_SELECT` | `[index:1]` | the state |
| `0x7A` | `HSM_LOAD` | `[total:2][offset:2][bytes:0..60]` | the state |
| `0x7C` | `HSM_RECORD_READ` | `[index:1]` | `[count:1][dropped:2][at:4][kind:1][what:1][result:1]`, 10 bytes |

`0x7B` is `PROV_WRITE_PUBKEY`, not a command of this channel.

### The state

Five of the commands answer the engine's state, 6 bytes:
`[flags:1][selected:1][refused:4]`.

| Field | Meaning |
|---|---|
| `flags` bit 0 (`0x01`) | a verified policy set is held |
| `flags` bit 1 (`0x02`) | lockdown is latched; only a reset clears it |
| `flags` bit 2 (`0x04`) | the keys are wiped, and the wipe was acknowledged |
| `selected` | the index of the policy in use; 0 after a reset and after each policy set that loads |
| `refused` | envelopes refused since the reset |

`refused` counts an `HSM_LOAD` whose first chunk names a bad total, and each
complete envelope the engine refuses. It does not count a chunk out of
sequence or one that runs past its total.

The state says that lockdown was decided, not that each action worked. Each
action's result is in the record.

### The time

The five commands that answer the state first give the engine the time. When a
set is held, lockdown is not latched and the last heartbeat is older than the
set's period, that raises S6 (heartbeat loss) and locks down before the
command itself is handled. This holds for a command that is then refused, and
for a late `HSM_HEARTBEAT`. `HSM_RECORD_READ` does not do this. A firmware
image also gives the engine the time on every pass of its main loop
(`src/core/hsm_loop.c`); the simulators do so only on a command.

### The status codes

Codes are those of `include/tfw/status.h`. A refusal carries no state.

| Command | Status | When |
|---|---|---|
| any | `TFW_ERR_UNKNOWN_CMD` (4) | the image does not have the channel, or the link does not admit the command |
| any | `TFW_ERR_BAD_ARGC` (5) | the payload length is outside the command's bounds. The engine is not called |
| `HSM_REPORT` | `TFW_ERR_RANGE` (11) | `signal` is not 4 or 5 |
| `HSM_VERDICT` | `TFW_ERR_RANGE` (11) | `verdict` is above 1; the last verdict stands |
| `HSM_SELECT` | `TFW_ERR_RANGE` (11) | `index` is past the held set, or no set is held; the selection stands |
| `HSM_LOAD` | see [below](#hsm_load) | |
| `HSM_RECORD_READ` | `TFW_ERR_RANGE` (11) | `index` is at or past `count`; any index of an empty record |
| `HSM_RECORD_READ` | the store's status | the record's store cannot be read. The store on main is RAM and has no such failure |

`HSM_HEARTBEAT` has no refusal of its own.

### HSM_HEARTBEAT

Sets the time of the last heartbeat. The period is the held set's; with no set
there is no period. While lockdown is latched, each heartbeat also sends the
last tamper notice again through the port. No port on main has a channel for
the notice.

### HSM_REPORT

| `signal` | Meaning |
|---|---|
| 4 | S4: an IMA appraisal failure |
| 5 | S5: an unexpected device on a bus |

The engine records the signal and responds before the reply is sent. With no
set held, or when the selected policy has no rule for the signal, the response
is lockdown. Otherwise it is the rule's actions, or those of the script the
rule names; a script that is not held is lockdown. A rule's wipe does not run
for a reported signal.

### HSM_VERDICT

| `verdict` | Meaning |
|---|---|
| 0 | clear |
| 1 | compromised |

The verdict is recorded and kept with its time. It starts no action.

### HSM_SELECT

Selects the policy at `index` in the held set. The record gets no entry.

### HSM_LOAD

Carries one SUIT envelope of 1 to 1024 bytes, a policy set or a script, in
chunks. `total` is the envelope's length and is the same in each chunk.
`offset` is the number of bytes sent before this chunk.

- A chunk at offset 0 begins an envelope and replaces one that is pending.
- Each later chunk starts where the one before it ended.
- A chunk that does not complete the envelope answers the state. That reply
  says nothing about the envelope.
- The chunk that completes it has the envelope verified and applied. Its reply
  is the verdict on the whole envelope.
- The buffer is empty after the last chunk, accepted or not, and after any
  refusal of a chunk that reached the handler.

A chunk is refused with `TFW_ERR_RANGE` (11):

| When | Counted in `refused` |
|---|---|
| `offset` is 0 and `total` is 0 or above 1024 | yes |
| `offset` is not 0 and no envelope is pending, `total` differs, or `offset` is not the received count | no |
| the bytes run past `total` | no |

A complete envelope is refused with one of these. Each is counted, and the
held set, the scripts and the selection stay as they were.

| Status | When |
|---|---|
| `TFW_ERR_UNSUPPORTED` (7) | the envelope, or the payload, is not the structure the reader takes ([the ADR](adr-response-policy-format.md)) |
| `TFW_ERR_UNSUPPORTED` (7) | the vendor or class id is not the board's, or a policy class carries a script, or a script class a policy set |
| `TFW_ERR_UNSUPPORTED` (7) | the policy set pairs S4 with a wipe |
| `TFW_ERR_UNSUPPORTED` (7) | the held set does not name the script |
| `TFW_ERR_RANGE` (11) | the envelope is truncated, or a length, count or integer is past its bound |
| `TFW_ERR_RANGE` (11) | the payload is missing, or its name or size is not the manifest's |
| `TFW_ERR_CRYPTO` (14) | the signature does not verify under the image's tenant key, or a digest does not match |
| `TFW_ERR_PROTECTED_REGION` (16) | the policy set's sequence number is below the floor, or equals it and the manifest is another one |
| `TFW_ERR_NO_SLOT` (12) | eight scripts are held and this is a new one |

An accepted policy set replaces the held one, moves the floor to its sequence
number, selects policy 0, restarts the heartbeat period and drops each script
it does not name. The floor is in RAM: a reset puts it back to the image's
minimum, `TFW_HSM_FLOOR_MIN`, 0 by default. An accepted script is added; one
that is already held is accepted and changes nothing.

Neither clears lockdown. When a set carries expected values and the port
measures a mismatch or cannot complete the measurement, the set is held, S3 is
raised and the reply is still the state. A port that answers
`TFW_ERR_UNSUPPORTED` raises nothing; mps2-an505 and the simulators do so, and
so does frdm-imx95-m7 while its ids are zero.

### HSM_RECORD_READ

Reads one entry; `index` 0 is the oldest. `count` and `dropped` are the
record's totals and are in each reply.

| Field | Meaning |
|---|---|
| `count` | entries held, at most 32 |
| `dropped` | entries refused since the record was full; stops at 0xFFFF |
| `at` | the engine's clock when the entry was made, in milliseconds since the reset |
| `kind` | 1 signal, 2 decision, 3 action |
| `what` | by `kind`: the signal, the verdict, or the action |
| `result` | an action's status code; 0 for the other kinds |

| `what` | Signal (`kind` 1) | Action (`kind` 3) |
|---|---|---|
| 1 | S1, the tamper pin | A1, the PHYs off |
| 2 | S2, a boot authentication failure | A2, the A55 off |
| 3 | S3, a measurement mismatch | A3, the keys locked |
| 4 | S4, an IMA appraisal failure | A4, the keys wiped |
| 5 | S5, an unexpected device | A5, shutdown |
| 6 | S6, heartbeat loss | A6, the record |

For `kind` 2, `what` is 0 clear or 1 compromised. A decision entry is made for
each `HSM_VERDICT`, and each time a rule with a wipe is decided for a signal
the M7 observed itself.

No command writes or erases the record. It is in RAM, so a reset empties it.

## Go SDK

The methods are on `Device` in `sdk/go/hsm.go`. A device's refusal is its
status code as an error.

| Method | Command | Refused before the wire (`ArgRangeError`) |
|---|---|---|
| `HSMHeartbeat(ctx)` | `HSM_HEARTBEAT` | |
| `HSMReport(ctx, signal)` | `HSM_REPORT` | `signal` is not `HSMSignalIMAViolation` or `HSMSignalHotplug` |
| `HSMVerdict(ctx, verdict)` | `HSM_VERDICT` | `verdict` is not `HSMVerdictClear` or `HSMVerdictCompromised` |
| `HSMSelect(ctx, index)` | `HSM_SELECT` | |
| `HSMLoad(ctx, envelope)` | `HSM_LOAD`, once for each 60 bytes | the envelope is empty or above `HSMEnvelopeMax` (1024) |
| `HSMRecordRead(ctx, index)` | `HSM_RECORD_READ` | |
| `HSMRecordReadAll(ctx)` | `HSM_RECORD_READ`, once for each entry | |

The first five return `*HSMState`; test its `Flags` with `HSMSetHeld`,
`HSMLocked` and `HSMWiped`. `HSMLoad` stops at the first refusal and returns
it. `HSMRecordReadAll` returns no entry and no error for an empty record; on a
refusal other than `StatusErrRange` it returns the entries read before it. A
reply shorter than the command's is a `ShortReplyError`.

The SDK does not read, build or sign an envelope.
