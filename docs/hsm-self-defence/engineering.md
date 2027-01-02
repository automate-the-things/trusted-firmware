# HSM self-defence: engineering

> **Status: NORMATIVE** · Scope: trusted-firmware, SPEC row `hsm-self-defence` (#50) · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

The implementation contract and the test plan. The slices "Slices" lists
as done are on main and their tables met (marked **Met**); the board level is
not. Design status: PROPOSED; in part on main, as each slice's row says. Nothing here names
an identifier that does not exist, except where it is marked proposed.

Design: [architecture.md](architecture.md); O1 to O11 are its §8, "Questions
of the i.MX 95 port". Policy format and check:
[adr-response-policy-format.md](adr-response-policy-format.md) ("ADR").
Commands: [api.md](api.md). Running it: [user.md](user.md).

## Surface reused

| Code | Today | What the row needs from it |
|---|---|---|
| `tfw_suit_read` (`src/core/suit.h:89`) | Reads and authenticates an envelope against the board's image key; detached payload only | A key argument and the integrated payload (ADR D1, D3), slice 1. **Met:** `tfw_suit_read_integrated` (`src/core/suit_integrated.c`), beside `tfw_suit_read` so no image link grows; vectors `SUIT_POLICY_*` and `SUIT_TENANT_PUB`; `test/unit/test_suit_integrated.c` |
| `tfw_suit_gate` (`src/core/suit.h:153`) | The image gate before activation | Unchanged, with its vectors |
| `TFW_SUIT_VENDOR_ID` (`include/tfw/config.h`), `TFW_SUIT_CLASS_ID` (`boards/*/board_profile.h`) | Vendor id; one class id per board | Two more class ids per board that runs the row (ADR D2), in its board profile. **Met:** `TFW_SUIT_POLICY_CLASS_ID` and `TFW_SUIT_SCRIPT_CLASS_ID` in every profile with an image class id (atmega328p, atmega2560, atmega32u4, esp32-qemu, esp32p4-poe, frdm-imx95-m7) and in mps2-an505's, all zero by default in `include/tfw/config.h` (no class); `tfw_suit_read_integrated` holds them and returns the kind |
| `tools/suit-emit/` | Emits image envelopes for the vectors | Emits policy sets and scripts, signed with a throwaway test key |
| `testdata/suit_vectors.h` | Literal SUIT vectors | New literal vectors beside the old ones; no old vector changes |
| micro-ecc (`src/third_party/micro-ecc/`) | ES256 verify in software (`boot/verify/verify_p256_soft.c`) | The policy signature on the M7 |

**On main for the row** (host, `make host-test`, and tfwsim under
`make sdk-test`), beside the SUIT reader above (slice 1): the payload reader
and the decision engine, R1–R7 (`src/core/hsm_payload.c`, `hsm_engine.c`,
slice 2); the channel commands `0x76`–`0x7A` (`src/core/hsm_cmd.c`, slice 4)
and `0x7C` (slice 11b-1); their tests are under Requirements. Slice 3 links
the engine and its loop (`src/core/hsm_loop.c`) into the mps2-an505 QEMU image
(`boards/mps2-an505/profile.mk`, `HSM := 1`). The port the engine acts
through is `src/core/hsm_port.h`, five functions: `tfw_hsm_port_act` (A1–A6,
`TFW_HSM_ACT_*` in `src/core/hsm.h`), `tfw_hsm_port_key` (ADR D3),
`tfw_hsm_port_sense`, `tfw_hsm_port_measure` and `tfw_hsm_port_notice` (the
tamper-event record, which `src/core/hsm_notice.c` writes). Its
implementations are tfwsim's (`tools/tfwsim/hsm_port.c`: act, measure, key,
notice), QEMU's (`src/hal/cortex-m/mps2/hsm_port.c`: all five), the i.MX 95's
(`src/hal/cortex-m/imx95/hsm_port.c`: all five; the key is
`TFW_IMX95_HSM_TENANT_PUB`, all zero) and
the unit tests' (`test/unit/test_hsm_engine.c`, `test/unit/test_hsm_cmd.c`,
`test/unit/test_hsm_loop.c`). The notice answers `TFW_ERR_UNSUPPORTED` in
tfwsim, in QEMU and, until slice 5 of [plan 50](../plans/50.md), on the
i.MX 95.

### On main from row imx95

From #49 (`docs/imx95/engineering.md` §9, §10), each "met
(host, register model)" against `test/model/imx95_model.c` and built in CI, not
run on the board:

| On main | Where | What it gives this row |
|---|---|---|
| The board as data, id `0x41` (confirmed) | `boards/frdm-imx95-m7/` | The profile the port's ids and class ids go in |
| The SCMI client: Base PROTOCOL_VERSION, PROTOCOL_ATTRIBUTES; Clock CLOCK_CONFIG_SET, CLOCK_RATE_GET; Power domain POWER_STATE_SET; Reset domain RESET; System power SYSTEM_POWER_STATE_SET; Pin control PINCTRL_SETTINGS_CONFIGURE; imx-sm's Logical Machine Management LMM_SHUTDOWN | `src/hal/cortex-m/imx95/scmi.c`, `scmi.h` | A2 (the A55's logical machine or power domain off), A5 and, if a PHY sits behind a reset or power domain, A1. The channel is set in `board_profile.h`, and the console asks for its clock and pads over it (`console_pins.c`). A1, A2 and A5 send nothing while their ids are zero (imx95 question 21) |
| The SCMI shared-memory transport over an MU | `src/hal/cortex-m/imx95/scmi_mu.c`, `scmi_mu.h` | The path to the System Manager for A1, A2, A5 |
| The enclave's message layer: GET_INFO, session, key store, key management, KEY_GENERATE, signature generation, PUB_KEY_RECOVERY, signature verification, GET_RANDOM; and, on a layout the caller gives, key deletion, the event log and device attestation | `src/hal/cortex-m/imx95/ele_mu.c`, `ele_mu.h` | The session and key-store handles A3 and A4 need; A4's key deletion; S2's event log; the attestation and GET_INFO fields for S3. `hsm_port.c` and `hsm_intake.c` call it; while the enclave's MU base is zero they send nothing (imx95 questions 3 and 4) |
| LPUART7, RGPIO, WDOG5 behind `hal.h`; the tick | `src/hal/cortex-m/imx95/hal_*.c`, `src/hal/cortex-m/hal_tick.c` | The channel's UART until the MU channel exists; the time base S6 and *W* count from |
| The remoteproc resource table | `src/hal/cortex-m/imx95/rsc_table.c` | Nothing; it lets Linux load and start the M7 (architecture.md §8, O1). Only the default, development image links it; the `IMX_BOOT=1` image does not |

## Invariants

- **Fail closed.** A refused envelope changes nothing: the previous set, its
  selection and the floor stay (ADR D7). The refusal is counted.
- **Authenticate first.** No payload byte is parsed before the manifest digest
  and the signature hold (ADR D7, steps 1–3).
- **Lockdown is latched.** Nothing but a reset ends it, and no later set,
  selection or message lowers it (architecture.md §5, R6).
- **A wipe needs corroboration.** A4 runs only when R3 holds, and counts as
  done only once the enclave's strict operation is acknowledged
  (architecture.md §3, A4).
- **The default never wipes** (R1, R5).
- **The image key never verifies a policy**, and the tenant key never an image
  (ADR D3).
