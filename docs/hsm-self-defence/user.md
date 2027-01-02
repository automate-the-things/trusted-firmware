# HSM self-defence: user guide

> **Status: NORMATIVE** · Scope: trusted-firmware, SPEC row `hsm-self-defence` (#50) · Last verified: 2027-01-02
> Conflicts with this document are defects. Fix them here first.

How to build the tamper-response application, drive it from a host and read its
record. The frames and status codes are in [api.md](api.md), the design in
[architecture.md](architecture.md).

The row is in progress. The application runs in simulators and on QEMU. It has
not run on the i.MX 95 board, where today every action answers unsupported and
every policy load is refused.

## What it does

The application runs on a microcontroller beside the processor it guards: the
Cortex-M7 beside the Cortex-A55 on the i.MX 95. It takes six signals and
answers each with actions.

| Signal | Source | Action | |
|---|---|---|---|
| S1 | the tamper pin | A1 | the Ethernet PHYs off |
| S2 | a boot authentication failure | A2 | the A55 off |
| S3 | a measurement that is not the expected one | A3 | the keys locked |
| S4 | an IMA appraisal failure, reported by the A55 | A4 | the keys wiped |
| S5 | an unexpected device on a bus | A5 | shutdown |
| S6 | the A55's heartbeat is late | A6 | the record |

A policy set says which actions follow which signal. It holds up to eight
policies, and the host selects one. It is signed with the tenant's key, and the
device takes no set or script that does not verify. A rule can name a script, a
signed list of actions sent on its own.

Lockdown is A1, A2, A3 and A6. It is the answer when there is no set, when the
selected policy has no rule for the signal, when a rule's script is not held,
and always for S6. Once latched it stays until a reset.

## Which build has it

| Build | What it is for |
|---|---|
| `make tfwsim-atecc608a` | the firmware on the host; every action succeeds |
| `make firmware BOARD=mps2-an505` | the QEMU image; two LEDs stand for the actions that stop the A55 or the system and for the wipe |
| `make firmware BOARD=frdm-imx95-m7 HSM=1 CRYPTO=soft` | the i.MX 95 image. CI builds it. `HSM` is 0 by default, and `HSM=1` on another tier is a build error |

`make docker-run CMD='make ...'` runs a build in the toolchain image. On any
other image the commands answer `TFW_ERR_UNKNOWN_CMD`.

The first two carry a throwaway test key whose private half is public, so they
are for tests only. To see the application work with no board, run its tests:
`make sdk-test` for the simulators and `make integration-test-cortex-m` for
QEMU.

## Drive it from a host

Use the device's serial port, or `unix:<path>` for an emulator's UART. The
commands are not served over Ethernet. Each line is one `tfwctl` command; in a
program, use the `HSM*` methods of `sdk/go`.

1. Load the policy set. The heartbeat period starts here.

   ```sh
   tfwctl <port> hsm-load policy-set.suit
   ```

2. Load each script the set names. The set comes first: a script no rule names
   is refused, and a new set drops the scripts it does not name.

   ```sh
   tfwctl <port> hsm-load script.suit
   ```

3. Select the policy. A new set starts on policy 0.

   ```sh
   tfwctl <port> hsm-select 2
   ```

4. Send the heartbeat more often than the set's period. One that comes late is
   S6, and it locks down.

   ```sh
   tfwctl <port> hsm-heartbeat
   ```

5. Report what the A55 sees, and the verifier's verdict.

   ```sh
   tfwctl <port> hsm-report ima        # S4
   tfwctl <port> hsm-report hotplug    # S5
   tfwctl <port> hsm-verdict clear     # or compromised
   ```

Load the set before the first report: with no set, any report is lockdown.

The set, the scripts, the selection and the record are in RAM. After a reset,
start again at step 1. A simulator on a pty ends when its port is closed, so
each `tfwctl` run there meets a new engine; to send several commands to one
engine, use one SDK connection.

An envelope is at most 1024 bytes and comes from the tenant. This project signs
none; its format is in [the ADR](adr-response-policy-format.md).

### Read the answer

Each command above prints the engine's state:

```
flags    0x03 (set held, locked)
selected 2
refused  0
```

`locked` means lockdown was decided; the record says whether each action
worked. `refused` counts the envelopes refused since the reset.

When a load is refused, the held set stays. The usual causes:

| Status | Look at |
|---|---|
| `TFW_ERR_CRYPTO` | the envelope is not signed by the key in this image, or was changed |
| `TFW_ERR_PROTECTED_REGION` | the set's sequence number is below that of the set loaded before, or equal to it on a different set |
| `TFW_ERR_UNSUPPORTED` | the envelope is for another board, its content is not in the format, or no rule names the script |
| `TFW_ERR_RANGE` | the file is truncated, or larger than a bound |
| `TFW_ERR_NO_SLOT` | eight scripts are held |

## Read the record

```sh
tfwctl <port> hsm-records        # every entry
tfwctl <port> hsm-record 0       # one entry; 0 is the oldest
tfwctl -json <port> hsm-records
```

A reported S4 with no set held prints entries of this form:

```
count 5, dropped 0
  0  at 1000  signal 4  result 0
  1  at 1000  action 1  result 0
  2  at 1000  action 2  result 0
  3  at 1000  action 3  result 0
  4  at 1000  action 6  result 0
```

- `at` is milliseconds since the device's reset, not a time of day.
- `signal` is followed by 1 to 6 for S1 to S6, `action` by 1 to 6 for A1 to A6,
  and `decision` by 0 for clear or 1 for compromised.
- `result` is the action's status code: 0 worked, 7 is
  `TFW_ERR_UNSUPPORTED`, the action this board cannot do yet.
- The record holds 32 entries and keeps the oldest. `dropped` counts those
  that came after it was full.

Read the record before the device is reset or loses power: both empty it.

## What is not done yet

On the i.MX 95:

- The tenant key and the class ids are zero, so no policy set loads.
- The ids A1, A2 and A5 need are zero, so those actions answer unsupported. A3
  is done by powering the A55 off, and so answers the same.
- A4 deletes no key yet.
- S1, S2, S3 and S5 have no source: their ids and vectors are not set.
- The tamper notice to the A55 has no channel.

On every build, the record and the sequence floor do not survive a reset.

What each part waits for is in
[engineering.md, What the row lacks](engineering.md#what-the-row-lacks).
