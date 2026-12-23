# HSM self-defence

> **Status: NORMATIVE** · Scope: trusted-firmware, the M7 enforcement and the signature check of SPEC row `hsm-self-defence` ([#50](../../../../issues/50)) · Last verified: 2026-12-23
> Conflicts with this document are defects. Fix them here first.

Row status: in progress, in part on main.

The tamper response of the i.MX 95 HSM appliance, enforced by our firmware on
the SoC's Cortex-M7 so that a compromised Linux on the A55 cannot suppress it.
Deterministic tamper signals come in; the M7 acts through NXP's System Manager
and the EdgeLock enclave; a tenant-signed policy decides which action follows
which signal. On main, host-tested (`make host-test`): the SUIT reader for an integrated
payload under the caller's key, the payload reader and the decision engine,
the i.MX 95 port's code and the A6 record and its read. The channel commands
`0x76`–`0x7A` and `0x7C` run on tfwsim (`make sdk-test`). The mps2-an505 QEMU
image links the engine and its loop (`boards/mps2-an505/profile.mk`,
`HSM := 1`), and `make integration-test-cortex-m` runs its tamper-response
cases. The frdm-imx95-m7 image links the engine only in its `soft:HSM=1` CI
build row (`HSM ?= 0`); it is never loaded on the board, and with every id and
the tenant key zero in `board_profile.h` every action answers unsupported and
every policy load is refused. What remains is in [m7-design.md](m7-design.md).
A4 on the board answers unsupported until go-xkms defines the seam, and the
row closes at simulator and CI level: the bench on the FRDM-IMX95 is its own
row.

| Document | What it holds |
|---|---|
| [`architecture.md`](architecture.md) | Every requirement of the row with its component, signal source, action path and state; the signals, the actions, the decision table, the seams and the open questions |
| [`adr-response-policy-format.md`](adr-response-policy-format.md) | **PROPOSED**: the signed policy set and script as SUIT envelopes with an integrated payload, ES256 under the tenant's key, the floor, the payload CDDL, the check in order, and the owner's questions |
| [`m7-design.md`](m7-design.md) | **PROPOSED**: the design laid on what row `imx95` (#49) put on main: what the row lacks, the standard for each part, who executes each response, the report, the seams, slices 3 and 5–12, and the owner's questions |
| [`adr-a6-durable-store.md`](adr-a6-durable-store.md) | **PROPOSED**: the A6 record's durable store, option (c), the ATECC608C counter, and its open questions |
| [`engineering.md`](engineering.md) | The invariants, the error mapping, and the test plan: host tests of the verifier and the engine, the QEMU loop, then the board; the slices |

This repository owns the M7 enforcement and the signature check. The keys are
go-xkms's, the policies arrive through go-trusted-platform's control plane, the
platform image and System Manager configuration are trusted-imx95's, and the
A55 detector, the NPU model and the IMA log are outside the project.

Related: rows `imx95` ([`../multi-arch/imx95-design.md`](../multi-arch/imx95-design.md))
and `cortex-m` ([`../cortex-m/`](../cortex-m/README.md)).