- **No new status code.** Every refusal maps to an existing one (ADR D7).
  Status codes and command ids extend and never renumber (`CLAUDE.md`).
- **No `#if` in the engine.** The engine is portable C. The SoC's actions sit
  behind one port header, implemented per SoC and by the mock, chosen by the
  object list and linked, never through a vtable (`CLAUDE.md`).
- **No `delay()`.** The heartbeat (S6) and the window *W* are counted from the
  HAL's time base, never by busy waiting.

## Error semantics

ADR D7 maps each step of the check to `TFW_ERR_RANGE`, `TFW_ERR_UNSUPPORTED`,
`TFW_ERR_CRYPTO` or `TFW_ERR_PROTECTED_REGION` (`include/tfw/status.h`), the
same mapping `tfw_suit_gate` uses for images. The channel commands (slice 4)
return these codes on the wire unchanged, and `TFW_ERR_RANGE` for a signal the
A55 may not report, a verdict past compromised, a selection past the set and a
load chunk out of sequence ([wire-protocol api](../wire-protocol/api.md)).

## Persistence

TCM only: the verified set, the selection, the floor since reset, the latch and
the record. Nothing survives a reset until durable storage exists
(architecture.md question 12; ADR question 8).

## Test strategy

Three levels, in this order. A level starts only when the one before it is
green in CI. Every test is in `make ci`, with no skip guard: a test that cannot
run fails.

### 1. Host: the verifier and the engine (`make host-test`)

Unit tests under `test/unit/`, against the mock HAL. Vectors are literals in
`testdata/`, emitted once by `tools/suit-emit` with a throwaway test key and
never recomputed by the code they pin.

**The verifier** (slice 1), one case per row of ADR D7:

| Case | Expect |
|---|---|
| A policy set signed with the tenant key | `TFW_OK`; set, floor and selection replaced. **Met:** `test_a_set_signed_with_the_tenant_key_replaces_set_floor_and_selection` (slice 2) |
| The same set, verified with the image key | `TFW_ERR_CRYPTO`. **Met:** `test_the_same_set_with_the_image_key_is_crypto` (slice 2) |
| An image manifest presented as a policy set; another board's policy class; another vendor; a class of all zero | `TFW_ERR_UNSUPPORTED` (class id). **Met** |
| A script presented as a policy set, and the reverse: a kind the caller does not expect, and a class that claims one kind while its payload carries the other | `TFW_ERR_UNSUPPORTED`. **Met** |
| A board with no policy or script class (all zero) | Every envelope `TFW_ERR_UNSUPPORTED`. **Met:** `test_suit_integrated_unbound` (the ATtiny85's profile) |
| One flipped bit in the signature, the manifest, the payload | `TFW_ERR_CRYPTO`. **Met:** `test_a_flipped_bit_or_a_truncation_is_refused` (slice 2) |
| The integrated payload missing, or its size wrong | `TFW_ERR_RANGE`. **Met:** `test/unit/test_suit_integrated_mutate.c` (slice 1) |
| Truncated at every byte; larger than the buffer | `TFW_ERR_RANGE`. **Met:** truncation by `test_a_flipped_bit_or_a_truncation_is_refused` (slice 2); larger than the buffer by `test_hsm_cmd`'s `test_an_envelope_larger_than_the_buffer_is_refused` (slice 4), where HSM_LOAD's first chunk names a total past the 1024-byte buffer |
| Sequence below the floor | `TFW_ERR_PROTECTED_REGION`. **Met:** `test_a_sequence_below_the_floor_is_protected_region` (slice 2) |
| Sequence equal to the floor, same digest; different digest | `TFW_OK`; `TFW_ERR_PROTECTED_REGION`. **Met:** `test_a_sequence_equal_to_the_floor_needs_the_same_digest` (slice 2); the digest is SHA-256 of the bstr-wrapped manifest, `tfw_suit_integrated_digest` |
| Every existing image vector | Unchanged results. **Met:** slice 2 changes no vector and no existing test, and all pass |

A mutation test (`test/unit/test_suit_mutate.c` is the pattern) checks that
removing any single comparison in the check fails a case. **Met:**
`test/unit/test_suit_integrated_mutate.c` reaches every refusal path of
`src/core/suit_integrated.c` with one case each, pinning the exact status;
a manifest is behind the signature, so its cases are signed at run time by
`tools/suit-emit/` with the throwaway tenant key. The kind is read from the
class id and checked against the payload's top-level type (a map is a policy
set, ADR D5; an array a script, D6); the rest of the payload is the engine's.
The sequence floor (the two rows above) is the engine's, in slice 2.

**The payload reader and the decision engine** (slice 2):

| Case | Expect |
|---|---|
| Every row of architecture.md §5's table | That row's response. **Met:** `test_row_*`, one per row |
| R1–R7, each on its own | The rule's response. **Met:** `test_r1_*` to `test_r7_*`, three for R3; for R7, `test_r7_every_load_refusal_counts_once` and `test_r7_an_unnamed_script_counts_with_scripts_held` prove each `tfw_hsm_load` refusal steps the count by one |
| An unknown map key, signal or action; a non-deterministic encoding | `TFW_ERR_UNSUPPORTED`, set unchanged. **Met:** `test/unit/test_hsm_payload.c`; through the engine, `test_r7_a_refused_envelope_leaves_the_previous_policy` |
| Each bound (policies, rules, actions) at its limit and one past it | Accepted; `TFW_ERR_RANGE`. **Met:** `test_each_bound_at_its_limit_and_one_past`, with the expected values (8 keys, 64 bytes) and a period past 32 bits |
| A selection out of range | Refused, selection unchanged. **Met** |
| A script named by a digest the set does not hold | Lockdown. **Met:** `test_a_script_the_engine_does_not_hold_locks_down` |
| A wipe with *V* outside *W*; with *V* not "compromised"; on S6 | No wipe. **Met:** `test_r3_a_wipe_needs_a_compromised_verdict_inside_w`, `test_row_heartbeat_loss_locks_down_and_never_wipes` |
| Lockdown, then any input | Still locked down. **Met:** `test_r6_lockdown_then_any_input_is_still_locked_down` |

The actions are recorded by the mock in order, so a test asserts the exact
sequence, not just the last action.

**Met** (slice 2): the reader is `src/core/hsm_payload.c`, the engine
`src/core/hsm_engine.c`, both portable C behind `src/core/hsm.h` and the port
header `src/core/hsm_port.h` (architecture.md question 16), with no dynamic
allocation. Every input is literal CBOR, wrapped by `tools/suit-emit/` and
signed at run time with the throwaway tenant key.

How the engine reads the rows where architecture.md leaves a choice:

- The floor starts at the built-in minimum, and a set at that sequence is
  accepted while no set has been verified (ADR D4).
- A script loads only while the current set names its digest
  (`TFW_ERR_UNSUPPORTED` otherwise); eight are held (`TFW_ERR_NO_SLOT` past
  that); a new set drops those it no longer names.
- A decision is taken at a signal only; a verdict alone acts on nothing (R4).
  A verdict other than "compromised" counts as not compromised.
- R3's deterministic signal is one the M7 observes itself (sense path, timer,
  measurement). HSM_REPORT's S4 and S5 enter as reported: the rule's other
  actions run, never the wipe, and no verdict is consulted. A set pairing S4,
  which arrives only reported, with a wipe is refused at load
  (`TFW_ERR_UNSUPPORTED`), as #50 plan question 3 confirms.
