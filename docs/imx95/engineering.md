# i.MX 95 Cortex-M7 board: the engineering of row `imx95`

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

Design status: PROPOSED. Issue: #49. SPEC row: `imx95` (in progress).

The design of row `imx95` is [`architecture.md`](architecture.md), its
sections 1, 2, 4 to 6 and 8; this page holds sections 3, 7, 9 and 10. Here
"question n" is open question n of `architecture.md` (its section 8), and
"ref ADR", "trust ADR", "OTA ADR", "(d12)" and "TO CONFIRM" are defined in its
"Sources and how they are cited" section. SPEC rows change at merge.

## 3. The HAL, function by function

"Core" is `src/hal/cortex-m/` (#161); "SoC" is `src/hal/cortex-m/imx95/`.
The table extends ref ADR decision 4 with the functions `include/tfw/hal.h`
has gained since (`tfw_hal_flash_read`, the watchdog).

| `hal.h` function | Where | On `frdm-imx95-m7` | Rests on |
|---|---|---|---|
| `tfw_hal_init` | core + SoC | SysTick; WDOG5 configured, not enabled; LPUART7, whose clock and pads are asked of the System Manager over SCMI first (`console_pins.c`) | ref ADR d4; question 15 |
| `tfw_hal_reset_cause` | core + SoC | the reset marker in RAM (`hal_sys.c`, `tfw_cm_soc_reset_cause` in `hal_soc.c`): no M7 reset-status register is read, so a reset the marker does not record reads `UNKNOWN` | question 15 |
| `tfw_hal_reset` | core | `tfw_cm_system_reset`, the core's system reset request; what it resets is System Manager policy | ref ADR d4 |
| `tfw_hal_irq_enable` | core | `cpsie i` | ref ADR d4 |
| `tfw_hal_millis` | core | SysTick at 1 kHz | ref ADR d4 |
| `tfw_hal_delay_us` | core | busy-poll of SysTick `VAL`, for bus bit-banging only | ref ADR d4 |
| `tfw_hal_uart_init`, `_rx`, `_tx_try`, `_tx_idle` | SoC | LPUART7 (`hal_uart.c`) on pads GPIO_IO36 (TX) and GPIO_IO37 (RX) at ALT2, the board's port 2 (`TFW_IMX95_CONSOLE_*` in `board_profile.h`) | UM12527 §2.19; question 13 |
| `tfw_hal_gpio_mode`, `_write`, `_read` | SoC | RGPIO; pin mux from the System Manager | ref ADR d4 |
| `tfw_hal_adc_init`, `_set_ref`, `_read` | SoC | the 12-bit SAR ADC (`sar_adc.h`), polled, in the `soft:ADC=1` row only: calibrated once at init, one-shot normal conversion per read, reference VCC only; base `TFW_IMX95_ADC_BASE` zero (unsupported) until a pinned source gives it. Built and host-tested on a register model, not run | Linux `imx93_adc.c`; questions 13 and 17 |
| `tfw_hal_pwm_write`, `_stop` | SoC | a TPM channel, edge-aligned (`hal_pwm.c`, `tpm.h`); `soft:PWM=1` row only; built and host-tested on a register model, not run; base zero until question 17 (section 9.5) | Linux v6.12 `pwm-imx-tpm.c`, `imx95.dtsi`; question 17 |
| `tfw_hal_tone_start`, `_stop` | `hal_tone.c`, `gpt.h` | built (soft:TONE=1 row), host-tested, not run: GPT output compare 1 in restart mode, its interrupt toggling the pin through `tfw_hal_gpio_write`; base zero (unsupported), 24 MHz clock and vector `tfw_cm_irq0` TO CONFIRM, question 17 | Linux `drivers/clocksource/timer-imx-gpt.c` |
| `tfw_hal_pulse_in`, `tfw_hal_pulse_capture` | core | `hal_pulse.c`, timed on SysTick at the processor clock (`TFW_FEATURE_PULSE 1`) | — |
| `tfw_hal_eeprom_read`, `_write` | core | the generic `hal_eeprom.c`; `TFW_FEATURE_EEPROM 0`, `TFW_EEPROM_SIZE 0` | ref ADR d4 |
| `tfw_hal_nvm_read` | core | `hal_nvm.c`: the platform block, the last 4 KiB of the ITCM (`TFW_CM_PLATFORM_BASE`), which survives a reset, not a power cycle | ref ADR Q7; question 6 |
| `tfw_hal_flash_read` | core | `hal_nvm.c`: a copy from the running image in TCM (the trailer and SUIT reader read the image through it) | [`architecture.md`](architecture.md), section 2.3 |
| `tfw_hal_handoff_block` | core | `hal_handoff.c`: the `.handoff` section; no tfw-boot fills it | ref ADR d4 |
| `tfw_hal_i2c_init`, `_xfer` | SoC | one LPI2C instance as a polled master (`hal_bus.c`, registers in `lpi2c.h`), built only with `I2C=1` (`profile.mk`, the `soft:I2C=1` row); tested on the host against a register model (section 9.5); while `TFW_IMX95_LPI2C_BASE` is zero every call answers `TFW_ERR_UNSUPPORTED` and touches no register; not yet run on a board | ref ADR d4; questions 13, 17 |
| `tfw_hal_spi_init`, `_xfer` | SoC | not on this board: `TFW_ERR_UNSUPPORTED` (`hal_bus.c`) | ref ADR d4 |
| `tfw_hal_ow_reset`, `_write`, `_read` | SoC | not on this board: `TFW_ERR_UNSUPPORTED` (`hal_bus.c`) | — |
| `tfw_hal_free_ram` | core | the stack pointer less `__heap_start`, the end of `.noinit` | ref ADR d4 |
| `tfw_hal_watchdog_arm`, `_pet` | core + SoC | WDOG5, a WDOG32, 8 s timeout (`hal_soc.c`); the System Manager configuration gives it to the M7 | IMX95CEC Figure 3; question 17 |

**The Ethernet path** (`include/tfw/eth.h`: `tfw_eth_start`, `_send`,
`_close`) is not a HAL function; today it is the W5x00 driver. On this board
it is one of the two RGMII Gigabit ports (YT8521SH-CA PHYs U54 and U56 to J13
and J14) or the 10 GbE SlimSAS J12, and every PHY shares ENET2's MDIO/MDC
(UM12527 §2.18). Which controller the M7 may own, and whose driver, are
questions 14 and 15. Until then the M7 speaks the protocol over its LPUART only.

**The boot HAL** (`boot/boot_hal.h`) is not built for this board: `mk/boot.mk`
`BOOT_SUPPORTED` has no `frdm-imx95-m7` row. The application still links the
`boot/` sources the core shares (`boot_image.c`, `boot_handoff.c`,
`boot_platform.c` and others, `mk/firmware.mk`). The QEMU board `mps2-an505` (#161) keeps tfw-boot for the core.

## 7. Slices

Each is one PR. **Gates:** every slice waits on #7, the AVR end-to-end gate, as
the #50 design's slices do, unless it is lifted for this row; the hardware order is SE052F, then the
i.MX 95 M7, then the STM32H5. Slices 5 to 11 of this row are not held.

| # | Slice | Files | Test | Gate |
|---|---|---|---|---|
| 1 | **Board profile and image layout.** | `boards/frdm-imx95-m7/board_profile.h`, its linker script, the board id `0x41` (extend-only), `docs/boards/frdm-imx95-m7.md` | The cross build links for the M7 in CI; `make ci` | #161 merged; questions 1, 2, 18 |
| 2 | **SCMI client.** | `src/hal/cortex-m/imx95/` (base, clock, pin, reset, logical machine); the mock; SCMI's title and URL in `docs/reference/` | Host unit against recorded SCMI messages | slice 1; question 15 |
| 3 | **Console, GPIO, time, watchdog.** | `src/hal/cortex-m/imx95/` LPUART, RGPIO, watchdog | Host unit on a register model; then the protocol over the M7's J22 channel on the bench host | slice 2; questions 13, 17; trusted-imx95's M7 logical machine |
| 4 | **Tier value 5.** | `include/tfw/types.h`, `testdata/vectors.h`, the Go mirror | The literal vector; an older host reads 5 as unrecognised | none beyond #7 |
| 5 | **The enclave provider.** | `src/crypto/ele/`; its messaging-unit transport | Host unit against a model of the messaging unit; the board with throwaway keys only | slices 3, 4; questions 3, 4, 6, 16 |
| 6 | **Our OTA gate on the M7.** | the receive path calling `boot/boot_image.c` and `src/core/suit.c` | Host unit: a good image passes; another board's, a lower version, a bad SUIT and a bad authorization are refused | slice 5; questions 8–12 |
| 7 | **Ethernet.** | the M7's controller behind `include/tfw/eth.h` | Host unit; then the CLI end to end over TCP on the bench host | slice 3; question 14 |
| 8 | **Bench.** | the board page | End to end on the bench host's FRDM-IMX95-PRO; factory state recorded first; any fuse write an owner decision | slices 3–6; trusted-imx95's container |

Slices 1, 2 and 4 need no board.

## 9. The board as built (frdm-imx95-m7)

The i.MX 95's Cortex-M7 is a board of the `cortex-m` port, whose reference
board is the QEMU board `mps2-an505`. `boards/frdm-imx95-m7/` takes the next Cortex-M id,
`0x41`, confirmed (question 20;
`../boards/board-id-registry.md`). The board
is in NXP UM12527, "FRDM-IMX95-PRO Board User Manual", Rev. 1.0. Its SoC is in
NXP IMX95RM, the "i.MX 95 Applications Processor Reference Manual", which this
project holds outside this repository. Except where a citation says otherwise, every address here is still to be confirmed against
IMX95RM (`boards/frdm-imx95-m7/profile.mk`). The A55 addresses are those in
Linux's `drivers/remoteproc/imx_rproc.c`.

### 9.1 Memory map

| Region | M7 base | A55 base | Size | Holds |
|---|---|---|---|---|
| ITCM | `0x00000000` | `0x203C0000` | 192 KiB | the application, from the ITCM's base, where the System Manager starts the container's M7 image (AHAB alone, #1440 slice 8: no tfw-boot region) |
| ITCM top | `0x0003F000` | `0x203FF000` | 4 KiB | the platform block |
| DTCM | `0x20000000` | `0x20400000` | 256 KiB | `.data`, `.bss`, the stack, the reset marker, the handoff block |

The image is linked at the M7's addresses. Two loaders can write it into the
TCM from the A55 side: the boot container (AHAB) or Linux's remoteproc.
`mk/arch/cortex-m/imx95.ld` takes `image.ld`'s layout as it is. TCM is RAM,
so nothing survives a power cycle.

### 9.2 The remoteproc resource table

For remoteproc, the application carries a resource table in the format of the
kernel's *Remote Processor Framework*, "Binary Firmware Structure"
([`../reference/README.md`](../reference/README.md)). The kernel's ELF loader
finds the table by its section name, `.resource_table`, accepts version 1 only,
and copies the table back to the section's address after loading.

- `src/hal/cortex-m/imx95/rsc_table.c` holds the 16-byte header: `ver` 1,
  `num` 0, both reserved words zero.
- The table has no entry. The image runs from the TCM, which the i.MX driver
  maps itself, so it needs no carveout or devmem. It writes no log, so it has
  no trace buffer. It speaks no rpmsg, so it has no vdev.
- `image.ld` places the section after `.ARM.exidx`, in the code region and
  before `.data`'s initial values, and drops the empty section on the other SoCs.
  Placed from `imx95.ld`, after the shared script's last section, GNU ld would
  warn "dot moved backwards" on every link.
- `imx95.ld` asserts the table's length and alignment.
- `test/unit/test_imx95_rsc_table.c` checks the bytes against literals written
  out from the format.

The table does not settle who starts the M7; the ref ADR says Linux never does
([`architecture.md`](architecture.md), question 19).

### 9.3 The SoC directory

`src/hal/cortex-m/imx95/` also holds the I2C, PWM, ADC, tone, SCMI MU and
ELE MU drivers described below. Its core drives three blocks:

- LPUART7, on interrupt 68, as the byte link;
- the RGPIO banks GPIO1 to GPIO5;
- WDOG5, as the watchdog.

It writes no pin mux, clock or power register: NXP's System Manager on the M33
owns those. The console's clock, then its pads, GPIO_IO36/37 at ALT2, are
asked of it over SCMI (`console_pins.c`) before the LPUART reset. If either is
refused the console stays off.
The divisor search and the bank table are `soc_calc.c`, which has no register
access, so `test/unit/test_imx95_soc_calc.c` tests on the host the same file
the image links. The vector table carries 80 external interrupts for LPUART7,
so the code region needs a 512-byte alignment, and `imx95.ld` asserts it.

### 9.4 SoC facts

The SoC facts the code states. `docs/reference/` pins neither UM12527 nor
IMX95RM. It pins RM00284, the EdgeLock Enclave's API reference, which does
not describe these blocks. So no pinned document confirms them. Each stays marked
"TO CONFIRM" in the file that states it.

| Fact | Where | Value | Result |
|---|---|---|---|
| The M7's UART | `board_profile.h`, `soc_regs.h` | LPUART7 at `0x42690000`, interrupt 68, on GPIO_IO36/37 at ALT2 | as the two files and #474 give it; not shown on the board: our image has not run there ([what is not met yet](../development/bench/frdm-imx95.md#what-is-not-met-yet)) |
| The watchdog | `soc_regs.h`, `hal_soc.c` | WDOG5 at `0x424B0000`, WDOG32 on the 32 kHz LPO | unverifiable (question 17) |
| The start address | `profile.mk` (`APP_BASE`) | ITCM at M7 `0x00000000`, the application at the ITCM's base; A55 `0x203C0000` is Linux's alias (section 9.1) | unverifiable. SPSDK loads `cortex_m7_app` at `0x303C0000` (d12); whether that is the other alias of the same TCM is open |
| The clock | `board_profile.h` | the M7 at 800 MHz, the LPUART root at 24 MHz | unverifiable. 800 MHz agrees with IMX95CEC Table 1 as [`architecture.md`](architecture.md) section 2.1 cites it, a datasheet `docs/reference/` does not hold |
| The pins | `board.c`, `soc_calc.c` | GPIO2_IO00 and GPIO2_IO01; GPIO1 to GPIO5 at `0x47400000`, `0x43810000`, `0x43820000`, `0x43840000`, `0x43850000` | unverifiable |

#### 9.4.1 The board read

A read-only pass on a bench FRDM-IMX95-PRO running NXP's stock image
([the bench record](../development/bench/frdm-imx95.md)): Linux's live device
tree and `/proc/iomem` (the A55's view of the address map), the System
Manager's monitor and U-Boot's `ele_info`. It shows where a block sits in the
SoC's map, not which blocks the System Manager gives the M7.

| Fact | Board read | Result |
|---|---|---|
| LPUART7 at `0x42690000` | `serial@42690000`, GIC SPI `0x44`, as `soc_regs.h` cites it (#474) | base and NVIC line 68 are the values in `soc_regs.h`; our image has not shown output on LPUART7 |
| WDOG5 at `0x424B0000` | no node there (the only watchdog node is `0x42490000`) | TO CONFIRM |
| GPIO1 to GPIO5 | `gpio@47400000` (disabled for Linux), `gpio@43810000`, `gpio@43820000`, `gpio@43840000`, `gpio@43850000` | bases confirmed |
| The six TPM bases (`tpm.h`) | `pwm@44310000`, `44320000`, `424e0000`, `424f0000`, `42500000`, `42510000` | bases confirmed |
| SAR ADC | `adc@44530000`, `nxp,imx93-adc`, owned by Linux in the stock image | base seen; the M7's instance stays open |
| The M7 | `imx95-cm7`: SCMI CPU id 1 (`m7p`), logical machine 1; RPMsg on the MU at `0x42430000`; vrings from `0x88000000`, resource table at `0x88220000` | recorded; the M7's own MU bases (SCMI, ELE) are not in the A55's tree; `board_profile.h` sets the SCMI base `TFW_IMX95_SCMI_MU_BASE` (`0x44610000`), and only the ELE base stays zero. Logical machine 1 is the M7's own number, as the A55's tree gives it. `TFW_IMX95_SCMI_LM` (2) is another fact: the logical machine trusted-imx95's file lets the M7's agent act on (section 9.6); that file does not say which machine 2 is |
| The clocks, the ITCM alias, the pins' pads | not visible from Linux | TO CONFIRM |
| ELE lifecycle | `0x0010`, OEM Open; OEM and PQC SRK hashes zero; ELE firmware 2.0.6 | recorded |

SCMI to the System Manager, as the SM reports it to Linux: SCMI v2.1 over
the mailbox transport, vendor `NXP:IMX`, firmware 0x380, messages up to
104 bytes; NXP protocols 0x80 LMM 1.1 (3 logical machines), 0x81 BBM 1.0,
0x82 CPU 1.0, 0x84 MISC 1.1; SM build 896. This is the A55's channel; the
M7's own (section 9.6) has not run on the board.

### 9.5 What the board does not do yet

`firmware-matrix` builds it, but nothing runs it, because QEMU has no i.MX 95.
Its UART, pins and watchdog run on the host against a register model
(`test/model/imx95_model.c`, through `test/unit/test_imx95_hal.c`): the model
pins the register layouts soc_regs.h states, so it proves the code agrees with
them, not that they are the silicon's (section 9.4).
Its SAR ADC, in the `soft:ADC=1` row, runs the same way against the register
model in `test/unit/test_imx95_adc.c`; its register layout is NXP's i.MX 95
device header `PERI_ADC.h`, cross-checked against Linux
`drivers/iio/adc/imx93_adc.c` at v6.12, both pinned in
[`../reference/README.md`](../reference/README.md) (the layout is not yet checked against IMX95RM, so the
header is the authority). The base is zero (unsupported) until a pinned source
gives the M7's instance, so the firmware's analog read answers unsupported on
the board.

I2C is optional: `I2C=1` (`profile.mk`, built by the `soft:I2C=1` row) links
the LPI2C master in `src/hal/cortex-m/imx95/hal_bus.c`. It is built and
host-tested, never run on a board.

- `test/unit/test_imx95_lpi2c.c` drives it against a register model of one
  LPI2C instance: the command and receive FIFOs and the NDF, ALF, FEF, SDF
  and EPF flags. The model's offsets and bits are written out from Linux's
  `i2c-imx-lpi2c.c`, TO CONFIRM against IMX95RM.
- The cases: writes, reads and a write then read on a repeated START; an
  address NACK and a data NACK, early, on the last byte and seen only with
  the STOP (`TFW_ERR_NACK`); lost arbitration on a data byte and at the STOP
  (`TFW_ERR_BUSY`, no STOP of ours queued after ALF); a bus that never moves
  (`TFW_ERR_TIMEOUT`); and the clock divisor at 24 and 16 MHz.
- The instance is open (questions 13 and 17), so `TFW_IMX95_LPI2C_BASE` is
  zero in `board_profile.h`. At that base `tfw_hal_i2c_init` and
  `tfw_hal_i2c_xfer` answer `TFW_ERR_UNSUPPORTED` and touch no register; the
  test checks that refusal.

PWM (#22) is built and host-tested, not run: `src/hal/cortex-m/imx95/hal_pwm.c`
drives edge-aligned PWM at 1 kHz on a TPM channel (`tpm.h`: the layout from
Linux v6.12 `drivers/pwm/pwm-imx-tpm.c`, the six instances' bases from Linux
v6.12 `imx95.dtsi`, `docs/reference/`), polled, with no pin mux and no clock
set (the System Manager's). Only the `soft:PWM=1` row builds it, with
GPIO2_IO02 and GPIO2_IO03 (PROVISIONAL) on channels 0 and 1: pins 2 and 3, or
4 and 5 in the `soft:ADC=1` row, after the ADC inputs' pins 2 and 3. Its tests
(`test/unit/test_imx95_tpm.c`) run against a TPM model of the test file's
own. Which TPM is the M7's is question 17, so `TFW_IMX95_TPM_BASE` is zero and
every PWM call answers `TFW_ERR_UNSUPPORTED`, touching no register; the TPM's
24 MHz root (`TFW_IMX95_TPM_CLK_HZ`), the pins' pads on UM12527's expansion
header and the TPM's STATUS and CONF offsets are TO CONFIRM. Even with the TPM
known, PWM stays unsupported until a stopped channel can hand its pad back to
RGPIO: `src/caps/pwm.c`'s duty 0 promises that a later `DIGITAL_WRITE` drives
the pin, and the pad's mux is the System Manager's. The M7 asks it for the
console's pads alone (section 9.6): the PWM pad's handoff is not built, and
`hal_pwm.c` stops the build if `TFW_IMX95_PWM_PAD_HANDOFF` is set. Until then `TFW_IMX95_PWM_PAD_HANDOFF` is
0, no pin offers a channel and `hal_pwm.c` refuses every call;
`test_imx95_tpm_base` checks that `PWM_WRITE(128)`, `PWM_WRITE(0)` then
`DIGITAL_WRITE` leave the pad on RGPIO at a stand-in TPM base.

Tone (#22) is built and host-tested, not run: `src/hal/cortex-m/imx95/hal_tone.c`
runs a GPT's output compare 1 in restart mode, and its interrupt toggles the
tone pin, GPIO2_IO01 (pin 1), through `tfw_hal_gpio_write`. One tone at a time;
a new start retunes, restarting the counter from zero (`ENMOD` set before
`EN`), so the new compare is not missed when the old count is past it; zero
hertz or a stop drives the pin low. Only the
`soft:TONE=1` row builds it. The register layout (`gpt.h`) is Linux's
`drivers/clocksource/timer-imx-gpt.c`, TO CONFIRM against IMX95RM. Which GPT
is the M7's, its 24 MHz clock and its interrupt (`tfw_cm_irq0`) are question
17, so `TFW_IMX95_GPT_BASE` is zero and every tone call answers
`TFW_ERR_UNSUPPORTED`. `test/unit/test_imx95_gpt.c` runs twice:
`test_imx95_gpt` at a stand-in base, against the register model for the pin
and NVIC and an array of its own for the GPT; `test_imx95_gpt_nobase` at the
board's zero base, where no register may be touched.

The board has no tfw-boot row. Its EdgeLock enclave tier (`CRYPTO=ele`) is
built, not run. The port has the enclave's message layer (section 9.7) and the
calls over it, all in `ele_mu.h`:

- The enclave provider (`src/crypto/ele/provider.c`) uses the session, the key
  store, key management, key generation, signing, verifying, the public key's
  export and `tfw_ele_get_random`. The board's `ele` row links it, and so does
  the host test `test_ele_crypto_provider`. The MU base is zero, so its init
  answers `TFW_ERR_UNSUPPORTED` and sends nothing.
- `hsm_port.c` and `hsm_intake.c`, linked in the `soft:HSM=1` row, use the
  session, the key store, key management, `tfw_ele_key_delete`,
  `tfw_ele_get_event`, `tfw_ele_dev_attest` and `tfw_ele_get_info`
  ([`../hsm-self-defence/engineering.md`](../hsm-self-defence/engineering.md)).
  With the MU base and the ids at zero, every action answers unsupported.

### 9.6 The SCMI client

The M7 asks NXP's System Manager for clocks, power and resets in Arm DEN0056's
SCMI ([`../reference/README.md`](../reference/README.md)).

- `src/hal/cortex-m/imx95/scmi.c` is pure: it has no register access.
  - It encodes the header: message id, type, protocol id, token.
  - It encodes the Base protocol's PROTOCOL_VERSION and PROTOCOL_ATTRIBUTES,
    the Clock protocol's CLOCK_CONFIG_SET and CLOCK_RATE_GET, the Power domain
    protocol's POWER_STATE_SET, the Reset domain protocol's RESET, the
    System power protocol's SYSTEM_POWER_STATE_SET, the Pin control
    protocol's PINCTRL_SETTINGS_CONFIGURE, and LMM_SHUTDOWN of imx-sm's
    Logical Machine Management protocol.
  - It refuses a reply whose header is not the command's.
  - It returns the status code as the specification numbers it.
  - CLOCK_CONFIG_SET carries `extended_config_val` only from Clock
    protocol version 3.0, so the caller passes the version that
    PROTOCOL_VERSION returned.
  - Its values follow DEN0056E (version 3.2, issue E):
    - the header and protocol ids (§4.1.2, Tables 2 and
      3), PROTOCOL_VERSION and PROTOCOL_ATTRIBUTES (§4.1.3, Table 4), the
      status codes (§4.1.4, Table 5), the Base attributes (§4.2.2.3),
      POWER_STATE_SET and its states (§4.3.2.6, §4.3.1 Table 6), the clock
      commands (§4.6.2.8, §4.6.2.9 Table 16), RESET and its cold state
      (§4.8.2.6, §4.8.1 Tables 20 and 21), and the transport (§5.1.1, §5.1.2
      Tables 25 and 26);
    - CLOCK_CONFIG_SET's third word is `extended_config_val` (§4.6.2.9).
    - The layout before Clock version 3.0 (bit 0 alone, two words) is the
      earlier revisions', whose text is not held, so it is not checked.
- `src/hal/cortex-m/imx95/scmi_mu.c` is the transport: the shared memory area's
  layout with an MU general-purpose interrupt as the doorbell.
  - It polls, reading the channel status at most `TFW_IMX95_SCMI_POLLS`
    (100000) times before and after the send.
  - It rings the doorbell only once the System Manager has taken the earlier
    request.
  - It writes and checks the area's CRC-32 when the channel asks for one, as
    the board's does (`TFW_IMX95_SCMI_CRC`).
  - It never asks for the completion interrupt, and nothing sleeps.
  - It refuses a message, sent or received, that is longer than the area
    or the buffer.
- The channel (MU, doorbell, area) is the caller's data. It has two callers:
  `hsm_port.c`, on `soft:HSM=1`, and
  `console_pins.c`, on the channel `board_profile.h` gives
  (`TFW_IMX95_SCMI_*`, question 21), which:
  - reads the Clock protocol's version with PROTOCOL_VERSION, then enables
    LPUART7's clock with CLOCK_CONFIG_SET in that version's layout;
  - then sets the console's pads with PINCTRL_SETTINGS_CONFIGURE.
- The ids are trusted-imx95's, from `system-manager/m7-scmi.txt`, the SCMI
  permissions of agent 0 (the M7) in the System Manager configuration
  `mx95frdm-pro`: LPUART7's clock 146, logical machine 2, the M7's power
  domain 17. It lists no reset domain, so `board_profile.h` has no reset id.
  Only the clock id is used so far. The M7 asks only for what the file lists.
- `test/unit/test_imx95_scmi.c` pins the bytes as literals.
- `test/unit/test_imx95_scmi_mu.c` runs the channel against the register
  model's MU and shared memory, with a System Manager written in the test.

### 9.7 The enclave's message layer

The first piece of section 7's slice 5: the M7's half of the EdgeLock
Enclave's messaging, and one command. It lives beside the SCMI transport in
`src/hal/cortex-m/imx95/ele_mu.c`, because it is the MU's. The provider in
`src/crypto/ele/` calls it, and so do `hsm_port.c` and `hsm_intake.c`
(section 9.5).

- **What RM00284 confirmed.** Nothing on the wire. RM00284 Rev. 4.5 is the
  library's API: it names no header, status word, command id or MU
  register. §1 names the reference implementation, nxp-imx/imx-secure-enclave;
  §3.13.2.2 the lifecycle field; §3.13.3.1 `hsm_dev_getinfo` and §3.19.3.1
  `hsm_get_info` are the library calls over the message built here.
- **Where the values come from** ([`../reference/README.md`](../reference/README.md)):
  - The header word is version, size in words, command and tag, a byte each
    from bit 0: imx-secure-enclave d7e1180b `sab_msg_def.h` struct
    sab_mu_hdr, and U-Boot ece349ad `ele_api.h` struct ele_msg.
    - The version is 0x06 in both.
    - The tags (command 0x17, response 0xE1) are U-Boot's alone.
  - The status word is the status in bits 7 to 0 (0xD6 success, 0x29
    failure) and the rating in bits 15 to 8.
  - GET_INFO is command 0xDA.
    - The request is four words: the buffer's address, high word first, and
      its length, 256.
    - The response is two words, the header and the status.
    - The enclave writes `struct dev_info` and `struct dev_addn_info` into
      the buffer (`sab_dev_getinfo.h`; U-Boot `ele_api.c` ele_get_info).
  - The MU registers (PAR +0x004, TSR +0x124, RSR +0x12C, TR +0x200, RR
    +0x280) and the word order (word k through register k modulo the count
    PAR gives) are Linux v6.12 `imx-mailbox.c`'s for `fsl,imx95-mu-ele` and
    U-Boot's `ele_mu.c`. They are unconfirmed against IMX95RM.
- **Why GET_INFO.** It is the one command the enclave answers with no key or
  session open: its message carries no session handle, and U-Boot sends it
  before any.
  - The ping (0x01) is also session-free, but no source held gives its
    sizes.
- **What was built.** `tfw_ele_call` sends one request and reads one
  response.
  - It polls each status register at most 100000 times per word, and
    nothing sleeps.
  - It refuses the response with its own result for each of: a wrong
    version, a wrong tag, another command, a wrong size and a status other
    than success.
  - After a header it refuses, it reads and drops the rest of that response,
    as many words as the header says, so that the next call does not take it
    for its own answer.
  - A response that does not come whole within the poll bound is still owed.
    The layer keeps what is owed, and the next call takes the rest and drops
    it before it sends. If the rest does not come within the bound, that call
    is refused with the timeout code and nothing is sent.
    - A request sent only in part refuses every call until `tfw_ele_init`. A
      request of which no word was sent owes nothing.
    - One record serves the image, so a response owed on one MU refuses a
      call on another.
    - `tfw_ele_settle` takes what is owed and sends nothing. The provider
      calls it before it uses its buffers again, since the enclave may write
      them until it has answered.
  - It also refuses an MU with no transmit or receive register and a
    request longer than fourteen words (`TFW_ELE_MSG_WORDS`).
  - `tfw_ele_get_info_parse` reads the identity, lifecycle, firmware hash
    and state bytes out of the buffer.
- **What it does not settle.**
  - Which MU, if any, the M7 has to the enclave (question 3), so the
    channel is the caller's data, as with SCMI.
  - The buffer's address as the enclave sees it, and the M7's cache over
    it.
- `test/unit/test_imx95_ele_mu.c` runs it against the register model's ELE
  MU with an enclave written in the test, every word a literal.

### 9.8 The enclave's session

The second piece of section 7's slice 5: a session opened and closed over
section 9.7's message layer, the step before the key store.

- **What RM00284 holds.** §3.1 is `hsm_open_session` and
  `hsm_close_session`, the library calls over these two messages, with at
  most 8 sessions ([`architecture.md`](architecture.md), section 4's
  table). It gives no ids or sizes.
- **Where the values come from** (imx-secure-enclave d7e1180b):
  - SESSION_OPEN is 0x10 and SESSION_CLOSE 0x11
    (`src/common/include/sab_msg_def.h` lines 26 and 27).
  - The structures are `src/common/sab_msg/include/sab_session.h` lines 11
    to 44. The ELE build defines `PSA_COMPLIANT` (`src/plat/ele/ele.mk` line
    39), which picks their layout:
    - the open request is three words: the header; a reserved byte, the MU's
      interrupt index and a reserved half-word; the priority and the
      operating mode, which `sab_session.c` never sets and so sends as zero;
    - the open response is three words: the header, the status and the
      session handle;
    - the close request is two words, the header and the handle, and its
      response two, the header and the status.
  - The header, tags and status word are section 9.7's.
- **What was built.** `tfw_ele_session_open` returns the handle to its
  caller, which keeps it; the HAL holds no session state.
  `tfw_ele_session_close` sends that handle back.
  - Every other refusal is `tfw_ele_call`'s, and a refused open leaves the
    caller's handle as it was.
  - Handle 0 is this client's "no handle". An open answered with success and
    handle 0 is `TFW_ELE_E_SESSION` (10), and the caller's handle stays as it
    was. Each open of sections 9.9 to 9.13 does the same with its own
    service's result.
  - A close the enclave answers with failure is `TFW_ELE_E_HANDLE` (9), a
    result of its own beside the eight of section 9.7, with the status word
    for its rating.
- **What it does not settle.**
  - The interrupt index the M7's MU would name, which needs that MU
    (question 3).
  - Whether the M7's domain may open a session at all (questions 3 and 4).

### 9.9 The enclave's key store

The third piece of section 7's slice 5: a key store opened and closed in
section 9.8's session, the step before a key the enclave holds.

- **What RM00284 holds.** §3.22 is `hsm_open_key_store_service` and
  `hsm_close_key_store_service`, the library calls over these two messages;
  §3.22.1 says the enclave knows a caller by its domain ID and messaging
  unit, and §3.22.3.5 that a STRICT create completes only once the store is
  in NVM. It gives no ids or sizes.
- **Where the values come from** (imx-secure-enclave d7e1180b):
  - KEY_STORE_OPEN is 0x30 and KEY_STORE_CLOSE 0x31
    (`src/common/include/sab_msg_def.h` lines 42 and 43).
  - The structures are `src/common/sab_msg/include/sab_key_store.h` lines 11
    to 50, in the `PSA_COMPLIANT` layout section 9.8 names:
    - the open request is six words: the header; the session handle; the key
      store id; the nonce (`password` in the structure,
      `authentication_nonce` in `include/common/key_store.h` line 23); a word
      whose third byte is the flags and whose others are reserved; a CRC;
    - the CRC is the XOR of the five words before it: a request longer than
      four words carries one (`sab_msg_def.h` line 146,
      `src/common/sab_msg/sab_process_msg.c` lines 235 to 246,
      `src/plat/ele/ele_utils.c` lines 228 to 250);
    - the open response is three words: the header, the status and the key
      store handle (`src/common/sab_msg/sab_key_store.c` line 57);
    - the close request is two words, the header and that handle, and its
      response two, the header and the status.
  - An unknown handle is rated 0x07 (`include/common/err.h` line 25).
- **The flags chosen.** `include/hsm/internal/hsm_key_store.h` lines 35 to 67
  define LOAD (0x00), CREATE (0x01), SHARED, SET_MAC_LEN, KEY_STORE_STATUS,
  MONOTONIC and STRICT_OPERATION. This client sends CREATE when its caller
  asks to create and LOAD when not, and nothing else:
  - not STRICT, nor MONOTONIC, which needs STRICT: a store reaches NVM
    only through the storage messages the enclave sends its host (0xE0 to
    0xE9, `sab_msg_def.h` lines 148 to 156), which this firmware does not
    serve, and the M7 has no store of its own to give it (question 4). A STRICT create would wait on a write nothing makes. A created store
    lives until reset;
  - not KEY_STORE_STATUS: with it the response's last word is a status, not
    a handle (`sab_key_store.h` lines 33 to 38);
  - not SHARED or SET_MAC_LEN: the first shares a store across domains
    before question 3 has said which domain the M7 is, and the second sets a
    MAC length for a MAC this firmware does not compute.
- **What was built.** `tfw_ele_key_store_open` takes the session handle its
  caller keeps and returns the key store handle to it; the HAL holds no
  state. `tfw_ele_key_store_close` sends that handle back.
  - Session handle 0 is `TFW_ELE_E_SESSION` (10), unsent, as the library
    refuses it (`src/common/hsm_api/hsm_key_store.c` line 54); so is the
    enclave's failure rated 0x07, an open on a session it has closed.
  - Any other failure is `TFW_ELE_E_STATUS` with the status word; a refused
    close is `TFW_ELE_E_HANDLE`, as for the session; every other refusal is
    `tfw_ele_call`'s, and a refused open leaves the caller's handle as it
    was.
- **What it does not settle.**
  - The key store id and nonce the M7 would use, and whether its domain may
    hold a store beside go-xkms's on the A55 (question 3).
  - Where a created store persists across reset, if anywhere (question 4).

### 9.10 The enclave's key management service

The fourth piece of section 7's slice 5: the key management service opened
and closed on section 9.9's key store, the step before a key is generated or
used.

- **What RM00284 holds.** §3.2.6.5 and §3.2.6.6 are
  `hsm_open_key_management_service` and `hsm_close_key_management_service`,
  the library calls over these two messages: a caller opens the service to
  generate, update or delete the store's keys. §3.2.2.6 and §3.2.4.7 give its
  argument a flags bitmap and define no bit. It gives no ids or sizes.
- **Where the values come from** (imx-secure-enclave d7e1180b):
  - KEY_MANAGEMENT_OPEN is 0x40 and KEY_MANAGEMENT_CLOSE 0x41
    (`src/common/include/sab_msg_def.h` lines 47 and 48).
  - The structures are `src/common/sab_msg/include/sab_key_management.h`
    lines 11 to 35:
    - the open request is six words: the header; the key store handle; the
      input and output address extensions; a word whose first byte is the
      flags and whose others are reserved; the CRC word of section 9.9;
    - the open response is three words: the header, the status and the key
      management handle (`src/common/sab_msg/sab_key_management.c` line 48);
    - the close request is two words, the header and that handle, and its
      response two, the header and the status.
- **What is sent as zero.** The library zeroes its message buffer
  (`src/common/sab_msg/sab_process_msg.c` line 174) and
  `sab_key_management.c` lines 26 and 27 set only the handle and the flags.
  The address extensions are therefore always zero, and no flag is defined
  (`include/hsm/internal/hsm_key_management.h` line 20, a bare `uint8_t`) and
  its own tests open with the flags cleared (`test/common/test_asymmetric_crypto.c`
  line 423). This client sends all three as zero.
- **What was built.** `tfw_ele_key_mgmt_open` takes the key store handle its
  caller keeps and returns the key management handle to it; the HAL holds no
  state. `tfw_ele_key_mgmt_close` sends that handle back. The CRC word is the
  same helper as the key store open's (`msg_crc` in `ele_mu.c`).
  - Key store handle 0 is `TFW_ELE_E_KEY_STORE` (11), unsent, as the library
    refuses it (`src/common/hsm_api/hsm_key_management.c` line 28); so is the
    enclave's failure rated 0x07, an open on a store it has closed.
    `TFW_ELE_E_SESSION` names a session, so it does not fit a store.
  - Any other failure is `TFW_ELE_E_STATUS` with the status word; a refused
    close is `TFW_ELE_E_HANDLE`; every other refusal is `tfw_ele_call`'s, and
    a refused open leaves the caller's handle as it was.
- **What it does not settle.**
  - Questions 3 and 4, as for section 9.9.

### 9.11 Generating a NIST P-256 key

The fifth piece of section 7's slice 5: one NIST P-256 key generated inside
section 9.10's key management service, its public half written out.
Section 9.12 signs with it.

- **What RM00284 holds.** `hsm_generate_key`, in section 3.2's key
  management group, is the library call over this message. This page does
  not cite its subsection, so every value below is from the library.
- **Where the values come from** (imx-secure-enclave d7e1180b):
  - KEY_GENERATE is 0x42 (`src/common/include/sab_msg_def.h` line 49).
  - The structures are `src/common/sab_msg/include/sab_key_generate.h`
    lines 13 to 52, in the PSA_COMPLIANT layout:
    - the request is twelve words: the header; the key management handle;
      the key id; the public key size and, above it, the key group; the key
      type and, above it, the size in bits; the lifetime; the usage; the
      permitted algorithm; the key lifecycle; a word holding the flags, a
      reserved byte and the private key size; the public key's address; the
      CRC word of section 9.9;
    - the response is four words: the header, the status, the key id, and the
      public and private key sizes the enclave expected.
  - NIST P-256 is type 0x7112 (`include/hsm/internal/hsm_key.h` line 112) at
    256 bits (line 173). Its public key is 64 bytes, x then y
    (`test/common/test_key_generate.c` line 57).
  - Sign-hash and verify-hash usage are bits 12 and 13 (`hsm_key.h` lines 50
    and 54); ECDSA with SHA-256 is 0x06000609
    (`include/hsm/internal/hsm_common_def.h` line 35). The caller chooses
    both. The tests use them.
- **What is sent as zero.** `src/common/sab_msg/sab_key_generate.c` fills
  every field from the caller's arguments and leaves the CRC to the message
  layer. This client sends the key lifecycle as zero, the current one. It
  sends the flags, the reserved byte and the private key size as zero too:
  no STRICT operation and no plaintext export
  (`include/hsm/internal/hsm_key_generate.h` lines 45 to 48).
- **What a persistent key needs.** The lifetimes are VOLATILE 0x0,
  PERSISTENT 0x1 and PERSISTENT_PERMANENT 0xFF (`hsm_key.h` lines 80 to 82).
  - A persistent key lives in the external NVM, and its group is written there
    at the next STRICT operation (`hsm_key.h` lines 304 and 305). The STRICT
    operation is flag 0x80, "completed only when the key is written in the
    NVM" (`hsm_key_generate.h` line 48).
  - The library's own persistent vectors set that flag
    (`test/common/test_vectors/psa/test_vectors_set0_kgen_persistent_ap.tv`).
    Their lifetime comment reads 0x00000101, not the header's 0x1.
  - The write goes through the storage messages 0xE0 to 0xE9, which this
    firmware does not serve (section 9.9).
  - This client therefore generates volatile keys only. A volatile key lives
    until reset, with its store. Any other lifetime is refused unsent; the
    tests refuse both 0x1 and 0x101.
- **What was built.** `tfw_ele_key_generate` takes the key management handle
  its caller keeps, a `struct tfw_ele_key_gen` (id, type, lifetime, usage,
  algorithm, group, buffer size and address), and returns the key id. The
  enclave writes the public key into the caller's buffer, as GET_INFO's
  buffer is written. The HAL keeps no handle and no key id.
  - Three result codes:
    - `TFW_ELE_E_KEY_MGMT` (12) for handle 0, refused unsent as the library
      refuses it (`src/common/hsm_api/hsm_key_generate.c` line 36), or the
      enclave's failure rated 0x07;
    - `TFW_ELE_E_KEY_TYPE` (13) for a type other than P-256 or a lifetime
      other than volatile, unsent;
    - `TFW_ELE_E_BUFFER` (14) for a buffer under 64 bytes, unsent.
  - Any other failure is `TFW_ELE_E_STATUS` with the status word. Every other
    refusal is `tfw_ele_call`'s. A refused generate leaves the caller's key id
    as it was.
  - The response's expected sizes are not checked; the buffer is checked
    before the send.
- **What it does not settle.**
  - Questions 3 and 4, as for section 9.9. A persistent key waits on
    question 4 and on a host serving the storage messages.

### 9.12 Signing with the P-256 key

The sixth piece of section 7's slice 5: the signature generation service
opened on section 9.9's key store, and one ECDSA signature over a SHA-256
digest with section 9.11's key. It is the first command that uses an enclave
key. The enclave provider (`src/crypto/ele/provider.c`) calls it; the
board's `ele` row links the provider, built and not run.

- **What RM00284 holds.** `hsm_open_signature_generation_service`,
  `hsm_close_signature_generation_service` and `hsm_generate_signature`, in
  section 3.2's signature generation group, are the library calls over these
  messages. This page does not cite their subsections, so every value below
  is from the library.
- **Where the values come from** (imx-secure-enclave d7e1180b):
  - SIGNATURE_GENERATION_OPEN is 0x70, CLOSE 0x71 and SIGNATURE_GENERATE 0x72
    (`src/common/include/sab_msg_def.h` lines 75 to 77).
  - The structures are `src/common/sab_msg/include/sab_sign_gen.h` lines 11 to
    76, in the PSA_COMPLIANT layout:
    - the open request is six words: the header; the key store handle; the
      input and output address extensions; the flags and three reserved
      bytes; the CRC word of section 9.9. Its response is three: the header,
      the status and the signature generation handle;
    - the close request is the header and that handle, its response the
      header and the status;
    - the signature request is fourteen words: the header; the signature
      generation handle; the key id; the input's address; the signature
      buffer's address; the input's size; the buffer's size, the flags and a
      reserved byte; the scheme id; the salt length and the key type; the
      private key size and the key security size; the SM2 public key's and
      identity's addresses; their sizes; the CRC word. Its response is three
      words: the header, the status, and the signature size the enclave
      expected.
  - ECDSA with SHA-256 is scheme 0x06000609
    (`include/hsm/internal/hsm_sign_gen.h` line 108), the value section 9.11's
    key permits. The signature is r then s, 64 bytes for P-256; the Ry byte
    follows only with the compressed-point flag (lines 169 to 173), which this
    client does not set.
  - The library refuses a key store handle of 0 at the open and a service
    handle of 0 at the signature, unsent
    (`src/common/hsm_api/hsm_sign_gen.c` lines 31 and 129).
- **Digest, not message.** Flag bit 0 chooses the input: clear for a digest,
  set for the message (`hsm_sign_gen.h` lines 71 and 76). This client sends
  the 32-byte SHA-256 digest, flags zero:
  - section 9.11's key carries the sign-hash usage, not sign-message;
  - every row of this project signs a SHA-256 digest it computed itself;
  - a digest keeps the request one size, whatever the caller signs.
- **What is sent as zero.** `src/common/sab_msg/sab_sign_gen.c` lines 82 to
  154 fill the signature request from the caller's arguments. The PSA_COMPLIANT
  open leaves its flags zero (lines 23 to 30). This client sends as zero the
  salt length (no RSA-PSS) and the key type, private key size and security
  size, which are read only with the plaintext-key flag (`hsm_sign_gen.h` lines
  186 to 197). It sends the SM2 fields as zero too.
- **What was built.** `tfw_ele_sign_gen_open` takes the key store handle its
  caller keeps and returns the service's handle; `tfw_ele_sign_gen_close`
  sends it back. `tfw_ele_sign_generate` takes that handle and a
  `struct tfw_ele_sign`: the key id, the key's type and size as the caller
  generated it, the scheme, the digest's address, and the signature buffer's
  address and size. The enclave writes r||s into the caller's buffer, as
  section 9.11's public key is written. The HAL keeps no handle and no key
  id. A request is at most `TFW_ELE_MSG_WORDS` (14) words.
  - A key id alone does not say the key's type. The caller passes the type and
    size it generated the key with. A type other than NIST, a size other than
    256 or a scheme other than ECDSA with SHA-256 is `TFW_ELE_E_KEY_TYPE` (13),
    unsent: "a key or scheme this client does not use" (`ele_mu.h`).
  - A buffer under 64 bytes is `TFW_ELE_E_BUFFER` (14), unsent.
  - `TFW_ELE_E_SIGN_GEN` (15) is service handle 0, unsent, or the enclave's
    failure rated 0x07.
  - At the open, store handle 0 or a failure rated 0x07 is
    `TFW_ELE_E_KEY_STORE` (11), as for section 9.10.
  - Any other failure is `TFW_ELE_E_STATUS` with the status word. A refused
    close is `TFW_ELE_E_HANDLE`. Every other refusal is `tfw_ele_call`'s. A
    refused open leaves the caller's handle as it was.
  - The response's expected size is not checked; the buffer is checked before
    the send.
- **What it does not settle.**
  - Questions 3 and 4, as for section 9.9.

### 9.13 Exporting the public key and verifying a signature

The seventh piece of section 7's slice 5: section 9.11's public key exported
from the key store by its id, and the signature verification service opened
on the session, verifying one ECDSA P-256 signature over a SHA-256 digest
against that key. With section 9.12 it closes the loop: a key generated,
used to sign, exported and checked. The enclave provider calls both; the
board's `ele` row links the provider, built and not run.

- **What RM00284 holds.** `hsm_pub_key_recovery`, in the public key recovery
  group, and `hsm_open_signature_verification_service`,
  `hsm_close_signature_verification_service` and `hsm_verify_signature`, in
  section 3.2's signature verification group, are the library calls over
  these messages. This page does not cite their subsections, so every value
  below is from the library.
- **Where the values come from** (imx-secure-enclave d7e1180b):
  - PUB_KEY_RECOVERY is 0x32 (`src/common/include/sab_msg_def.h` line 44).
    "Public Key Recovery is now also known as Public Key Exportation"
    (`include/hsm/internal/hsm_key_recovery.h` lines 16 to 18); this
    client calls it export.
  - Its structures are `src/common/sab_msg/include/sab_key_recovery.h` lines
    13 to 36, in the PSA_COMPLIANT layout. The request is seven words: the
    header; the key store handle; the key id; the output address extension;
    the output address; the output size and two reserved bytes; the CRC word
    of section 9.9. The response is three words: the header, the status, and
    the size written. The key is X||Y, 64 bytes, as the library's own test
    reads it (`test/common/test_key_recovery.c` line 14). The library refuses
    store handle 0, unsent (`src/common/hsm_api/hsm_key_recovery.c` line 31).
  - SIGNATURE_VERIFICATION_OPEN is 0x80, CLOSE 0x81 and SIGNATURE_VERIFY 0x82
    (`sab_msg_def.h` lines 81 to 83). The structures are
    `src/common/sab_msg/include/sab_verify_sign.h` lines 11 to 74:
    - the open request is six words: the header; the session handle; the
      input and output address extensions; the flags and three reserved
      bytes; the CRC word. Its response is three: the header, the status and
      the verification handle;
    - the close request is the header and that handle, its response the
      header and the status;
    - the verify request is fourteen words: the header; the verification
      handle; the key's, the input's and the signature's addresses; the
      input's size; the signature's and the key's sizes; the key security
      size and the key type; the flags and three reserved bytes; the scheme;
      the salt length; the SM2 identity's address; its size; the CRC word.
      Its response is three words: the header, the status, and the
      verification status.
  - The open is on the session, not the key store: the library passes a
    session handle (`src/common/hsm_api/hsm_verify_sign.c` lines 37 to 48),
    and refuses handle 0 at the open and at the verify, unsent (lines 32 and
    134).
  - The verification status is 0x5A3CC3A5 for a signature that holds and
    0x2B4DD4B2 for one that does not (`include/hsm/internal/hsm_verify_sign.h`
    lines 204 and 209). The library reads any word other than the first as
    invalid (`hsm_verify_sign.c` lines 173 to 177).
  - The key travels as plaintext: flags zero is a digest input and a plaintext
    key (`hsm_verify_sign.h` lines 165 and 191; the opaque-key flag is line
    197). Its type is the public one, HSM_PUBKEY_TYPE_ECC_NIST 0x4112
    (`include/hsm/internal/hsm_key.h` line 91), not the key pair's 0x7112
    (line 112), at 256 bits (line 173). The library's own test verifies so,
    with a 64-byte key (`test/common/sign_verify_test.c` lines 108 to 122).
- **What is sent as zero.** `src/common/sab_msg/sab_verify_sign.c` lines 86
  to 156 fill the verify request; the open fills only the session handle
  (lines 16 to 40). This client sends as zero the address extensions, the
  open's flags, the salt length (no RSA-PSS) and the SM2 fields. The export
  sends its address extension as zero (`sab_key_recovery.c` lines 14 to 51).
- **What was built.** `tfw_ele_pub_key_export` takes the key store handle and
  a `struct tfw_ele_key_export`: the key id, the type and size the caller
  generated it with, and the caller's buffer's address and size. The enclave
  writes X||Y there. `tfw_ele_sign_ver_open` takes the session handle and
  returns the service's; `tfw_ele_sign_ver_close` sends it back.
  `tfw_ele_sign_verify` takes that handle and a `struct tfw_ele_verify`: the
  key's type and size, the scheme, and the key's, the digest's and the
  signature's addresses, with the key's and signature's sizes. The HAL keeps
  no handle and no key id, and owns no buffer.
  - The export carries no key type, so the caller says it. A type other than
    NIST or a size other than 256 is `TFW_ELE_E_KEY_TYPE` (13), unsent; so is
    a verify with another scheme. A buffer, key or signature under 64 bytes
    is `TFW_ELE_E_BUFFER` (14), unsent.
  - Two result codes: `TFW_ELE_E_SIGN_VER` (16), for
    verification handle 0, unsent, or the enclave's failure rated 0x07; and
    `TFW_ELE_E_SIG_BAD` (17), for a verify the enclave carried out whose
    verdict is not 0x5A3CC3A5. A signature that does not hold is thus told
    apart from a transport or status error; the verdict word is returned
    either way.
  - At the export, store handle 0 or a failure rated 0x07 is
    `TFW_ELE_E_KEY_STORE` (11). At the verification open, session 0 or a
    failure rated 0x07 is `TFW_ELE_E_SESSION`.
  - Any other failure is `TFW_ELE_E_STATUS` with the status word. A refused
    close is `TFW_ELE_E_HANDLE`. Every other refusal is `tfw_ele_call`'s. A
    refused open leaves the caller's handle as it was.
  - The export response's size is not checked; the buffer is checked before
    the send.
- **What it does not settle.**
  - Questions 3 and 4, as for section 9.9.
  - No opaque-key verification. Whether the
    application verifies on the enclave or in software is question 3's.

## 10. Requirements

One row per requirement of the `imx95` row. "Built" means `firmware-matrix`
links it in CI on Arm's toolchain; nothing runs on the board yet.

| Requirement | State | File | Test |
|---|---|---|---|
| The board as data, id `0x41` (confirmed, question 20), in the Cortex-M range | done | `boards/frdm-imx95-m7/` | `test/unit/test_board_frdm-imx95-m7.c` |
| The TCM map at the M7's addresses, the 512-byte vector alignment | built | `mk/arch/cortex-m/imx95.ld`, `boards/frdm-imx95-m7/profile.mk` | `firmware-matrix` (CI); `imx95.ld`'s asserts |
| The LPUART divisor search and the RGPIO bank table | done | `src/hal/cortex-m/imx95/soc_calc.c` | `test/unit/test_imx95_soc_calc.c` |
| LPUART7, RGPIO and WDOG5 behind `hal.h` | met (host, register model) | `src/hal/cortex-m/imx95/hal_uart.c`, `hal_gpio.c`, `hal_soc.c`; the model `test/model/imx95_model.c` | `test/unit/test_imx95_hal.c`: `test_uart_init_*`, `test_tx_*`, `test_rx_*`, `test_the_interrupt_*`, `test_gpio_*`, `test_early_disarms_the_watchdog`, `test_arm_marks_and_sets_eight_seconds`, `test_pet_is_one_refresh_key`, `test_a_locked_watchdog_does_not_park_the_core` |
| Pulse timing, PULSE_IN and PULSE_CAPTURE | built, not yet run on the board | `src/hal/cortex-m/hal_pulse.c`, the one Cortex-M pulse timer, on `TFW_FEATURE_PULSE 1` in `boards/frdm-imx95-m7/board_profile.h`: the pin's level as `tfw_hal_gpio_read` reads it (RGPIO PDIR), the time on SysTick at the processor clock, 800 MHz. SysTick reloads every 1 ms (`TFW_CM_TICK_RELOAD`; the 24-bit counter alone would wrap every 21 ms), and `hal_pulse.c` counts across the reloads | `test/unit/test_cm_pulse.c` (the timer on its model, `test/model/cortex-m/cm_pulse_model.h`) |
| The remoteproc resource table | met | `src/hal/cortex-m/imx95/rsc_table.c`, `mk/arch/cortex-m/image.ld` | `test/unit/test_imx95_rsc_table.c`; as Linux's loader parses it: `test_linux_takes_the_images_table`, `test_the_parser_reads_a_carveout_and_a_vdev`, the mutation `test_a_corrupted_field_is_refused` |
| The boot-HAL pieces specific to the board | none to test | `boot/hal/cortex-m/` has no `imx95/`; `hal_soc.c` would join a tfw-boot link only with a `mk/boot.mk` row, and the row's plan takes AHAB alone (question 19) | `test/unit/test_imx95_hal.c` covers `hal_soc.c` as the application links it |
| The board in the board sweeps: its part, its registry row, its Go name | done | `scripts/board-check.py` (`mimx9596-m7`), `../boards/board-id-registry.md`, `sdk/go/boardid.go` | `scripts/test_board_check.py`, `sdk/go/boardid_test.go`, `make board-sweep` |
| The boot: AHAB alone, the row's plan (`docs/plans/1440.md`, slice 8) | the layout done: no tfw-boot region, the application at the ITCM's base; the resource table kept (below) | `boards/frdm-imx95-m7/profile.mk` (no `BOOT_*`, `APP_BASE`), `board_profile.h` (`TFW_BOOT_REGION_SIZE` 0, `TFW_APP_REGION_BASE` 0), `scripts/board-check.py` (`mimx9596-m7`, no `boot_end`) | `scripts/test_provenance.py` (`ItcmSlotBoard`), `scripts/test_board_check.py` |
| The SCMI client (slice 2 of section 7) | met (host, register model); called at start-up by `console_pins.c` for the console's clock and pads, on the channel `board_profile.h` names; not run on the board; no reset id is published (question 21) | `src/hal/cortex-m/imx95/scmi.c`, `scmi_mu.c`; the model `test/model/imx95_model.c` | `test/unit/test_imx95_scmi.c` (each command's bytes, every status: `test_every_status_code_reads_back_as_numbered`, `test_a_wrong_message_or_type_is_refused`); `test/unit/test_imx95_scmi_mu.c` (`test_a_wrong_token_is_refused`, `test_a_wrong_protocol_is_refused`, `test_a_channel_left_busy_after_the_send_times_out`, `test_a_reply_longer_than_the_channel_is_refused`) |
| Tier value 5 (slice 4) | done: `TFW_CRYPTO_SOC_ENCLAVE` is 5, extend-only, shared with row `mcxn947` | `include/tfw/types.h`, the Go mirror `CryptoSoCEnclave` in `sdk/go/` | `sdk/go/header_mirrors_test.go` (`TestCryptoTiersMatchTypesH`, its `TFW_CRYPTO_SOC_ENCLAVE` case); `test/unit/test_ele_crypto_provider.c`: `test_tier_is_soc_enclave` |
| The enclave's message layer and GET_INFO (the first piece of slice 5, section 9.7) | met (host, register model); the message layer carries every enclave call; GET_INFO itself is `hsm_port.c`'s, in the `soft:HSM=1` row, not sent while the MU base is zero (question 3) | `src/hal/cortex-m/imx95/ele_mu.c`; the model `test/model/imx95_model.c` | `test/unit/test_imx95_ele_mu.c` (`test_get_info_is_four_words_through_tr0_to_tr3`, `test_a_wrong_tag_is_refused`, `test_a_wrong_version_is_refused`, `test_a_wrong_size_is_refused_unread`, `test_a_refused_response_is_drained_for_the_next_call`, `test_a_drain_takes_every_word_sent_of_too_long_a_response`, `test_a_drain_ends_where_the_response_does`, `test_a_late_word_does_not_answer_the_next_call`, `test_an_owed_reply_is_taken_before_the_next_request_is_sent`, `test_nothing_is_sent_while_the_owed_reply_does_not_come`, `test_a_request_sent_in_part_refuses_every_call_until_init`, `test_a_failure_status_is_refused_with_its_word`, `test_a_response_that_never_comes_times_out`, `test_the_information_buffer_parses`) |
| The enclave session, open and close (the second piece of slice 5, section 9.8) | met (host, register model); called by the enclave provider, linked in the `ele` row and not run, and by `hsm_port.c` in the `soft:HSM=1` row, where every id is zero (question 3) | `src/hal/cortex-m/imx95/ele_mu.c` | `test/unit/test_imx95_ele_mu.c` (`test_a_good_open_returns_the_handle`, `test_a_good_close_sends_the_handle`, `test_the_handles_flow_session_to_key_store_and_back`, `test_a_refused_open_leaves_the_handle`, `test_a_close_the_enclave_refuses_is_a_handle_error`, `test_an_open_answered_short_is_refused_unread`, `test_a_close_answered_long_is_refused_unread`, `test_an_open_answered_as_a_close_is_refused`, `test_a_close_answered_as_an_open_is_refused`, `test_an_open_never_answered_times_out`, `test_a_close_never_answered_times_out`) |
| The enclave key store, open and close (the third piece of slice 5, section 9.9) | met (host, register model); called by the enclave provider, linked in the `ele` row and not run, and by `hsm_port.c` in the `soft:HSM=1` row (questions 3 and 4) | `src/hal/cortex-m/imx95/ele_mu.c` | `test/unit/test_imx95_ele_mu.c` (`test_a_good_key_store_create_returns_the_handle`, `test_a_key_store_load_sends_no_flag`, `test_a_good_key_store_close_sends_the_handle`, `test_the_handles_flow_session_to_key_store_and_back`, `test_a_refused_key_store_open_leaves_the_handle`, `test_a_key_store_open_on_a_closed_session_is_a_session_error`, `test_a_key_store_open_with_no_session_is_not_sent`, `test_a_key_store_close_the_enclave_refuses_is_a_handle_error`, `test_a_key_store_open_answered_short_is_refused_unread`, `test_a_key_store_close_answered_long_is_refused_unread`, `test_a_key_store_open_answered_as_a_close_is_refused`, `test_a_key_store_close_answered_as_a_session_close_is_refused`, `test_a_key_store_open_never_answered_times_out`, `test_a_key_store_close_never_answered_times_out`) |
| The enclave key management service, open and close (the fourth piece of slice 5, section 9.10) | met (host, register model); called by the enclave provider, linked in the `ele` row and not run, and by `hsm_port.c` in the `soft:HSM=1` row (questions 3 and 4) | `src/hal/cortex-m/imx95/ele_mu.c` | `test/unit/test_imx95_ele_mu.c` (`test_a_good_key_management_open_returns_the_handle`, `test_a_key_management_open_on_a_closed_store_is_a_key_store_error`, `test_a_key_management_open_with_no_store_is_not_sent`, `test_a_key_management_open_answered_with_handle_0_is_a_key_management_error`, `test_a_good_key_management_close_sends_the_handle`, `test_the_handles_flow_session_to_key_management_and_back`) |
| One volatile NIST P-256 key generated (the fifth piece of slice 5, section 9.11) | met (host, register model); called by the enclave provider, linked in the `ele` row and not run (questions 3 and 4) | `src/hal/cortex-m/imx95/ele_mu.c` | `test/unit/test_imx95_ele_mu.c` (`test_a_good_key_generate_returns_the_id_and_the_public_key`, `test_a_refused_key_generate_leaves_the_id`, `test_a_key_generate_on_a_closed_service_is_a_key_management_error`, `test_a_key_generate_with_no_service_is_not_sent`, `test_a_key_generate_into_a_buffer_too_small_is_not_sent`, `test_a_key_type_other_than_p256_is_not_sent`, `test_a_persistent_key_is_not_sent`, `test_a_key_generate_answered_short_is_refused_unread`, `test_a_key_generate_answered_as_a_key_management_open_is_refused`, `test_a_key_generate_never_answered_times_out`, `test_the_handles_flow_session_to_a_generated_key_and_back`) |
| The signature generation service and one ECDSA P-256 signature over a SHA-256 digest (the sixth piece of slice 5, section 9.12) | met (host, register model); called by the enclave provider, linked in the `ele` row and not run (questions 3 and 4) | `src/hal/cortex-m/imx95/ele_mu.c` | `test/unit/test_imx95_ele_mu.c` (`test_a_good_signature_open_returns_the_handle`, `test_a_signature_open_on_a_closed_store_is_a_key_store_error`, `test_a_good_signature_close_sends_the_handle`, `test_a_signature_close_on_a_closed_handle_is_a_handle_error`, `test_a_good_sign_returns_r_and_s_in_the_callers_buffer`, `test_a_refused_sign_is_a_status_error`, `test_a_sign_on_a_closed_service_is_a_signature_service_error`, `test_a_sign_with_no_service_is_not_sent`, `test_a_sign_with_a_key_type_other_than_nist_is_not_sent`, `test_a_sign_with_a_key_other_than_p256_is_not_sent`, `test_a_sign_into_a_buffer_too_small_is_not_sent`, `test_a_sign_with_another_scheme_is_not_sent`, `test_a_sign_answered_short_is_refused_unread`, `test_a_sign_answered_as_a_key_generate_is_refused`, `test_a_sign_never_answered_times_out`, `test_the_handles_flow_session_to_a_signature_and_back`) |
| The public key's export and the signature verification service, one ECDSA P-256 verify over a SHA-256 digest (the seventh piece of slice 5, section 9.13) | met (host, register model); called by the enclave provider, linked in the `ele` row and not run (questions 3 and 4) | `src/hal/cortex-m/imx95/ele_mu.c` | `test/unit/test_imx95_ele_mu.c` (`test_a_good_export_returns_x_and_y_in_the_callers_buffer`, `test_a_refused_export_is_a_status_error`, `test_an_export_on_a_closed_store_is_a_key_store_error`, `test_an_export_with_no_store_is_not_sent`, `test_an_export_of_a_key_type_other_than_nist_is_not_sent`, `test_an_export_of_a_key_other_than_p256_is_not_sent`, `test_an_export_into_a_buffer_too_small_is_not_sent`, `test_an_export_answered_short_is_refused_unread`, `test_an_export_answered_as_a_key_generate_is_refused`, `test_an_export_never_answered_times_out`, `test_a_good_verification_open_returns_the_handle`, `test_a_verification_open_on_a_closed_session_is_a_session_error`, `test_a_verification_open_with_no_session_is_not_sent`, `test_a_good_verification_close_sends_the_handle`, `test_a_verification_close_on_a_closed_handle_is_a_handle_error`, `test_a_good_verify_passes`, `test_a_verify_that_fails_is_a_bad_signature_not_a_transport_error`, `test_a_verify_status_neither_passed_nor_failed_is_a_bad_signature`, `test_a_refused_verify_is_a_status_error`, `test_a_verify_on_a_closed_service_is_a_verification_service_error`, `test_a_verify_with_no_service_is_not_sent`, `test_a_verify_with_another_scheme_is_not_sent`, `test_a_verify_with_a_key_other_than_p256_is_not_sent`, `test_a_verify_with_a_short_key_is_not_sent`, `test_a_verify_with_a_short_signature_is_not_sent`, `test_a_verify_answered_short_is_refused_unread`, `test_a_verify_answered_as_a_sign_is_refused`, `test_a_verify_never_answered_times_out`, `test_a_generated_key_signs_exports_and_verifies`) |
| GET_RANDOM, the enclave's random bytes copied from its reply to the caller (#1440 slice 1) | met (host, register model); called by the enclave provider, linked in the `ele` row and not run (question 3) | `src/hal/cortex-m/imx95/ele_mu.c` | `test/unit/test_imx95_ele_mu.c` (`test_get_random_cmd_layout`, `test_get_random_copies_the_reply`, `test_get_random_refuses_a_short_or_failed_reply`) |
| A model of the enclave: session, key store, key management, generate, sign, export, verify, MAC and random on the MU, real P-256 and HMAC-SHA256 under keys it keeps (#1440 slice 2) | met (host) | `test/model/imx95_ele_model.c` | `test/unit/test_imx95_ele_mu.c` (`test_model_sign_then_verify_round_trip`, `test_model_refuses_a_changed_digest`) |
| The enclave provider (slice 5): session, key store, signing | built, not run (#1440 slices 3 and 6): the eleven `tfw_crypto_*` functions met on the host against the model enclave; the board's `ele` row (`BOARD_TIERS := soft ele`, `make firmware BOARD=frdm-imx95-m7 CRYPTO=ele`) links it and it reports tier 5, `TFW_CRYPTO_SOC_ENCLAVE`. The board's MU base is still zero, so its init refuses and sends nothing (questions 3, 4, 16). The row's own `make firmware BOARD=frdm-imx95-m7 CRYPTO=ele` step in ci.yml is the plan's slice 6 | `src/crypto/ele/`, `boards/frdm-imx95-m7/profile.mk` (`ARCH_CRYPTO_TIERS := ele`) | `test/unit/test_ele_crypto_provider.c`: `test_init_refuses_a_zero_base_and_sends_nothing`, `test_sign_verifies_under_the_provider_pubkey`, `test_tier_is_soc_enclave`; `firmware-matrix`'s `frdm-imx95-m7 ele` row |
| The image signature verified by the enclave, `tfw_crypto_verify_image` (the plan's slice `ele-image-verify`) | met (host, model enclave), linked in the `ele` row and not run (questions 3 and 4): the key is the image's own slot, built erased, and its pin is `pubkey_hash` of the platform block; an erased slot, a block that does not parse or a key that is not the pin is refused with no message sent. Nothing in the `ele` image calls it until the stager lands with the OTA gate, so the link drops the function and the slot with it: the slot arrives with the stager, and an image key has no place in the image before | `src/crypto/ele/provider.c`, `boot/verify/p256_key_slot.c`, `boards/frdm-imx95-m7/profile.mk` (`ARCH_CRYPTO_SRCS_ele`) | `test/unit/test_ele_crypto_provider.c`: `test_verify_image_accepts_the_pinned_key`, `test_verify_image_refuses_a_changed_digest`, `test_verify_image_refuses_a_key_that_is_not_the_pin`, `test_verify_image_refuses_an_erased_key_or_block`, `test_verify_image_fails_closed_on_an_enclave_error` |
| The MAC service and HMAC-SHA256 under a key the enclave generates, `tfw_crypto_hmac` (the plan's slice `ele-hmac`) | met (host, model enclave), linked in the `ele` row and not run (questions 3 and 4): one volatile 256-bit key beside the signing key, for slot 0 alone, with no export usage. Whether the enclave's firmware on the board offers HMAC-SHA256 to the M7 is the plan's board slice to show | `src/hal/cortex-m/imx95/ele_mu.c`, `src/crypto/ele/provider.c`; the model `test/model/imx95_ele_model.c` | `test/unit/test_imx95_ele_mu.c` (`test_mac_open_cmd_layout`, `test_mac_cmd_layout`, `test_mac_refuses_a_short_or_failed_reply`, `test_an_hmac_key_is_asked_for_without_a_public_key`); `test/unit/test_ele_crypto_provider.c` (`test_hmac_is_hmac_sha256_under_the_enclave_key`, `test_hmac_refuses_another_slot`, `test_hmac_key_is_never_exported`) |
| Our OTA gate on the M7 (slice 6) | met (host), #1440 slice 11: `OTA_ACTIVATE`'s manifest check is the M7's install-time gate, trailer v1 with board id `0x41`, then `tfw_suit_gate` (binding, digest, size, sequence against a software floor, no fuse version), then the trailer's signed span under the pinned image key; any refusal marks the OTA failed. Latent in the built image: the board's firmware stages no image until trusted-imx95's stager lands | `src/core/ota_gate_imx95.c` (`tfw_imx95_ota_gate`), `src/core/ota_manifest.c` (`tfw_ota_manifest`), `include/tfw/config.h`, `board_profile.h` (`TFW_OTA_INSTALL_GATE`) | `test/unit/test_imx95_ota_gate.c`: `test_a_signed_trailer_and_envelope_pass`, `test_a_trailer_for_another_board_is_refused`, `test_another_boards_class_id_is_refused`, `test_a_sequence_below_the_floor_is_refused`, `test_a_tampered_envelope_is_refused`, `test_a_bad_trailer_signature_is_refused` |
| Ethernet (slice 7) | not in this row: the SPEC row does not name it (the row's plan) | behind `include/tfw/eth.h` | none |
| The bench (slice 8) | not started | the board page | end to end on the bench host |

**What question 19 changes.** Neither answer touches the board's data, the
SoC directory, the resource table or the sweeps. *AHAB alone*, the row's plan
and the build: no tfw-boot region, no `BOOT_*` in `profile.mk`,
`TFW_BOOT_REGION_SIZE` 0 and no `boot_end` for `mimx9596-m7` in `board-check`;
the application links at ITCM `0x00000000`, and the OTA gate is slice 6's
install-time check. *tfw-boot on the M7*, the alternative: the board would
get a `mk/boot.mk` row and a reserved region, as `mps2-an505` has, and
tfw-boot's trailer, SUIT and soft-root code would run on it unchanged.
Remoteproc is development-only,
not excluded, so the default image keeps the resource table and `IMX_BOOT=1` leaves it
out.

### 10.1 The SPEC row, requirement by requirement

The table above follows section 7's slices. This one follows the SPEC row's
own text (`docs/SPEC.md`, `imx95`), one line per requirement. "Done" means built and proven on the host; nothing runs
on the M7, because QEMU has no i.MX 95 and no slice has reached the bench.

| # | Requirement (SPEC row) | Status | Code | Test |
|---|---|---|---|---|
| R1 | A board of the `cortex-m` port, our firmware core on the M7 | done (built, not run) | `boards/frdm-imx95-m7/profile.mk` (`ARCH := cortex-m`, `CPU := cortex-m7`), `mk/arch/cortex-m.mk` | `make build`'s `firmware-matrix` (`mk/stages.mk`, `mk/firmware.mk`), every `BOARD_TIERS` and `BOARD_ROWS` row of the board |
| R2 | The board as data, `boards/frdm-imx95-m7`, id `0x41` in the Cortex-M range `0x40`–`0x7F` | done; `0x41` confirmed (question 20) | `boards/frdm-imx95-m7/board_profile.h` (`TFW_BOARD_ID`), `board.c`, `sdk/go/boardid.go` (`BoardFRDMIMX95M7`), `docs/boards/board-id-registry.md` | `test/unit/test_board_frdm-imx95-m7.c`: `test_the_board_is_the_next_provisional_cortex_m_id`; `sdk/go/boardid_test.go`: `TestBoardIDsAreThePublishedValues`, `TestBoardIDEveryValue`; `scripts/test_board_check.py`: `test_id_outside_its_family_range_fails` |
| R3 | The M7's TCM map | partial: linked and asserted at the M7's addresses; the A55's aliases are Linux's (section 9.1), in no file of this repository; both are TO CONFIRM (question 1, section 9.4) | `boards/frdm-imx95-m7/profile.mk`, `mk/arch/cortex-m/imx95.ld`, `src/hal/cortex-m/imx95/rsc_table.c` | `imx95.ld`'s `ASSERT`s (512-byte vector alignment, the resource table's size and alignment) under `firmware-matrix`; `test/unit/test_imx95_rsc_table.c`: `test_linux_takes_the_images_table` |
| R4 | The M7 console on LPUART7, RGPIO and WDOG5 under `src/hal/cortex-m/imx95/` (#474) | done on the host against the register model; not run | `src/hal/cortex-m/imx95/hal_uart.c`, `hal_gpio.c`, `hal_soc.c`, `soc_calc.c`, `soc_regs.h`; the model `test/model/imx95_model.c` | `test/unit/test_imx95_hal.c`: `test_uart_init_programs_the_divisor_and_enables`, `test_gpio_output_drives_psor_and_pcor`, `test_arm_marks_and_sets_eight_seconds`; `test/unit/test_imx95_soc_calc.c`: `test_9600_is_exact`, `test_the_gpio_banks` |
| R5 | The soft root, until the enclave tier | partial: the board builds at `soft` with `TFW_FEATURE_ATTEST`, but its UDS sits in tfw-boot's region and its CDI is handed over by tfw-boot, which this board does not build (AHAB alone, question 19), so nothing derives it on the M7 | `boards/frdm-imx95-m7/profile.mk` (`BOARD_TIERS := soft ele`), `board_profile.h` (`TFW_FEATURE_ATTEST`; `TFW_BOOT_REGION_SIZE` 0, no tfw-boot region) | `firmware-matrix`'s `frdm-imx95-m7 soft` row; the soft path itself runs only on the QEMU boards `mps2-an505` and `mps2-an500`, under `make integration-test-cortex-m` (`mk/arch/cortex-m-targets.mk`) |
| R6 | Built in CI but not run | done | `mk/stages.mk` (`build: ... firmware-matrix`), `mk/firmware.mk` (`firmware-matrix`, `firmware-matrix-list`) | `make build` in CI; the host tests under `make host-test` (`mk/host.mk`'s `test_imx95_*` and `test_board_frdm-imx95-m7` binaries) |
| R7 | Every SoC fact confirmed against NXP IMX95RM | partial: IMX95RM is held, and the open facts are not yet checked against it. The board read (section 9.4.1) confirms the GPIO1–GPIO5 and TPM bases, and `soc_regs.h` and `board_profile.h` give the console as LPUART7 at `0x42690000` (#474), on which our image has not shown output; WDOG5's base, the M7's interrupt lines, the clocks, the ITCM alias and the pads stay TO CONFIRM | the "TO CONFIRM" marks in `boards/frdm-imx95-m7/` and `src/hal/cortex-m/imx95/soc_regs.h` | none: a document check, sections 9.4 and 9.4.1; the register model pins the layouts as stated, not as the silicon has them |
| R8 | The key tier is the EdgeLock enclave: the DICE root and keys held there, no key leaves it in the clear | partial: the M7's half of the enclave's messaging, its random message and one volatile P-256 key's life (generate, sign, export the public half, verify) are built on the host against a model enclave; the provider behind `crypto.h` is met on the host against that model (#1440 slice 3), the image signature and HMAC-SHA256 under an enclave-held volatile key included, and built in the board's `ele` row at tier 5, `TFW_CRYPTO_SOC_ENCLAVE`, with no software key beside it (#1440 slice 6), and not run (the MU base is zero). Not started: the DICE root in the enclave (the plan's slice `dice-root-in-the-enclave`, which waits for IMX95SRM) | `src/hal/cortex-m/imx95/ele_mu.c`, `ele_mu.h`, `src/crypto/ele/` | `test/unit/test_imx95_ele_mu.c`: `test_get_info_is_four_words_through_tr0_to_tr3`, `test_a_generated_key_signs_exports_and_verifies`, `test_model_sign_then_verify_round_trip`; `test/unit/test_ele_crypto_provider.c`: `test_sign_verifies_under_the_provider_pubkey`, `test_verify_image_accepts_the_pinned_key`, `test_hmac_is_hmac_sha256_under_the_enclave_key`, `test_tier_is_soc_enclave` |
| R9 | AHAB secure boot verifies the M7 image as a signed container before it runs | not ours to build: the container and its signing are trusted-imx95's ([`architecture.md`](architecture.md), section 6). The row's plan takes AHAB alone (question 19): the image links at the ITCM's base with no tfw-boot region (#1440 slice 8), and our own check is the install-time OTA gate of slice 11, under the image key pinned in the AHAB-signed span. The bench board's SRK hashes are not fused (bench record) | `boards/frdm-imx95-m7/profile.mk`, `src/core/ota_gate_imx95.c` | `test/unit/test_board_frdm-imx95-m7.c`: `test_ahab_alone_leaves_no_boot_region_and_the_app_at_itcm_0`; `test/unit/test_imx95_ota_gate.c`: `test_a_bad_trailer_signature_is_refused` |
| R10 | Clocks, power and resources through SCMI to NXP's System Manager on the M33 | partial: the client and its MU transport are built and host-tested; the console's clock and pad requests go to MU5_MUA with the ids trusted-imx95 publishes (`TFW_IMX95_SCMI_*`, section 9.6), not run on the board; the power domain and logical machine ids are set and unused; no reset id is published (question 21) | `src/hal/cortex-m/imx95/scmi.c`, `scmi_mu.c`, `console_pins.c` | `test/unit/test_imx95_scmi.c`: `test_the_console_clock_request_enables_clock_146`, `test_clock_rate_get_is_the_clock_id`, `test_power_state_set_is_flags_domain_state`; `test/unit/test_imx95_scmi_mu.c`: `test_a_wrong_token_is_refused` |
| R11 | The M33 runs code of ours only where the System Manager leaves room (a design boundary, not in the SPEC row) | not started: no code of ours targets the M33, which meets the row today; any M33 code is the owner's and trusted-imx95's call | none | none |
| R12 | The row owns only the M7 firmware and its board profile; trusted-imx95 owns the platform image, its boot container and the System Manager configuration | done, a boundary: no container, platform image or System Manager configuration is in this repository; every value they own and have not given is zero in `board_profile.h` | `boards/frdm-imx95-m7/board_profile.h` (`TFW_IMX95_ELE_MU_*` and the tamper-response engine's SCMI ids, `TFW_IMX95_HSM_*`, at zero; the SCMI channel from public NXP sources and the M7 agent's ids from trusted-imx95's published file, question 21); [`architecture.md`](architecture.md), section 6 | none: a boundary |

### 10.2 Remaining slices

1. **The enclave provider on the board.** Built, not run: the `ele` tier row
   in `boards/frdm-imx95-m7/profile.mk` links `src/crypto/ele/` behind
   `include/tfw/crypto.h` at tier 5. The provider itself is met on the host
   against the model enclave (`test/model/imx95_ele_model.c`); it refuses
   while the MU base is zero. Running it needs the board and answers to
   questions 3, 4 and 16.
2. **The DICE root in the enclave.** The CDI and DeviceID derived inside the
   enclave rather than from the soft UDS, in the provider of slice 1; proven
   by a host unit test of the derivation's messages. Needs question 5 answered
   from IMX95SRM.
3. **SCMI clocks on the board.** The console asks for LPUART7's clock at
   start-up (section 9.6), proven on the host by
   `test/unit/test_imx95_scmi.c` with the board's ids. What remains is the
   console on the bench: nothing of it has run on the board.
4. **SoC facts on silicon.** Confirm WDOG5, the M7's interrupt lines, the
   clocks and the ITCM alias, correcting `soc_regs.h`, `board_profile.h` and
   `profile.mk` and their tests where they differ; proven by
   `test/unit/test_imx95_hal.c` and the register model. Needs the check
   against IMX95RM, which is held, or a read on the bench board (questions 1, 13, 17).
5. **The bench.** The image loaded into the M7 on the bench FRDM-IMX95-PRO and
   the protocol run end to end over the console, recorded in
   `docs/development/bench/frdm-imx95.md`; needs the board, slice 1 and
   trusted-imx95's container. Any fuse write is the owner's.

Ethernet is not in this row: the SPEC row does not
name it.

R9 (AHAB) and R11 (the M33) need no slice of ours. R12 is met by keeping the
boundary.