- S6 locks down whatever *P* says, and never wipes (R5). After lockdown a
  signal still runs *P*'s actions, but the latch never clears and the
  heartbeat timer stops.
- A script-ref of 31 bytes is not the CDDL (`TFW_ERR_UNSUPPORTED`); one of 33
  is past the bound (`TFW_ERR_RANGE`).

Open: *D* (the signals seen within *W*) is not kept, as no row reads it yet.

**The channel commands** (slice 4): HSM_HEARTBEAT `0x76`, HSM_REPORT `0x77`,
HSM_VERDICT `0x78`, HSM_SELECT `0x79` and HSM_LOAD `0x7A`
([wire-protocol api](../wire-protocol/api.md)), handled in `src/core/hsm_cmd.c`
over the engine, gated by `TFW_FEATURE_HSM` in `src/core/commands.def`. Every
reply that is not a refusal is the state `[flags][selected][refused u32]`.
Each handler ticks the engine first, so a late heartbeat is S6 at the next
message, and takes the tenant key from `hsm_port.h`, never from the channel.
LOAD reassembles `[total:2][offset:2][≤60 bytes]` chunks in the 1024-byte
envelope buffer and verifies the whole envelope at the last.

| Case | Expect |
|---|---|
| The envelope in chunks of every size, an empty first chunk, a chunk out of sequence, offset 0 again | Held once whole; a chunk out of sequence, or one longer than is left, drops the envelope, `TFW_ERR_RANGE`, and is not counted (R7 counts what tfw_hsm_load refuses, the unnamed-script and NO_SLOT refusals included; a dropped chunk never reaches it). **Met:** `test/unit/test_hsm_cmd.c` |
| A total of 0 or past the buffer; an envelope that fills it | `TFW_ERR_RANGE`, counted; read. **Met** |
| One flipped signature byte | `TFW_ERR_CRYPTO`, counted, the held set kept. **Met** |
| SELECT with no set, in the set, past it | `TFW_ERR_RANGE`; the state; `TFW_ERR_RANGE`. **Met** |
| REPORT of S1–S3, S6 or an unknown signal; S4 or S5 with no set; S4 under a set naming S1 alone | `TFW_ERR_RANGE`; lockdown (R1); lockdown (R2). **Met** |
| VERDICT clear, compromised, past them | The state; the state; `TFW_ERR_RANGE`. **Met** |
| HEARTBEAT in time; late; any message late | No action; S6 lockdown at that message. **Met** |
| The wire vectors of the five commands | The literal frames in `testdata/vectors.h` and `sdk/go/internal/vectors`. **Met:** `test/unit/test_frame.c`, `sdk/go/codec_test.go` |

`tfwsim-atecc608a` and `tfwsim-manifest` are the simulators built with
`TFW_FEATURE_HSM` (`TFWSIM_HSM_SRCS`, `mk/host.mk`); the others answer
`HSM_*` with `TFW_ERR_UNKNOWN_CMD`. Against `tfwsim-atecc608a`
(`make sdk-test`), on the literal policy envelope tfwsim's key signs:
`sdk/go/hsm_record_tfwsim_test.go` reads the record and checks that a reported
signal and its actions are kept with no wipe; `sdk/go/cmd/tfwctl/e2e_hsm_test.go`
and `e2e_hsm_lockdown_test.go` drive each `hsm-*` verb (heartbeat, report,
verdict, select with no set, load of an unsigned envelope, the record).
**Met.**

### 2. QEMU: the loop (slice 3)

The engine and its loop on the generic Cortex-M port, on QEMU `mps2-an505`
(`src/hal/cortex-m/mps2/hsm_port.c`, `HSM := 1` in its profile). The board's
port maps the FPGAIO switches to S1 and S5, the LEDs to the actions, and a
UART to the channel. `make integration-test-cortex-m` signs the sets of
`test/integration/cortex-m/hsm_sets.c` and runs the cases through
`test/integration/cortex-m/qemu_test.sh` and wirecheck. **Met.**

| Case | Expect |
|---|---|
| No set loaded, S5 by HSM_REPORT | Lockdown |
| A forged set | Refused and counted; the default stays |
| A replayed set, below the held set's floor | Refused and counted; the held set stays |
| A valid set, then silence past the heartbeat period | Lockdown, no wipe |
| S5 by HSM_REPORT with a "compromised" verdict inside *W*, on a set that pairs them with wipe | The rule's other actions, no wipe: a signal the A55 reports never starts one |
| The same signal with no verdict | The rule's actions, no wipe |

No case wipes: QEMU does not model the board's switches, so a lapsed heartbeat
is the only signal the M7 raises itself, and no enclave is emulated. The wipe,
and a laxer set after lockdown, are proved on the host by
`test/unit/test_hsm_engine.c`.

### 3. The board

On an FRDM-IMX95-PRO, once rows `imx95` (#49) and trusted-imx95's M7 logical
machine exist. This level leaves this row (#50 plan questions 8 and 9): the row closes at simulator and CI level, and the plan here is the
future bench row's.

- The SCMI actions (A1, A2, A5) are first tested on the host against recorded
  SCMI messages, then on the board.
- The enclave (S3, A3, A4) is first tested on the host against a model of the
  messaging unit, then on the board with throwaway keys only.
- The board's factory state is recorded before any write. Any fuse or tamper
  configuration is the owner's decision; nothing is fused by a lane.
- End to end: a stand-in detector on the A55 sends the heartbeat, the verdict
  and the selection.

The board's `HSM=1` image (#50 slice 2; the `soft:HSM=1` row of
`boards/frdm-imx95-m7/profile.mk`, built in CI, never loaded on the board)
with no set and no heartbeat sender, read from the code: the tenant key is
zero (`board_profile.h`, plan question 2), so every HSM_LOAD is refused and
no set is ever held. With no set there is no heartbeat period, so
`tfw_hsm_tick` raises no S6 by time (`src/core/hsm.h`): the absent sender
locks nothing down. The intake's ids are zero, so `tfw_hsm_port_sense`
raises nothing; a signal that did arrive (HSM_REPORT of S4 or S5) would lock
down by R1, and lockdown's A1, A2, A3 answer `TFW_ERR_UNSUPPORTED` and send
nothing while the SCMI ids are zero (slice 5), each status kept in the
record. The image idles, the A55 untouched.

## Requirements

The scope in [architecture.md section 1](architecture.md#1-scope-and-non-goals),
one requirement per line, against main. "Host" means the unit build
under the mock HAL (`make host-test`) and, for the i.MX 95 port, the register
model `test/model/imx95_model.c`; nothing in this table has run on the board.
Signals S1–S6 and actions A1–A6 are architecture.md §2 and §3.

| # | Requirement | Status | Code | Test |
|---|---|---|---|---|
| 1 | The M7 application of row `imx95`, on the `cortex-m` port, enforces the tamper response | **Partial.** The engine, `hsm_cmd.c` and the loop link into an HSM image on the soft tier (`HSM_SRCS`, `mk/firmware.mk`) and run on QEMU `mps2-an505`; the i.MX 95 image links them in the `soft:HSM=1` row (built in CI, not run on the board), verifying under micro-ecc (O2) and the board's tenant key, zero until go-trusted-platform names it (#50 plan questions 1, 2) | `src/core/hsm_loop.c`, `src/hal/cortex-m/mps2/hsm_port.c`, `src/hal/cortex-m/imx95/hsm_port.c`, `mk/firmware.mk`, `boards/frdm-imx95-m7/profile.mk` | `test/unit/test_hsm_loop.c`; `test_the_boards_key_is_the_profiles`, `test_a_zero_tenant_key_verifies_nothing`, `test_the_boards_key_is_not_the_test_vectors_key` (`test_imx95_hsm_port.c`); the firmware matrix row `frdm-imx95-m7 soft:HSM=1`; `make integration-test-cortex-m` (`test/integration/cortex-m/qemu_test.sh`, `hsm_sets.c`); the board's image on the register model, the engine, loop, SUIT reader and soft verifier linked with the i.MX 95 port: `test_imx95_hsm_image`, `test_imx95_hsm_image_ids` (`test/unit/test_imx95_hsm_image.c`, #50 slice 9) |
| 2 | A compromised A55 cannot suppress the response | **Met on this side**; the remainder is trusted-imx95#914. Lockdown is latched (R6) and silence locks down (R5); H2, the M7 closed to the A55, is trusted-imx95's ("What the row lacks" below; architecture.md §8, O1). Remoteproc is development-only (O1 answered), so the boot container's `IMX_BOOT=1` image links no resource table and only the default development image keeps one | `src/core/hsm_engine.c`, `boards/frdm-imx95-m7/profile.mk` | `test_r6_lockdown_then_any_input_is_still_locked_down`, `test_r5_silence_past_the_heartbeat_period_locks_down` (`test/unit/test_hsm_engine.c`); `test_imx_boot_links_no_resource_table`, `test_the_slot_image_keeps_its_resource_table` (`scripts/test_provenance.py`) |
| 3 | Input S1, the EdgeLock tamper pins | **Partial: host.** Taken as the System Manager's SCMI notification (Q2 (b)); the receiver, the NOTIFY subscription and S1's ids are open (IMX95SRM) | `src/hal/cortex-m/imx95/hsm_intake.c` | `test_s1_notification_raises_the_tamper_signal_once` (`test/unit/test_imx95_hsm_intake.c`) |
| 4 | Input S2, AHAB failures | **Partial: host.** Polled through hsm_get_event (Q6 (a)); its message and event code are open, unconfirmed until the bench | `src/hal/cortex-m/imx95/hsm_intake.c` | `test_s2_event_raises_the_ahab_signal_on_one_session`, `test_s2_back_to_back_events_raise_two_signals` (`test/unit/test_imx95_hsm_intake.c`) |
| 5 | Input S3, measurement failures | **Partial: host.** Device attestation and GET_INFO compared with the set's expected values; the message id, layouts and S3 keys are zero placeholders (ADR Q9 (a)); the report's signature is not verified (architecture Q17) | `src/hal/cortex-m/imx95/ele_mu.c`, `hsm_port.c`, `src/core/hsm_engine.c` | `test_s3_attest_opens_attests_closes_and_compares` (`test/unit/test_imx95_hsm_port.c`), `test_s3_a_mismatch_or_failed_measurement_raises_s3` (`test_hsm_engine.c`) |
| 6 | Input S4, IMA violations (A55-reported) | **Met** on the channel: HSM_REPORT takes S4 | `src/core/hsm_cmd.c` | `test/unit/test_hsm_cmd.c`; `TestSimHSMReportTakesS4AndS5AndRefusesAnyOtherSignal` (`sdk/go/cmd/tfwctl/e2e_hsm_test.go`) |
| 7 | Input S5, hotplug events | **Partial.** A55-reported S5 is met on the channel; the M7 pin (Q1 (a), Q11 (c)) is host only, its pad and interrupt open (board schematic) | `src/core/hsm_cmd.c`, `src/hal/cortex-m/imx95/hsm_intake.c` | `test_s5_pin_raises_the_hotplug_signal_once` (`test_imx95_hsm_intake.c`); `TestSimHSMReportTakesS4AndS5AndRefusesAnyOtherSignal` |
| 8 | Input S6, loss of the A55 detector's heartbeat | **Met** (host, QEMU) | `src/core/hsm_engine.c`, `src/core/hsm_loop.c` | `test_row_heartbeat_loss_locks_down_and_never_wipes` (`test_hsm_engine.c`); `TestSimHSMHeartbeatAnswersTheEngineState`; the `hsm-*` cases of `make integration-test-cortex-m` |
| 9 | Action through the System Manager: power domains (A2) | **Partial: host.** Power-domain off and LMM_SHUTDOWN are coded; the channel is set and the ids are zero in `board_profile.h` (imx95 Q21, architecture Q7) | `src/hal/cortex-m/imx95/hsm_port.c`, `scmi.c`, `boards/frdm-imx95-m7/board_profile.h` | `test_a2_switches_the_a55_domain_off` (`test_imx95_hsm_port.c`); `test/unit/test_imx95_scmi.c`; through the engine on the board's image, `test_silence_sends_the_lockdown_frames_in_order` (`test_imx95_hsm_image_ids`) |
| 10 | Action: PHYs (A1) | **Partial: host.** Reset then power-off; which domain holds the PHYs is open (architecture Q10, Q7) | `src/hal/cortex-m/imx95/hsm_port.c` | `test_a1_resets_then_powers_off_on_the_next_token` (`test_imx95_hsm_port.c`); first of the lockdown frames on the board's image, `test_silence_sends_the_lockdown_frames_in_order` (`test_imx95_hsm_image_ids`) |
| 11 | Action through the enclave: key zeroisation (A4) | **Partial: host.** Per-key strict delete, done only on acknowledgement; key-group delete and whole-store wipe open (Q5); whether the M7 reaches go-xkms's store open (Q4). On the board A4 answers unsupported and sends nothing until #50 slice 11: the A55 off first, then go-xkms deletes the keys at its next start on the M7's signed request (#50 plan question 5); the driver stays host-tested with test ids. A3 (`TFW_HSM_ACT_KEYS_LOCK`) is the A55 powered off through A2's path (O5, #50 plan question 4's recommended answer, #50 slice 3): a policy naming A3 alone powers the A55 off, unsupported and silent while the A55's ids are zero; lockdown sends A2 then A3, two requests to the System Manager, each status recorded | `src/hal/cortex-m/imx95/ele_mu.c`, `hsm_port.c` | `test_a4_acknowledged_deletes_every_key_strictly_and_closes`, `test_the_boards_a4_is_unsupported_until_go_xkms_names_its_store`, `test_a3_alone_powers_the_a55_off`, `test_a3_with_no_a55_id_is_unsupported_and_sends_nothing`, `test_lockdown_sends_a2_then_a3_and_reports_each` (`test_imx95_hsm_port.c`); `test_a_good_delete_is_strict_and_acknowledged` (`test/unit/test_imx95_ele_mu.c`); on the board's image, `test_an_observed_s1_with_a_verdict_records_a4_unsupported_and_locks_down`, `test_a_reported_s4_with_a_verdict_sends_no_key_delete` (`test_imx95_hsm_image_ids`) |
| 12 | Action: shutdown (A5) | **Partial: host.** SYSTEM_POWER_STATE_SET forceful; permission open (Q7), id zero | `src/hal/cortex-m/imx95/hsm_port.c`, `scmi.c` | `test_a5_asks_a_forceful_shutdown` (`test_imx95_hsm_port.c`); with the board's zero ids the image sends no System Manager request, `test_the_boards_image_idles_on_silence_and_a_report_locks_down_sending_nothing` (`test_imx95_hsm_image`) |
| 13 | A tenant-signed response policy decides which action follows which signal | **Met** (host): integrated SUIT payload under the tenant key; the payload reader; the floor | `src/core/suit_integrated.c`, `src/core/hsm_payload.c`, `src/core/hsm_engine.c` | `test/unit/test_suit_integrated.c`, `test/unit/test_hsm_payload.c`; `test_a_set_signed_with_the_tenant_key_replaces_set_floor_and_selection` (`test_hsm_engine.c`) |
| 14 | A custom response script is a signed artefact too | **Met** (host): its own class id and kind, held under its SHA-256 | `src/core/hsm_payload.c`, `src/core/hsm_engine.c`, `include/tfw/config.h` (`TFW_SUIT_SCRIPT_CLASS_ID`) | `test_scripts_are_held_while_named_and_bounded`, `test_a_script_the_engine_does_not_hold_locks_down` (`test_hsm_engine.c`) |
| 15 | The M7 accepts only a policy or script whose tenant signature verifies; the image key never verifies a policy | **Met** (host, QEMU) | `src/core/suit_integrated.c`, `src/crypto/soft/verify_p256.c` | `test_the_board_key_is_refused_for_a_policy_envelope`, `test_the_policy_key_does_not_verify_an_image` (`test_suit_integrated.c`); `test/unit/test_verify_p256.c`; `TestSimHSMLoadOfAnUnsignedEnvelopeIsRefused` |
| 16 | The NPU model selects among signed policies and never acts on its own | **Met** (host): HSM_SELECT picks an index; a verdict alone acts on nothing (R4) | `src/core/hsm_cmd.c`, `src/core/hsm_engine.c` | `test_a_selection_out_of_range_is_refused_and_unchanged`, `test_r4_a_verdict_alone_acts_on_nothing` (`test_hsm_engine.c`) |
| 17 | The default response is lockdown | **Met** (host, QEMU) | `src/core/hsm_engine.c` | `test_row_any_signal_with_no_policy_locks_down` (`test_hsm_engine.c`); `hsm-*` no-set case of `make integration-test-cortex-m`; the board's image refuses the test vectors' set and a report then locks down, `test_the_boards_image_refuses_the_test_vectors_set`, `test_the_boards_image_idles_on_silence_and_a_report_locks_down_sending_nothing` (`test_imx95_hsm_image`) |
| 18 | Keys are wiped only when a deterministic signal corroborates the model's verdict; never on heartbeat loss | **Met** (host, QEMU) | `src/core/hsm_engine.c` | `test_r3_a_wipe_needs_a_compromised_verdict_inside_w`, `test_row_heartbeat_loss_locks_down_and_never_wipes` (`test_hsm_engine.c`); on the board's image, `test_a_reported_s4_with_a_verdict_sends_no_key_delete`, `test_silence_sends_the_lockdown_frames_in_order` (`test_imx95_hsm_image_ids`) |
| 19 | The channel to the A55 is the wire protocol's `0x76`–`0x7A`, also run in tfwsim-atecc608a (`make sdk-test`) | **Met**; the record read `0x7C` extends it (slice 11b-1) | `src/core/hsm_cmd.c`, `tools/tfwsim/hsm_port.c`, `sdk/go/hsm.go` | `test/unit/test_hsm_cmd.c`; `sdk/go/hsm_test.go`, `sdk/go/hsm_record_tfwsim_test.go`, `sdk/go/cmd/tfwctl/e2e_hsm_test.go` |
| 20 | Seam to go-xkms: the keys locked or wiped are go-xkms's, and its SPEC names the seam | **Met on this side**: go-xkms's rows `ele-cross-domain-lock` (go-xkms#1802) and `hsm-self-defence` (go-xkms#2655) name it, and the remainder is tracked there: the M7's signed request, and go-xkms's question at its start before it opens the key store (#50 plan question 5, slice 11). Whether the M7 may delete the keys itself waits on the i.MX 95 Security Reference Manual (architecture Q4). The seam's text on this side is architecture.md §6 | — (docs: `docs/hsm-self-defence/architecture.md` §6) | — |
| 21 | Seam to go-trusted-platform: policies and scripts arrive through its control plane (`hsm-device-lifecycle`); A6 is read back after recovery | **Partial.** The record and its read are met over a RAM store; the durable store is open (ADR `adr-a6-durable-store.md`, PROPOSED, option (c)) | `src/core/hsm_record.c`, `src/core/hsm_store.h`, `src/core/hsm_store_ram.c` | `test/unit/test_hsm_record.c`, `test/unit/test_hsm_record_fail.c`; `TestSimHSMRecordKeepsAReportedSignalAndItsActionsAndNoWipe` (`sdk/go/hsm_record_tfwsim_test.go`) |
| 22 | The A55 detector, the NPU model, the IMA log and the System Manager are outside; the model work starts only after the HSM node runs | **Met** by omission: no code of ours for them | — | — |
| 23 | Before a response acts, the A55 is sent the tamper-event record; it causes quarantine only, and only the signed request locks go-xkms's store or deletes a key | **Partial: host.** The record, its place in each response and the resend while lockdown is latched (slice 1 of [plan 50](../plans/50.md)). Open: the board's channel (slice 5), until which the i.MX 95 port refuses the record, and the signed request (slice 7) | `src/core/hsm_notice.c`, `src/core/crc32.c`, `src/core/hsm_engine.c`, `src/core/hsm_port.h` | `test_the_record_is_the_contracts_vector`, `test_the_sequence_starts_at_one_and_rises` (`test/unit/test_hsm_notice.c`); `test_a_lockdown_sends_the_notice_before_its_first_action`, `test_a_stop_is_announced_before_the_a55_goes_off`, `test_a_response_that_only_records_sends_no_notice`, `test_a_wipe_sends_no_zeroisation_code`, `test_a_refused_notice_changes_no_action` (`test_hsm_engine.c`); `test_a_heartbeat_while_latched_sends_the_notice_again` (`test_hsm_cmd.c`); `test_the_boards_notice_is_unsupported_without_a_channel` (`test_imx95_hsm_port.c`) |

### What the row lacks

By part, with the slice ("Slices" below) that carries it:

| Part | Lacks | Slice |
|---|---|---|
| H1, the M7 application | The tenant key, all zero in `board_profile.h` until go-trusted-platform names it, so every policy load is refused; the engine in the default image. `boards/frdm-imx95-m7/profile.mk` has `HSM ?= 0`, and CI builds `HSM=1` (the `soft:HSM=1` row), which links the engine, `hsm_cmd.c` and the loop with micro-ecc as the verifier (O2) | 5 |
| A2 | The A55's logical-machine and power-domain ids, and the M7's agent's right to switch them (imx95 Q21; architecture Q7) | 5 |
| A1 | Which reset or power domain holds the Ethernet PHYs (architecture Q10) | 5 |
| A5 | SCMI System power management's SYSTEM_POWER_STATE_SET, in `scmi.c` (slice 6, done) | 6 |
| A2 by logical machine | The System Manager's logical-machine stop, imx-sm's LMM_SHUTDOWN, in `scmi.c` (slice 7, done) | 7 |
| A3 | A lock call: the client has KEY_STORE_CLOSE, which ends our own handle, not go-xkms's session (architecture Q4). Until it is answered, A3 is A2 (O5), and slice 8 adds no call | 8 |
| A4 | The key-group delete and the whole-store wipe (architecture Q5). Key deletion and the strict operation that commits it are in `ele_mu.c` (slice 8, done) | 8 |
| S3 | The attestation message's id and layout and the expected values, zero in `board_profile.h` (ADR Q9) | 9 |
| S1, S2, S5 | Their ids, pad and interrupt vectors; the intake code is on main, `hsm_intake.c` (architecture Q1, Q2, Q6, Q11) | 10 |
| A6, the report | A store that survives reset (architecture Q12) and a read path (architecture.md §3, "The report") | 11a, 11b-1 (the read, done), 11b-2 (the engine's call sites, done), 11b-3 (the durable store) |
| H2 | The M7 started only by the ROM and the System Manager, closed to the A55 (architecture.md §8, O1) | trusted-imx95 |

### Remaining slices

Numbered here; the slice each continues ("Slices" below) is named.

1. **The engine in the i.MX 95 object list** (slice 5, O2). Done
   in #50 slice 2 on the recommended answers to plan questions 1 and 2
   (micro-ecc on the M7; the tenant key zero): `tfw_hsm_port_key`, the class
   ids, `HSM ?= 0` and the `soft:HSM=1` build row. Both answers are confirmed.
2. **The SCMI ids for A1, A2, A5** (slice 5). Files:
   `boards/frdm-imx95-m7/board_profile.h` (`TFW_IMX95_HSM_PHY_RESET`,
   `TFW_IMX95_HSM_PHY_POWER`, `TFW_IMX95_HSM_A55_LM`,
   `TFW_IMX95_HSM_A55_POWER`, `TFW_IMX95_HSM_SHUTDOWN`).
   Test: `test/unit/test_imx95_hsm_port.c` with the ids set. Needs **another
   project** (trusted-imx95's System Manager configuration; imx95 Q21,
   architecture Q7, Q10) and then the **board**.
3. **A4's key-group delete and whole-store wipe** (slice 8). A3 is done in
   #50 slice 3: the A55 powered off, as plan question 4 confirms. Files:
   `src/hal/cortex-m/imx95/ele_mu.c`, `hsm_port.c`. Test:
   `test/unit/test_imx95_ele_mu.c`, `test_imx95_hsm_port.c`. Needs
   go-xkms's `ele-cross-domain-lock` (#50 slice 11) and NXP documentation
   (RM00284 §3.2.6.7, §3.22.5.3; the i.MX 95 Security Reference Manual for
   architecture Q4).
4. **S3's ids, layouts and report signature** (slice 9). Files:
   `boards/frdm-imx95-m7/board_profile.h`, `src/hal/cortex-m/imx95/ele_mu.c`.
   Test: `test/unit/test_imx95_ele_mu.c`, `test_imx95_hsm_port.c`. Needs NXP
   documentation (ADR Q9, architecture Q17) and imx95 Q3 (a), the M7's
   messaging unit: **owner decision / another project**.
5. **S1, S2, S5 on silicon** (slice 10). Files:
   `src/hal/cortex-m/imx95/hsm_intake.c`, `boards/frdm-imx95-m7/`
   (S1's ids, S5's pad and vector, S2's event code). Test:
   `test/unit/test_imx95_hsm_intake.c`, then the board. Needs the **board**
   (schematic, IMX95SRM) and the System Manager's NOTIFY subscription
   (**trusted-imx95**).
6. **The A6 durable store** (slice 11b-3). Files: a new store behind
   `src/core/hsm_store.h`; `docs/hsm-self-defence/adr-a6-durable-store.md`
   moved from PROPOSED. Test: a store test against its model beside
   `test/unit/test_hsm_record.c`. Needs the **owner** to accept the ADR;
   no hardware for the host level.
7. **Bench, level 3** (slice 12). Files: the board page under
   `docs/development/bench/`. Test: end to end with a stand-in A55 detector
   and throwaway keys. Needs the **board**, items 1 to 5 above,
   **trusted-imx95**'s M7 logical machine and question O1 (H2). Leaves this
   row (#50 plan questions 8 and 9): no bench runs on
   the FRDM-IMX95 (production); the row closes at simulator and CI level and
   the bench becomes its own future row.

The go-xkms and go-trusted-platform seams (rows 20, 21) need no slice here
beyond 3 and 6: their SPECs own the other side.

## Slices

Each is one lane and one PR, and adds its host tests to `make ci`, with no
skip guard; "host" means the unit build under the mock HAL and the register
model `test/model/imx95_model.c`. **Gates:** every slice waits on #7, the AVR
end-to-end gate (`docs/multi-arch/architecture.md`, header), unless the owner
lifts it for this row as for `esp32-p4` and the Cortex-M ADRs. Slices 5 to 10
and 12 also wait on row `imx95` (#49) and trusted-imx95's M7 logical machine.

Slices 1 to 4, 6, 7, 11a, 11b-1 and 11b-2 are done, and the code and tests of
slices 5, 9 and 10, and slice 8 for A4's keys. Slice 3, the loop on QEMU's
`mps2-an505`, is proved on the host by `test_hsm_loop` (the loop's pass: a
rising line raised once, signal order, every pass keeping the heartbeat
deadline) and `test_verify_p256` (the tenant-key verify the image links), and
at level 2 by the `hsm-*` cases of `make integration-test-cortex-m`: no set, a
forged set, a replayed set, a lapsed heartbeat with no message sent, a
reported signal with a compromised verdict (no wipe) and one with no verdict, each read back from the
engine's state and the board's LEDs. QEMU does not model the board's push
buttons, so there the signals arrive by HSM_REPORT and the switch path is the
host test's. Slices 5 to 12 lay the row on row `imx95`'s (#49) code; "Test"
says what each proves without hardware.

| # | Slice | Files | Test | Gate |
|---|---|---|---|---|
| 0 | **This folder.** | `docs/hsm-self-defence/`, `docs/reference/rfc8610.txt` | `make releasability` | — |
| 1 | **The SUIT reader takes a key and an integrated payload.** Done: `tfw_suit_read_integrated` and `tfw_suit_integrated_digest` (`src/core/suit.h`), the level 1 verifier table met | `src/core/suit.c`, `suit.h`; `tools/suit-emit/`; `test/unit/` SUIT tests; literal vectors in `testdata/`; the OTA ADR subset table | Host, level 1 verifier table | #7; `make ci` |
| 2 | **The payload reader and the decision engine.** Done: the level 1 engine table met | `src/core/hsm_payload.c`, `hsm_engine.c`, `hsm.h`, `hsm_port.h` (architecture.md question 16); `test/unit/test_hsm_payload.c`, `test_hsm_engine.c` | Host, level 1 engine table | #7; `make ci` |
| 3 | **The loop on QEMU.** Done: the engine, `hsm_cmd.c` and the loop in the `mps2-an505` image, level 2 met | `src/core/hsm_loop.c`, `hsm_loop_none.c`, `src/hal/cortex-m/mps2/hsm_port.c`, `src/crypto/soft/verify_p256.c`; `test/integration/cortex-m/hsm_sets.c`, `qemu_test.sh`, wirecheck's `hsm.go` | Host unit (`test_hsm_loop`, `test_verify_p256`) and level 2 (`make integration-test-cortex-m`, the `hsm-*` cases) | #7 |
| 4 | **Channel commands.** Done: `0x76`–`0x7A`, the level 1 channel table met | `include/tfw/protocol.h` (ids extend), `src/core/hsm_cmd.c`, `tools/tfwsim/hsm_port.c`, `sdk/go/hsm.go`, literal vectors in `testdata/` and the Go mirror; `docs/wire-protocol/` | Host unit (`test_hsm_cmd`) and `tfwsim` (`sdk/go/cmd/tfwctl/e2e_hsm_test.go`): heartbeat, report, verdict, select, load | #7 |
| 5 | **The i.MX 95 port, A1 and A2.** `src/hal/cortex-m/imx95/hsm_port.c` on `tfw_scmi_power_state_set` and `tfw_scmi_reset`; the ids in `boards/frdm-imx95-m7/board_profile.h`, zero meaning unsupported; the engine in the board's object list. A1 is RESET held asserted on the PHYs' reset domain and then POWER_STATE_SET off on their power domain, each where its id is set. Each action is done only on the System Manager's SUCCESS; a refusal, no answer or a channel error is not done, and an unset placeholder or channel sends nothing and answers unsupported | `src/hal/cortex-m/imx95/` (`hsm_port.c`, `hsm_act.h`), `boards/frdm-imx95-m7/board_profile.h`; `docs/reference/README.md` (Arm SCMI, DEN0056, not redistributable) | Host, against a model of the SCMI transport (`test_imx95_hsm_port`): the SCMI bytes each action puts in the model's shared memory, success, each refusal status, no answer, a channel error; an id left zero returns `TFW_ERR_UNSUPPORTED`. Then the board | Code and tests done: `tfw_imx95_hsm_act`, `test_imx95_hsm_port`. The channel is set in `board_profile.h`; the ids, zero there (the placeholders `TFW_IMX95_HSM_PHY_RESET`, `TFW_IMX95_HSM_PHY_POWER`, `TFW_IMX95_HSM_SHUTDOWN` among them), still wait on imx95 Q21 (`docs/imx95/architecture.md` question 21) and on architecture.md question 7, whether the M7's agent may drive them or shut the system down; the PHYs' domain also on architecture Q10. The engine is in the board's object list only with `HSM=1`, built in CI, with micro-ecc as the verifier (O2). #49; the board |
| 6 | **A5.** SYSTEM_POWER_STATE_SET in `scmi.c`, from DEN0056E's System power management protocol; the port asks it as a forceful shutdown (DEN0056E §4.4.2.5), on the encoder in `scmi.c`, checked, so no placeholder stands for its encoding | `src/hal/cortex-m/imx95/scmi.c`, `hsm_port.c` | Host: its bytes against DEN0056E's table; every status (see "Slice 6's values against DEN0056E" below) | Done: `tfw_scmi_system_power_state_set`, `tfw_scmi_system_power_status` |
| 7 | **A2 by logical machine.** The System Manager's logical-machine stop in `scmi.c` | `src/hal/cortex-m/imx95/scmi.c` | Host: its bytes against the imx-sm documentation | Done: `tfw_scmi_lmm_shutdown`, `tfw_scmi_lmm_status`, from imx-sm `rel_imx_sm_2026q3`; `test_imx95_scmi.c`: `test_the_lmm_identifiers_are_imx_sms`, `test_lmm_shutdown_is_lm_id_flags`, `test_lmm_shutdown_clears_reserved_flags`, `test_lmm_shutdown_of_lm_zero_is_unsupported`, `test_every_lmm_status_maps` |
| 8 | **A3, A4.** Key deletion and the strict operation in `ele_mu.c`, from imx-secure-enclave as #49's pieces were; A4 for keys, each deleted with the strict flag and done only on the enclave's acknowledgement, else R3's lockdown | `src/hal/cortex-m/imx95/` (`ele_mu.c`, `hsm_port.c`), `src/core/hsm_engine.c`, `boards/frdm-imx95-m7/board_profile.h` | Host, against a model of the messaging unit (`test_imx95_ele_mu`, `test_imx95_hsm_port`, `test_hsm_engine`): the model answers (acknowledged), refuses, times out; a wipe the commit refuses is not done. The board, throwaway keys, remains | Done for A4's keys: `tfw_ele_key_delete` with `TFW_ELE_DEL_KEY_STRICT`, `tfw_imx95_hsm_wipe`; `test_imx95_ele_mu.c`: `test_a_good_delete_is_strict_and_acknowledged`, `test_a_refused_delete_is_a_status_error`, `test_a_delete_never_answered_times_out`; `test_imx95_hsm_port.c`: `test_a4_acknowledged_deletes_every_key_strictly_and_closes`, `test_a4_a_refused_delete_is_not_done_and_the_rest_are_tried`, `test_a4_no_answer_to_a_delete_is_a_timeout_not_done`; `test_hsm_engine.c`: `test_r3_an_unacknowledged_wipe_is_not_counted_done`, `test_r3_a_refused_or_silent_wipe_is_not_done_and_locks_down`. A3 is A2, the documented default (O5); question 4 says the M7 likely cannot lock go-xkms's store. On the board A4 answers unsupported until go-xkms defines the seam (architecture Q4, Q5, Q19): `test_the_boards_a4_is_unsupported_until_go_xkms_names_its_store`. Open: the MU (question 3); the key-group delete (question 5), not implemented; the delete's id and layout, zero placeholders in `board_profile.h`. #49 |
| 9 | **S3.** The enclave's device attestation in `ele_mu.c`; the comparison against the policy's expected values in the engine | `src/hal/cortex-m/imx95/` (`ele_mu.c`, `hsm_port.c`), `src/core/hsm_engine.c`, `boards/frdm-imx95-m7/board_profile.h` | Host, against a model of the messaging unit (`test_imx95_ele_mu`, `test_imx95_hsm_port`, `test_hsm_engine`): every field, match and mismatch; a mismatch raises S3. The board remains | Code and tests done: `tfw_ele_dev_attest` on a caller-given `struct tfw_ele_attest_layout`, `tfw_imx95_hsm_attest` (session open, attest under a nonce, close, compare), `test_imx95_ele_mu`, `test_imx95_hsm_port`; the measure falls back to GET_INFO while the id is zero, comparing question 17's fields (LMDA, ROM patch hash, `sha_fw`'s first 256 bits, OEM SRK hash, SRK revocation bits) with the set's expected values, any mismatch raising S3 through `tfw_hsm_port_measure`. The message's id and layout, the report's layout and the S3 keys stay zero placeholders in `board_profile.h` (ADR Q9 (a)), and so do the places in GET_INFO's response of the ROM patch hash, the OEM SRK hash and the revocation bits: RM00284 §3.13 names the fields, no source gives their offsets, and S3 counts an expected value for one as a mismatch. The report's signature is not verified (architecture Q17). The M7's messaging unit and domain wait on imx95 Q3 (a) (architecture question 3). #49 |
| 10 | **S1, S2, S5 on silicon.** Their intake on the i.MX 95 port | `src/hal/cortex-m/imx95/`, `boards/frdm-imx95-m7/` | Host: an injected interrupt or notification raises the engine's signal. Then the board | Code and tests done: `hsm_intake.c`, `tfw_hsm_port_sense`, `test_imx95_hsm_intake`. S1 is the System Manager's SCMI notification (Q2 (b)), taken through `tfw_imx95_hsm_notify_isr`; the channel's notification receiver and the protocol's NOTIFY subscription, and S1's ids, stay open (IMX95SRM). S5 is an M7 GPIO pin interrupt, no fuse (Q1 (a)), the pin the System Manager assigns with the A55's report a hint (Q11 (c)); its pad and interrupt stay open (board schematic), no vector installed. S2 polls hsm_get_event (Q6 (a)), unconfirmed until the bench test; its message and event code stay open (IMX95RM, imx-secure-enclave). #49; architecture questions 1, 2, 6, 11 |
| 11a | **The record behind a store.** A6 as a fixed-size append-only log of signal, decision and action entries, each action with its result, in `src/core/hsm_record.c`; full, it keeps its first entries, refuses the rest and counts them. The store is `src/core/hsm_store.h`, substituted at link time; its one implementation, `hsm_store_ram.c`, survives nothing | `src/core/hsm_record.c`, `hsm_store.h`, `hsm_store_ram.c` | Host: `test_hsm_record`: an empty record, append and read-back, overflow, the dropped count's top | Done. No command id, wire vector or status code (O9); the engine's call sites append since 11b-2, after slices 8 to 10 changed the engine |
| 11b-1 | **The read.** `HSM_RECORD_READ` (`0x7C`), one new command id that extends: `[index:1]` returns `[count:1][dropped:2][at:4][kind:1][what:1][result:1]`, an index at or past the count is `TFW_ERR_RANGE`, any other payload length `TFW_ERR_BAD_ARGC`. `tfw_hsm_cmd_record_read` in `hsm_cmd.c`; `tfw_hsm_record_erase` is reachable from no command | `src/core/hsm_cmd.c` | Host: `test_hsm_cmd`, `test_frame`, tfwsim, literal vectors and the Go mirror | Done. `test_hsm_cmd.c`: `test_an_empty_record_reads_range`, `test_one_entry_reads_back_with_every_field`, `test_the_last_index_reads_and_the_one_past_it_is_range`, `test_a_full_record_reads_with_its_dropped_count`, `test_the_read_leaves_the_engine_and_the_record_alone`, `test_the_record_read_is_one_byte_long_in_the_table`; `test_frame.c`: `test_hsm_channel_frames_match_the_vectors`; the Go SDK's `HSMRecordRead` and `HSMRecordReadAll`, `TestHSMRecordRead*` and, against tfwsim, `TestSimHSMRecordRead*`. O9 answered. 11b-2 wires the engine's call sites into the record |
| 11b-2 | **The engine's call sites.** The engine's calls to `tfw_hsm_record_append` in `hsm_engine.c`: `tfw_hsm_signal` appends a `TFW_HSM_REC_SIGNAL` on entry; `tfw_hsm_verdict` appends a `TFW_HSM_REC_DECISION` with V on receipt, signal or no signal (R4); R3 appends a `TFW_HSM_REC_DECISION` with the V it consults (`corroborated`, nowhere else) on every wipe-enabled rule, before any wipe, so a withheld wipe is explained by a clear or expired V; every `tfw_hsm_port_act` call, in `lockdown`, `run` and R3's wipe, appends a `TFW_HSM_REC_ACTION` with its status. The engine ignores the append's status: a full record changes nothing it does | `src/core/hsm_engine.c` | Host: the engine appends what it saw, decided and did, over the recording mock port | Done. `test_hsm_engine.c`: `test_a6_nothing_is_recorded_without_a_signal`, `test_a6_a_verdict_with_no_signal_is_recorded_and_acts_on_nothing`, `test_a6_r3_a_clear_verdict_records_the_decision_and_wipes_nothing`, `test_a6_r3_an_expired_verdict_records_the_decision_and_wipes_nothing`, `test_a6_r1_lockdown_records_the_signal_then_the_four_actions`, `test_a6_r5_heartbeat_loss_records_s6_then_lockdown`, `test_a6_r2_p_actions_are_recorded_and_the_wipe_is_not`, `test_a6_r3_an_acknowledged_wipe_records_signal_decision_wipe_lockdown`, `test_a6_r3_a_refused_wipe_records_the_ports_status`, `test_a6_a_full_record_does_not_stop_the_engine` |
| 11b-3 | **The durable store.** A store that survives reset, as another file behind `hsm_store.h` | A new store behind `src/core/hsm_store.h` | Host: the store against its model | Open. The durable store is option (c), the monotonic counter in the EdgeLock or ATECC608C, named in the ADR before this slice ships (O4) |
| 12 | **Bench.** End to end on the FRDM-IMX95-PRO, a stand-in detector on the A55, throwaway keys | The board page | None without hardware: this is the board level, level 3, end to end | Leaves this row (#50 plan questions 8 and 9): no bench runs on the FRDM-IMX95 (production); the row closes at simulator and CI level, and the bench becomes its own future row. #49, trusted-imx95 |

Slices 1, 2 and 4 need no board and no Cortex-M port. Nothing in a slice
fuses the board or arms a tamper pin (level 3). The model work, the NPU
model, is not a slice here: the row starts it only after the HSM node runs.

### Slice 6's values against DEN0056E

Each value slice 6 uses, against DEN0056E (version 3.2, issue E). Every value
matches.

| Name | Ours | DEN0056E | Section, page |
| --- | --- | --- | --- |
| Header: message_id, message_type, protocol_id, token; reserved | bits 7:0, 9:8, 17:10, 27:18; 31:28 zero | the same | §4.1.2, Table 3, p. 21 |
| message_type of a command | 0 | 0 | §4.1.2, p. 21 |
| `TFW_SCMI_PROTO_SYSTEM` | 0x12 | 0x12, System power management | §4.1.2, Table 2, p. 20; §4.4.2.5, p. 61 |
| `TFW_SCMI_SYSTEM_POWER_STATE_SET` | 0x3 | message_id 0x3 | §4.4.2.5, p. 61 |
| Parameters | flags, then system_state | flags, then system_state | §4.4.2.5, pp. 61–62 |
| `TFW_SCMI_SYSTEM_GRACEFUL` / `_FORCEFUL` | bit 0 = 1 / 0; bits 31:1 cleared | bit 0: 1 graceful, 0 forceful; 31:1 reserved, zero | §4.4.2.5, p. 61 |
| `TFW_SCMI_SYSTEM_SHUTDOWN` | 0x0 | 0x0 System shutdown | §4.4.2.5, p. 62 |
| `TFW_SCMI_SYSTEM_COLD_RESET` | 0x1 | 0x1 System cold reset | §4.4.2.5, p. 62 |
| `TFW_SCMI_SYSTEM_WARM_RESET` | 0x2 | 0x2 System warm reset | §4.4.2.5, p. 62 |
| `TFW_SCMI_SYSTEM_POWER_UP` | 0x3 | 0x3 System power-up | §4.4.2.5, p. 62 |
| `TFW_SCMI_SYSTEM_SUSPEND` | 0x4 | 0x4 System suspend | §4.4.2.5, p. 62 |
| Reserved and vendor system_state | 5 to 0x7FFFFFFF reserved, 0x80000000 up vendor | the same | §4.4.2.5, p. 62 |
| The command's statuses | INVALID_PARAMETERS, NOT_SUPPORTED, DENIED | the same ("one of, but not limited to") | §4.4.2.5, p. 62 |
| SUCCESS, NOT_SUPPORTED, INVALID_PARAMETERS, DENIED | 0, -1, -2, -3 | 0, -1, -2, -3 | §4.1.4, Table 5, p. 23 |
| NOT_FOUND to IN_USE; -12 to -127 | -4 to -11; unrecognised | -4 to -11; reserved | §4.1.4, Table 5, p. 23 |

The test (`test/unit/test_imx95_scmi.c`) pins each value as a literal.
