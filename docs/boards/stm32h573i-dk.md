# STM32H573I-DK

> **Status: REFERENCE** · Last verified: 2026-12-24

SPEC rows: `stm32h5`, `cortex-m`. Scope: `boards/stm32h573i-dk/`,
`src/hal/cortex-m/stm32h5/` and `boot/hal/cortex-m/stm32h5/`.

A profile of the board and of its port. The board is built in CI, as
`mps2-an505` is; what ran on the board is in "Bench run" and the
"Feature matrix" below. Each value is cited to the vendor's source. A value that
could not be read from one is written **not confirmed**. The normative
contract the port follows is [`adding-a-board.md`](adding-a-board.md); the
decisions it follows are ADR #14
([`../cortex-m/adr-reference-part-and-emulation.md`](../cortex-m/adr-reference-part-and-emulation.md))
and ADR #15 ([`../cortex-m/adr-trust-model-vs-tf-m.md`](../cortex-m/adr-trust-model-vs-tf-m.md)).

The lock check's values come from ST's reference manual RM0481 ("The lock
check" below). The port's values come from ST's own source code on GitHub, read
at one commit each:

| Short name | Repository and commit | File |
|---|---|---|
| CMSIS header | `STMicroelectronics/cmsis-device-h5` @ `884b8dc78e41cbfca008363342b17f4a9e8641f7` | `Include/stm32h573xx.h`, `Source/Templates/system_stm32h5xx.c` |
| BSP | `STMicroelectronics/stm32h573i-discovery-bsp` @ `92b219d6a315c0974c5583094671c048c5dd41ec` | `stm32h573i_discovery.h`, `stm32h573i_discovery.c` |
| HAL | `STMicroelectronics/stm32h5xx-hal-driver` @ `16fea2d290119d6349b8f9a3b8538781ba1e1bdc` | `Src/stm32h5xx_hal_rcc.c`, `Src/stm32h5xx_ll_utils.c`, `Inc/stm32h5xx_hal_flash.h`, `Inc/stm32h5xx_hal_conf_template.h`, `Inc/stm32h5xx_ll_tim.h`, `Inc/stm32h5xx_hal_gpio_ex.h`; the ADC's `Src/stm32h5xx_hal_adc.c`, `Src/stm32h5xx_hal_adc_ex.c`, `Inc/stm32h5xx_ll_adc.h`, `Inc/stm32h5xx_ll_rcc.h` |
| Pin data | `STMicroelectronics/STM32_open_pin_data` @ `7d1f1514ed5583ec5007ad91236b4e1d377295b1` | `boards/H77_Discovery_STM32H573I-DK_STM32H573IIK3Q_Board_AllConfig.ioc` (the kit's pin labels), `mcu/IP/GPIO-STM32H56x_gpio_v1_0_Modes.xml` (each pin's alternate functions) |
| Connector | `zephyrproject-rtos/zephyr` @ `270ee49bd8fe412446d862a56aae16a0e245104d` | `boards/st/stm32h573i_dk/arduino_r3_connector.dtsi` |
| Pin table | `zephyrproject-rtos/hal_stm32` @ `9dd7ccaefb5df6bf750d4d52cfd4b88eed2d0923` | `dts/st/h5/stm32h573iikxq-pinctrl.dtsi` |

The repositories are on github.com. Outside the lock check and the hide level,
the port has not been checked against RM0481 and the datasheet DS14121, so a
register's behaviour that only they state is **not confirmed** and is named
below where the port leans on it.

## The board

| | | Source |
|---|---|---|
| Board id | `0x43`, recorded in [`board-id-registry.md`](board-id-registry.md) | `boards/stm32h573i-dk/board_profile.h` |
| MCU | STM32H573II | UM3143, *Discovery kit with STM32H573II MCU*, introduction; revision and section not confirmed |
| Core | Arm Cortex-M33 with TrustZone, 250 MHz | ST product page *STM32H573II* (a web page, no document number); not confirmed against the datasheet DS14121 |
| Flash | 2 Mbytes at `0x08000000` (Non-secure alias), two banks of 1 Mbyte, 8 Kbyte sectors | CMSIS header: `FLASH_BASE_NS`, `FLASH_SIZE_DEFAULT`, `FLASH_BANK_SIZE`, `FLASH_SECTOR_SIZE` |
| RAM | 640 Kbytes; the port uses SRAM1, 256 Kbytes at `0x20000000` | ST product page *STM32H573II*; CMSIS header: `SRAM1_BASE_NS`, `SRAM1_SIZE` |
| Debug probe | STLINK-V3EC on the board, with mass storage, a Virtual COM port and a debug port | UM3143, introduction (features) |
| Console | the ST-LINK Virtual COM port: **USART1, TX PA9 and RX PA10, alternate function 7** | BSP: `COM1_UART`, `COM1_TX_PIN`, `COM1_RX_PIN`, `COM1_TX_AF`, `COM1_RX_AF` |
| User LEDs | LD1 green PI9, LD2 orange PI8, LD3 red PF1, LD4 blue PF4; each lights at a **low** pin | BSP: `LED1_PIN` to `LED4_PIN`, `LED1_GPIO_PORT` to `LED4_GPIO_PORT`; the BSP's `BSP_LED_On` drives the pin low |
| Ethernet | **on the board**: 10/100 Mbit/s, IEEE 802.3-2002, from the MCU's Ethernet MAC | UM3143, introduction (features) |
| Ethernet PHY | **verified on the board** (#579): a Microchip LAN8742A at MDIO address 0, PHYID1 `0x0007`, PHYID2 `0xC131` (OUI bits `0x1F0`, model `0x13`, revision 1), read by the `ETH_PROBE=1` image's boot line `eth: phy addr=0 id=0007:C131 link=up`. RMII (SBS PMCR ETH_SEL_PHY = RMII), the MAC's clocks on, MDC at HCLK/42, 1.52 MHz; the pins PA1 REF_CLK, PA2 MDIO, PA7 CRS_DV, PC1 MDC, PC4 RXD0, PC5 RXD1, PG11 TX_EN, PG12 TXD1, PG13 TXD0, alternate function 11. `src/hal/cortex-m/stm32h5/hal_eth_mdio.c`; the decode host-tested by `test/unit/test_h5_eth_mdio.c`. The connector is an RJ45 on the board | Pin data, the kit's board file (`PA1.Signal=ETH_REF_CLK` and the eight others, `ETH.MediaInterface=HAL_ETH_RMII_MODE`); CMSIS header: `ETH_BASE_NS`, `ETH_TypeDef` (`MACMDIOAR`, `MACMDIODR`), `ETH_MACMDIOAR_*`, `RCC_AHB1ENR_ETHEN`/`ETHTXEN`/`ETHRXEN`, `SBS_PMCR_ETH_SEL_PHY`; offsets **not confirmed** against RM0481 |
| Ethernet link | **up, verified on the board**: BMSR bit 2 set on the second read (the bit latches low), the same boot line | as above |
| Ethernet frames | **verified on the board** (#581), the `ETH_MAC=1` image: the MAC and DMA in poll mode (`src/hal/cortex-m/stm32h5/hal_eth_mac.c`, four TX and four RX descriptors, 1536-byte buffers, the speed and duplex from the LAN8742A's PSCSR), host-tested by `test/unit/test_h5_eth_mac.c`; on the board the frames of a whole DHCP exchange went out and came in | RM0481 (the ETH MAC, MTL and DMA registers, the descriptor formats); LAN8742A data sheet (PSCSR) |
| DHCP | **verified on the board** (#581): the same image prints `eth: dhcp bound` and its address on the console, after tfw-boot's P-256 check | as above |
| IP stack | **lwIP 2.2.1** (`STABLE-2_2_1_RELEASE`), NO_SYS raw API polled from the main loop, IPv4 with ARP, ICMP, UDP, TCP and DHCP, vendored unmodified under `third_party/lwip` (`VERSION` pins the commit and the tree hash); the options are `src/hal/cortex-m/stm32h5/lwipopts.h`; built only with `ETH_MAC=1` | [`../multi-arch/adr-stm32h5-ethernet.md`](../multi-arch/adr-stm32h5-ethernet.md) |
| tfw-wire over TCP | **to re-run on the outbound transport**. The `ETH_MAC=1` image opens one outbound TCP connection to the endpoint (peer and port) in its network block and listens on nothing (lwIP raw API, `hal_eth_wire_tcp.c`); a refused or dropped connection is redialled after 1 s, the wait doubling per refusal up to 16 s, the block read again each time, and the netif reconciled with it before the dial; `make hw-test PORT=tcp-listen:<host-port>` accepts that connection (below). Its address, mask, gateway and MAC come from the network block (`src/net/netcfg.c`); DHCP runs only when the block's DHCP flag is set; the UID-derived, locally administered MAC is used only while the block's MAC is all zero; with no valid block the device stays off the network and serves the UART. Host-tested by `test/unit/test_h5_wire_connect.c` and `test/unit/test_h5_netif.c`. The verification of #582 was of an inbound listener on port 21574 that the image no longer has; `hal_eth_wire.c` serves the TCP link and the UART as one transport, replies on the wire the request came on, events on the UART. On that listener the P4's row set passed over `PORT=tcp:<board>:21574` but for the boot-event row (see the feature matrix) | `src/hal/cortex-m/stm32h5/hal_eth_wire.h` |
| Other radios | a Wi-Fi module | UM3143, introduction |

## The port

What `boards/stm32h573i-dk/` and `src/hal/cortex-m/stm32h5/` set, and why.

| | | Source |
|---|---|---|
| Security state | The default build (`TFM_NS=0`) runs with TrustZone **off**, the part's factory state, so every address is the Non-secure alias and the core runs from `0x08000000`. The factory TZEN, read on the bench with pyOCD, is `0xC3` (off) ([its record](../development/bench/stm32h573i-dk.md)); [plan 608](../plans/608.md) records TZEN set to `0xB4` (on) on this board since. With `TFM_NS=1` the application is TF-M's non-secure image (below); tfw-boot does not run under TF-M | CMSIS header (`*_BASE_NS`); the factory TZEN from [`../development/bench/stm32h573i-dk.md`](../development/bench/stm32h573i-dk.md) |
| Memory map | tfw-boot 32 KiB at `0x08000000`; the application slot 128 KiB at `0x08008000`; the platform block in bank 1's last sector, 8 KiB at `0x080FE000`; the application's EEPROM in bank 2's last sector, 8 KiB at `0x081FE000`; `.data`, `.bss`, the stack, the reset marker and the handoff block in SRAM1, the handoff block at its top. With `TFM_NS=1` the application region starts at TF-M's non-secure code start and RAM_BASE and RAM_END are TF-M's non-secure data, the four values `make tfm-ns-image` passes (`TFM_NS_CODE_START`, `TFM_NS_CODE_SIZE`, `TFM_NS_DATA_START`, `TFM_NS_DATA_SIZE`); the platform block moves to `0x081FC000`, and there is no tfw-boot slot or boot trailer | `boards/stm32h573i-dk/profile.mk`, `board_profile.h`; sector size from the CMSIS header |
| Clock | the HSI, 64 MHz, with its divider HSIDIV forced to 1 and every bus prescaler at 1, so `TFW_CM_CPU_HZ` is 64 MHz. Three flash wait states, the VOS3 table's for 64 MHz, written before the divider | HAL: `stm32h5xx_hal_rcc.c` (the reset clock), `stm32h5xx_ll_utils.c` (the VOS3 latency table); CMSIS `system_stm32h5xx.c` (`SystemInit` clears HSIDIV) |
| Clock under TF-M | **not run on the board**. With `TFM_NS=1` the clock is the one TF-M's BL2 leaves, PLL1 at 240 MHz on every bus, so `TFW_CM_CPU_HZ` is 240 MHz. The image writes no clock, power or wait-state field, only the flash's programming delay, `WRHIGHFREQ` 2. The console, SysTick, timer, MDIO and ADC divisors follow the clock; where this page gives one as a number, it is the 64 MHz one unless it says otherwise. The I2C timing is for 64 MHz only, so `I2C=1` does not build with `TFM_NS=1` | [The bus clock TF-M leaves](../ethernet-transport/engineering.md#the-bus-clock-tf-m-leaves); `src/hal/cortex-m/stm32h5/hal_clock_tfm.c`, host-tested by `src/hal/cortex-m/stm32h5/test/test_h5_hal_clock_tfm.c` |
| Console divisor | USART1's kernel clock at reset is PCLK2, so BRR is 64 MHz over the rate: 556 at 115200 baud | HAL: `stm32h5xx_hal_rcc.c`; `tfw_h5_usart_brr` in `src/hal/cortex-m/stm32h5/h5_calc.h` |
| Console interrupt | USART1 is interrupt 58 (`TFW_H5_USART1_IRQ`, `src/hal/cortex-m/stm32h5/soc_regs.h`); the shared Cortex-M vector table holds 80 external interrupts (`TFW_CM_IRQ_COUNT`, `src/hal/cortex-m/hal_early.c`) | CMSIS header: `USART1_IRQn` |
| Watchdog | the IWDG on the LSI, 32 kHz typical, a 4 s period (prescaler /32, reload 3999). It cannot be stopped once started, so an image's reset handler pets it rather than disarming it | HAL: `stm32h5xx_hal_conf_template.h` (`LSI_VALUE`); the LSI's spread and the IWDG's state across a system reset are **not confirmed** against RM0481 |
| I2C | **verified on the board** (#535), the `make firmware BOARD=stm32h573i-dk I2C=1` image: CAPS lists `i2c`, a read at 0x50, 0x3C and 0x68 and a write at 0x50 answer NACK on the bare bus, `i2c-config 400000` is taken and the link answers after. No element was on the bus, so no ACK path ran: I2C4, SCL PB8 and SDA PB9, alternate function 6, open drain with the pull-up on, the bus ST's BSP drives. That these pins reach the Arduino header's SCL/SDA is **not confirmed** against UM3143. A polled master (`src/hal/cortex-m/stm32h5/hal_bus.c`): START, address, data, a repeated START into a read, and a software STOP on every return that reached the bus; a NACK on the address or a byte is `TFW_ERR_NACK`, a bus that stays busy or a flag that never comes is `TFW_ERR_TIMEOUT`. The kernel clock is PCLK3, 64 MHz; TIMINGR is `0x60702729` at 100 kHz and `0x10A11626` at 400 kHz, the analog filter on. Off by default (`I2C ?= 0`); the `soft:I2C=1` row builds it. SPI and 1-Wire refuse with `TFW_ERR_UNSUPPORTED`. Tested against a register model, `test/unit/test_stm32h5_i2c.c`; no element has been on the bus | BSP: `stm32h573i_discovery_bus.h` (`BUS_I2C4`, `BUS_I2C4_SCL_PIN`, `BUS_I2C4_SDA_PIN`, `BUS_I2C4_SCL_AF`, `BUS_I2C4_SDA_AF`), `stm32h573i_discovery_bus.c` (`I2C4_MspInit`, `I2C_GetTiming` and its `I2C_Charac` table, which gives both TIMINGR values for 64 MHz); CMSIS header: `I2C4_BASE_NS`, `I2C_TypeDef`, `I2C_CR1_*`, `I2C_CR2_*`, `I2C_ISR_*`, `I2C_ICR_*`, `RCC_APB3ENR_I2C4EN`, `GPIO_TypeDef`; HAL: `stm32h5xx_hal_gpio_ex.h` (`GPIO_AF6_I2C4`), `stm32h5xx_ll_rcc.h` (`LL_RCC_I2C4_CLKSOURCE_PCLK3`), `stm32h5xx_hal_i2c.c` (`I2C_IsErrorOccurred`, the STOP after a NACK), `stm32h5xx_ll_i2c.h` |
| Writing the board | **verified on the board** with pyOCD (`CM_FLASH_TOOL=pyocd CM_PROBE_TARGET=stm32h573iikxq`, pack Keil.STM32H5xx_DFP 2.3.1): `make board-record` read the whole 2 MB and its sha256 file checks; `make boot-flash` and `make flash` read back equal: the recipe halts the core before pyOCD's read-back (a running core reads back zeros). The record of that check holds no option bytes: its extra file is empty. The profile sets `CM_PROBE_TARGET := stm32h573iitx` (pack `stm32h573iitx`) and `CM_PYOCD_OB_REGS`: `make board-record BOARD=stm32h573i-dk CM_FLASH_TOOL=pyocd CM_PROBE_SERIAL=<serial>` reads the option-byte registers read-only and writes a `NAME : 0xVALUE` line for each, with `TZEN` and `PRODUCT_STATE`, to the record's `.extra.txt`, the form `make tfm-flash` reads ([the factory record](../development/bench/stm32h573i-dk.md)). STM32CubeProgrammer was not used. The STM32CubeProgrammer path: CLI (`STM32_Programmer_CLI`, ST UM2237) over the STLINK-V3EC. `make board-record BOARD=stm32h573i-dk CM_PROBE_SERIAL=<serial>` reads the whole 2 MB flash at `0x08000000` and the option bytes (`-ob displ`); `make flash` and `make boot-flash` refuse until that record exists; `make board-restore` with `BOARD_RESTORE_IMAGE=build/records/<record>.flash.bin` writes it back and compares. The recipes write no option byte. TZEN, the secure watermarks and the secure boot address may be set and set back on this development board, as step 2 of the TF-M bench run below says; every other change stays forbidden: no RDP, WRP, HDP, OTP, product state change or boot lock. Steps: [`../cortex-m/engineering.md`](../cortex-m/engineering.md#writing-a-silicon-board-record-first) | `mk/arch/cortex-m.mk`, `boards/stm32h573i-dk/profile.mk` |
| tfw-boot's flash writes | **not runnable on the board**: the board's one tfw-boot row has no OTA, so tfw-boot never writes the slot, and it writes the platform block only on a trial. The shared programming sequence (`h5_flash.c`) did run from the application, in the EEPROM row below: tfw-boot writes the slot and the platform block through the flash interface's Non-secure registers. It unlocks with `FLASH_KEY1` then `FLASH_KEY2` in NSKEYR. It programs a quad-word (16 bytes) at a time with PG. It erases one 8 KiB sector with SER, SNB and STRT, plus BKSEL for bank 2. It waits on BSY, WBNE and DBNE in NSSR, and clears NSSR's error flags 17 to 23 and EOP through NSCCR. A write that matches the flash is skipped. One whose quad-words are all erased is programmed only. Any other rewrites each 8 KiB sector it touches through a RAM copy, then reads the whole sector back against the copy. The four stores of each quad-word run with PRIMASK set, saved and put back, so tfw-boot stays masked and the application's EEPROM writes (below) are not split by SysTick or USART1. The offsets, bits and keys are **not confirmed** against RM0481 | CMSIS header: `FLASH_TypeDef`, `FLASH_SR_*`, `FLASH_CR_*`, `FLASH_CCR_*`; HAL: `stm32h5xx_hal_flash.h` (`FLASH_KEY1`, `FLASH_KEY2`). The sequences follow the HAL's `FLASH_Program_QuadWord`, `FLASH_Erase_Sector` and `FLASH_WaitForLastOperation`, **not confirmed** at the pinned commit; `boot/hal/cortex-m/stm32h5/h5_flash.c`, tested by `test/unit/boot/test_boot_stm32h5_flash.c` |
| EEPROM | **verified on the board** (#535): write and read at 0x140 (8 bytes) and 0x2138 (the last 8); a 2-byte write at 0x144 over programmed bytes reads back with its neighbours kept (the sector rewrite); the values survive a reset and are in flash at 0x081FE000 and 0x081FFFF8; writes at 0x000 and 0x13F are refused as platform-reserved, 0x213C with 5 bytes and 0x2140 as out of range, more than 8 bytes as outside 1..8; a read at 0x000 returns the platform block: `TFW_EEPROM_SIZE` 0x2140. Addresses 0x000 to 0x13F are tfw-boot's span, read from the platform block; a write there is `TFW_ERR_RANGE` except the OTA confirm request, which keeps the generic Cortex-M store into the platform block's RAM alias, so a confirm does not reach flash. Addresses 0x140 to 0x213F are the user sector, the 8 KiB at `0x081FE000` (bank 2's last sector), written through the application's one flash write, `src/hal/cortex-m/stm32h5/ee_flash.c`, which refuses any span outside the user sector and runs the programming sequence above (`h5_flash.c`). tfw-boot's flash-interface driver, `boot_flash.c`, stays boot-only: no application links it (`scripts/test_stm32h5_boot_only_flash.py`). It is in bank 2 so its erase is read-while-write: the application keeps fetching from bank 1 and SysTick keeps counting, where an erase in bank 1 would stall every fetch and lose the stall's ticks. Power loss: a write that must change a programmed quad-word rewrites the whole sector, so a reset between its erase and the last restored quad-word loses every value in the user sector, not only the one written; a rewrite that does not read back whole is `TFW_ERR_INTERNAL` | `boards/stm32h573i-dk/board_profile.h` (`TFW_CM_USER_EE_BASE`, `TFW_CM_USER_EE_SIZE`); `src/hal/cortex-m/stm32h5/hal_eeprom.c`, host-tested by `test/unit/test_stm32h5_eeprom.c` |
| PWM | **verified on the board** (#535), measured on the pin by `PULSE_IN`, no jumper: duty 128 on D6 high 502 µs and low 498 µs, duty 64 high 251 µs, duty 192 on D5 high 753 µs, low 247 µs, so 999.9 Hz with 8-bit duty and the 64 MHz timer clock hold; duty 0 and 255 give no edge: TIM5, a general-purpose timer nothing else in the port drives, on the Arduino header's D6 (PH10, TIM5_CH1) and D5 (PH11, TIM5_CH2), alternate function 2. Eight-bit duty at about 1 kHz, as the AVR and the ESP32 give: ARR 254, PSC 250 from 64 MHz (999.9 Hz), PWM mode 1 with preload, so duty 0 is never high and 255 always is. The timer is set up on the first write, not at boot; a channel's pin goes to the timer on that channel's first write, and stop disables the channel and drives the pin low as an output. TIM5's clock is APB1's, 64 MHz with its prescaler at 1 | CMSIS header: `TIM5_BASE_NS`, `TIM_TypeDef`, `TIM_CR1_*`, `TIM_EGR_UG`, `TIM_CCMR1_OC1M*`/`OC1PE`/`OC2M`/`OC2PE`, `TIM_CCER_CC1E`/`CC2E`, `RCC_APB1LENR_TIM5EN`; HAL: `stm32h5xx_ll_tim.h` (`LL_TIM_OCMODE_PWM1`), `stm32h5xx_hal_gpio_ex.h` (`GPIO_AF2_TIM5`); the pins: ST's board configuration for the kit (STM32_open_pin_data, `PH10 ARD_D6 S_TIM5_CH1`, `PH11 ARD_D5 S_TIM5_CH2`). The timer clock equal to PCLK1 at prescaler 1 is **not confirmed** against RM0481. `src/hal/cortex-m/stm32h5/hal_pwm.c`, `h5_calc.h`, host-tested by `test/unit/test_stm32h5_pwm.c` |
| Pulse | **verified on the board** (#535): `PULSE_IN` and `PULSE_CAPTURE` read the PWM and tone pins above to the microsecond; a timeout of 65 ms or more is refused out of range, 50 ms is taken: `PULSE_IN` and `PULSE_CAPTURE` on any pin of the board's table, its level read from the port's input data register (IDR) as `tfw_hal_gpio_read` reads it, whatever the pin's mode; the time counted on SysTick, which counts the processor clock, 64 MHz, so 64 cycles to the microsecond. Polling, as the AVR's and the ESP32's are: an interrupt between two polls lengthens the interval it falls in | `src/hal/cortex-m/hal_pulse.c`, `src/hal/cortex-m/cm_cycles.h`, `src/hal/cortex-m/hal_tick.c` (SysTick's CLKSOURCE, the processor clock), `src/hal/cortex-m/stm32h5/hal_gpio.c`; host-tested by `test/unit/test_cm_pulse.c` |
| Tone | **verified on the board** (#535): 1000 Hz on D3 high 499 µs, 440 Hz high 1136 to 1137 µs by `PULSE_CAPTURE`; stop leaves the pin low with no edge: TIM3 channel 2 in output-compare toggle mode on the Arduino header's D3 (PB5, TIM3_CH2), alternate function 2. TIM3 is a 16-bit general-purpose timer nothing else in the port drives. The pin flips at each match, so a period is two matches; the prescaler and reload come from `tfw_h5_tone_psc_arr` (`h5_calc.h`). One tone at a time: a second start halts the counter (CEN clear), writes PSC, ARR and CCR2, reloads with UG and runs it again, so a counter past a shorter reload never wraps; stop forces the output inactive (low) and halts the counter. Pin 12 of the board's table, after A0 to A5, `TFW_TONE_PIN`. TIM3's clock is APB1's, 64 MHz with its prescaler at 1 | CMSIS header: `TIM3_BASE_NS` (APB1 + `0x0400`), `TIM_TypeDef`, `TIM_CR1_CEN`, `TIM_EGR_UG`, `TIM_CCMR1_OC2M`, `TIM_CCER_CC2E`, `RCC_APB1LENR_TIM3EN` (bit 1); HAL: `stm32h5xx_ll_tim.h` (`LL_TIM_OCMODE_TOGGLE`, `LL_TIM_OCMODE_FORCED_INACTIVE`), `stm32h5xx_hal_gpio_ex.h` (`GPIO_AF2_TIM3`, 2); the pin: Pin data, the kit's board file (`PB5.GPIO_Label=ARD_D3`, `PB5.Signal=S_TIM3_CH2`) and the GPIO modes file (PB5 `TIM3_CH2` as `GPIO_AF2_TIM3`). `src/hal/cortex-m/stm32h5/hal_tone.c`, `soc_regs.h`, host-tested by `test/unit/test_stm32h5_tone.c` |
| Instruction cache | ICACHE is off at reset and tfw-boot does not enable it, so a flash write leaves nothing stale to invalidate | ICACHE off at reset is **not confirmed** against RM0481 |

## ADC

ADC1, one polled conversion a read, on the Arduino header's six analog pins
(`src/hal/cortex-m/stm32h5/hal_adc.c`). Each source file's commit and SHA-256
is in [`../reference/README.md`](../reference/README.md).

| Pin | Header | MCU pin | ADC1 input | Source |
|---|---|---|---|---|
| 6 | A0 | PB0 | INP9 | Connector: `gpio-map`; pin table: `adc1_inp9_pb0` |
| 7 | A1 | PA4 | INP18 | Connector; pin table: `adc1_inp18_pa4` |
| 8 | A2 | PA0 | INP0 | Connector; pin table: `adc1_inp0_pa0` |
| 9 | A3 | PA5 | INP19 | Connector; pin table: `adc1_inp19_pa5` |
| 10 | A4 | PA6 | INP3 | Connector; pin table: `adc1_inp3_pa6` |
| 11 | A5 | PF12 | INP6 | Connector; pin table: `adc1_inp6_pf12` |

| | | Source |
|---|---|---|
| Kernel clock | HCLK (CCIPR5 ADCDACSEL 0), so no PLL starts and `TFW_CM_CPU_HZ` stays the core's: 64 MHz, or 240 MHz under TF-M | `stm32h5xx_ll_rcc.h` `LL_RCC_ADCDAC_CLKSOURCE_HCLK` |
| ADC clock | the kernel clock over the smallest prescaler that makes no more than 32 MHz (CCR CKMODE 0): over 2 (PRESC 1), 32 MHz, or under TF-M over 8 (PRESC 4), 30 MHz. The ADC's highest clock is in DS14121, not read, so the ADC runs no faster than it has run on the board | `stm32h5xx_ll_adc.h` `LL_ADC_CLOCK_ASYNC_DIV2`, `LL_ADC_CLOCK_ASYNC_DIV8`; `tfw_h5_adc_presc` in `src/hal/cortex-m/stm32h5/h5_calc.h` |
| Sample time | 640.5 ADC clock cycles on every channel, the longest, so a high-impedance source settles: about 20 µs a sample | `stm32h5xx_ll_adc.h` `LL_ADC_SAMPLINGTIME_640CYCLES_5` |
| Bring-up | out of deep power-down, regulator on and 20 µs waited, single-ended calibration, 4 ADC clock cycles, ADEN then ADRDY; 12 bits, right aligned, single conversion, an overrun overwrites. INP0's pin switch (OR OP0) is on | HAL: `HAL_ADC_Init`, `ADC_Enable`, `HAL_ADCEx_Calibration_Start`; `stm32h5xx_ll_adc.h` `LL_ADC_DELAY_INTERNAL_REGUL_STAB_US`, `LL_ADC_DELAY_CALIB_ENABLE_ADC_CYCLES`, `LL_ADC_EnableChannel0_GPIO` |
| Poll bound | 10 ms on the calibration, ADRDY and EOC, past each; a miss is `TFW_ERR_TIMEOUT` | the calibration's length is RM0481's, not read, so the longer bound is taken |
| Reference | VREF+ only (`TFW_ADC_REF_VCC`); VREFBUF is not wired on this port | |
| Pin mode | the pins are analog only, but the GPIO commands reach them (they check the reserved and in-use flags, not `TFW_PIN_DIGITAL`). So every read first puts the channel's pin back to analog with no pull (MODER `0b11`, PUPDR `0b00`), and an output or pull-up set before it cannot drive or bias the input | `hal_adc.c`, tested by `test/unit/test_stm32h5_adc.c` |

**Run on the board (#541), at levels the board sets
itself.** No known voltage is wired to the header on the bench, so each
channel was read with `tfwctl analog` over the ST-LINK VCOM, on the bench
image of the run below (the `I2C=1` image, CAPS `analog`), at three levels:
floating, just after `mode out` and `write 1`, and just after `write 0`. The
read puts the pin back to analog with no pull, so the driven level is the
charge left on the pin and the board's trace, read once and then gone. Counts
are 12-bit, VREF+ reference:

| Channel | Floating | After high | After low | Next read |
|---|---|---|---|---|
| A0 (INP9) | 460, 212 | 2388 | 0 | 208, 210 |
| A1 (INP18) | 664, 599 | 2546 | 0 | 603, 596 |
| A2 (INP0) | 182, 183 | 3142 | 18 | 177, 190 |
| A3 (INP19) | 645, 555 | 2521 | 19 | 555, 551 |
| A4 (INP3) | 494, 378 | 2678 | 0 | 375, 382 |
| A5 (INP6) | 570, 393 | 2677 | 0 | 396, 395 |

So on every channel the converter is up (calibration, ADRDY and EOC within
the 10 ms bound: no timeout), each channel reads its own pin (it follows the
level set on that pin), INP0's OP0 switch connects PA0, and a pin driven low
reads at or near zero. The "after high" count is a held charge, not a known
voltage, so it shows only that a high level reads high.

**Not run: a known voltage on each of A0 to A5** reading as the expected
count (no source wired on the bench). `adc-ref internal`
is refused on this build, so VREFINT cannot stand in for it. Also not
confirmed against RM0481 and DS14121: the ADC's highest clock and so the
divider; the calibration's length; that 640.5 cycles is the sample time a
header source needs. The register model in `test/unit/test_stm32h5_adc.c`
checks the order and the values written.

## tfw-boot

One tfw-boot row, `stm32h573i-dk:soft:soft:p256-soft:0:0` of `BOOT_SUPPORTED`
in `mk/boot.mk`, which `make bootloader-check` builds, in the 32 KiB region at
the base of flash. Its size, measured by `make bootloader-check` with
arm-none-eabi-gcc 14.2.1:

```
tfw-boot stm32h573i-dk flash   8756 / 32768    ram  8516 / 262144 (soft tier, p256-soft)
```

That size is of an image with the plain jump, before the hide level below.

**The hide level.** tfw-boot raises it from 1 to 2 before the application's
first instruction, through a service of ST's, and starts no application when it
does not rise ([how](../cortex-m/engineering.md#the-stm32h5s-way-to-the-application)).
It writes no option byte. With the factory's option bytes nothing is hidden
([what the level gives](../security/fuses-and-lockbits.md#the-stm32h573s-lock-check)).

| | Value | Source |
|---|---|---|
| `SBS_HDPLSR`, the level | `0x44000414`; level 1 reads `0x51`, level 2 `0x8A` | RM0481 Rev 6, 14.5.2 and Table 137; CMSIS header: `SBS_BASE_NS`, `SBS_TypeDef` |
| `SBS` clock | `RCC_APB3ENR` bit 1 | CMSIS header: `RCC_APB3ENR_SBSEN` |
| `JumpHDPLvl2` | its address is the word at `0x0BF9FB6C`; it takes the vector table's address and an MPU region's number, and returns `0xF5F5F5F5` when it refuses | RM0481 Rev 6, 7.7.1, Tables 83 and 86; CMSIS header: `NSSLIB_PFUNC_BASE`, `NSSLIB_pFunc_TypeDef` |
| MPU region 0 | `0x08008000` to `0x08027FFF`, read-only and executable, enabled by the service and left on | the register layout: `ARM-software/CMSIS_5` 5.9.0, `core_cm33.h` (`MPU_Type`) |

**No part has run it.** To confirm on a part (#1902):

- That the service is there. RM0481's Table 82 gives it to a part whose `TZEN`
  is `0xC3`, TrustZone off. With `0xB4` it is not available to user firmware.
- Whether the service needs the MPU on in `MPU_CTRL` or turns it on itself. It
  is on at the call, and no source read says which.
- That the service returns only when it has refused. tfw-boot cannot read the
  level again once the application runs.
- That the application runs with region 0 left on.

What the service does at a level other than 1 is not stated either. tfw-boot
does not call it then.

## Security facilities

| | | Source |
|---|---|---|
| TrustZone-M | yes: Armv8-M with the Security Extension | ST product page *STM32H573II*; not confirmed against DS14121 |
| ST's secure world | **STM32Trust TEE Secure Manager** (STM32TRUSTEE-SM): a PSA-compliant secure world for Armv8-M, with secure boot, cryptography, internal trusted storage, initial attestation and firmware update. **Not taken** as this project's secure world | UM3254, *Secure Manager for STM32H573xx microcontrollers*, Rev 8, August 2025; section not confirmed. Feature list also on ST's STM32TRUSTEE-SM page |
| Secure Manager access kit | X-CUBE-SEC-M-H5, distributed under export-control conditions | ST's STM32TRUSTEE-SM page |
| Certification targets | PSA Certified Level 3 and SESIP 3 are the part's targets; the SESIP guidance is UM3238 | ST product page *STM32H573II*; UM3238, *STM32H573xx STM32TrusteeSM security guidance for SESIP 3 certification*, revision not confirmed |
| Factory device certificate | **not confirmed** (the `stm32h5` row states one; no ST document was read that says so) | |
| Hardware crypto (PKA, AES, HASH) | the default image does **not offer** it (on the board CAPS reports root of trust software and ecdsa-p256-sha256 only; the port uses the soft tier). The `CRYPTO=stm32h5` tier drives the HASH and the PKA (#544); its bench results are in "Hardware crypto on the kit", below. The AES is not driven | `src/crypto/stm32h5/` |

## Hardware crypto on the kit

`make firmware BOARD=stm32h573i-dk CRYPTO=stm32h5`, on the kit (#544).
The image was not signed for the kit's tfw-boot: it was written to the
application slot alone with pyOCD (`load` at `0x08008000`) and started from the
debugger at its own vector table, after tfw-boot had run. So these rows do not
show tfw-boot starting this image. No option byte, RDP, TZEN, OTP or WRP was
written and nothing was mass-erased.

| Row | Result | Evidence |
|---|---|---|
| CAPS | **pass** | `tfwctl caps`: board id `0x43`, root of trust software (`TFW_CRYPTO_SOFTWARE`, as the tier states), algorithms `ecdsa-p256-sha256`; ping answers. `make hw-test` was not run on this image |
| PKA start (INITOK) | **pass with the HSI48 on** | with RCC_AHB2ENR's HASHEN, RNGEN and PKAEN set and PKA CR EN 1 but the RNG's bus clock alone, SR stays 0: the PKA never reaches INITOK, and every sign and verify answers from the soft code. With RCC_CR HSI48ON set and HSI48RDY up, INITOK rises at EN. The provider starts the HSI48 first (`tfw_h5_hsi48_start`); with it, after boot RCC_CR shows HSI48RDY and PKA SR INITOK 1 |
| verify (PKA ECDSA P-256) | **not run** | no command of the unprovisioned image reaches `verify_operator` or `verify_image` (the attestation commands refuse unprovisioned, OTA is off in this build), and no `make hw-test` row reaches them |
| hash (HASH SHA-256) | **not run** | the same: no command of this image reaches `tfw_crypto_sha256` unprovisioned. HASH SR read `0x00110001` and CR 0 after boot: the peripheral is clocked and idle |
| PKA error flags, poll bound | **not observed** | no PKA operation ran on the kit |

## Upstream TF-M

As ADR #15 states it ("Platforms upstream at v2.3.1"): the STM32H573I-DK is an
upstream TF-M platform at **v2.3.1**; the NUCLEO-H563ZI is not.

The secure image is TF-M Profile Medium with our DICE partition
(`src/tz/tfm`, #608), built by `make tfm-secure BOARD=stm32h573i-dk`; nothing of
it has been flashed. In that build BL2 is MCUboot and tfw-boot has no row (ADR
#15 F4); the soft-tier tfw-boot row above is the TrustZone-off image's.
Footprint, `scripts/tfm-measure.sh`:

| Partition | flash | RAM |
|---|---|---|
| the stub (tf-m-extras' example partition), ADR #15's F1 table | 580 B | 576 B |
| our DICE partition (link map, `libtfm_app_rot_partition_tfw_dice.a`) | 3624 B (3.5 KiB) | 4152 B (4.0 KiB) |

Measured on `make tfm-secure`'s tree: TF-M TF-Mv2.3.1
(0b40d7806136), `profile_medium`, BL2 on, Initial Attestation with the partition
only, MinSizeRel, arm-none-eabi-gcc 14.2.1 20241119. The link map counts our
archive only; the secure image's growth with the partition, which also counts
TF-M's attestation service and the crypto library's larger configuration, is
26668 B (26.0 KiB) of flash and 7456 B (7.2 KiB) of RAM. BL2 (MCUboot) is
49092 B (47.9 KiB) of flash and 26168 B (25.5 KiB) of RAM; BL2 and the secure
image with the partition together are 157836 B (154.1 KiB) and 78560 B
(76.7 KiB). See `docs/cortex-m/engineering.md`.

`make tfm-secure` then builds our application with the Ethernet MAC
(`ETH_MAC=1`) as TF-M's non-secure image, once the needs in the board's
`profile.mk` are found granted in TF-M's source ([what TF-M
grants](../ethernet-transport/engineering.md#what-tf-m-leaves-the-non-secure-image)).
It holds the image to 131072 B of flash and 65536 B of RAM and signs it with
the build's development key, as `TFM_WORK/tfw-ns-ETH_MAC=1/tfw_ns_signed.bin`.
No board has run this image.

## Bench run

At the #535 bench run the board ran with TrustZone off (OPTSR2 TZEN `0xC3`, the
factory state), no option byte written; the current state is the
"Security state" row above. Its factory record is taken first and kept on the
bench, not in the repository.

- **The plain build leaves the board silent.** `make boot-flash` then `make
  flash` write and read back equal, but tfw-boot has no platform block and no
  pinned key, so it halts before the application. `make cortex-m-dk-image
  BOARD=stm32h573i-dk` (`mk/arch/cortex-m-targets.mk`, with
  `cortex-m-dk-sign`) builds the signed set: tfw-boot with the bench key
  pinned, the signed application and the platform block, packed for `make
  bench-flash`; it ran on the board (the attestation row below). The plain path
  still writes no pinned key and no platform block; `make boot-flash` says so
  after its write and names `make cortex-m-dk-image`.
- **The bench image.** The QEMU integration's signer
  (`test/integration/cortex-m/cm_image.c`), built for this board with its load
  addresses on the compiler line, pins a P-256 key in tfw-boot, signs the
  application and writes the platform block, the three packed into one image
  at `0x08000000`. `make boot-flash` holds its image to the 32 KiB boot region and refuses
  a packed one; `make bench-flash BENCH_FLASH_HEX=<image>` writes it, with the
  same record check, as its boot, application and platform block (at
  `0x080FE000`), each written and read back on its own; the user EEPROM is
  left as it was. tfw-boot's P-256 check takes
  about 10 s at 64 MHz, then the application sends its boot frame.
- **The Ethernet probe (#579).** The bench image with its application built
  with `ETH_PROBE=1`: the console prints the `eth:` line, then the boot frame.
- **`make hw-test`** takes the board's row list
  (`boardImages["stm32h573i-dk"]` in `sdk/go/cmd/tfwctl/e2e_rows_test.go`), its
  pin facts (`peerBoards["stm32h573i-dk"]` in `e2e_pins_test.go`) and a reset
  through the probe (`HW_RESET='cmd:pyocd reset ...'`; the DTR of the ST-LINK
  VCOM does not reset the board). The rows that ran are in "Feature matrix: the
  hw-test rows".
- CAPS: protocol 2.0, board id 0x43, 13 pins, 8 schedule slots, max payload 64,
  root of trust software, features gpio sched analog pwm tone pulse eeprom
  attest (and i2c on the `I2C=1` image), ecdsa-p256-sha256. `SYS` gives the
  last reset as unknown, after a debugger reset too. This is by design: `tfw_cm_soc_reset_cause`
  (`src/hal/cortex-m/stm32h5/hal_soc.c`) decodes RCC_RSR through
  `tfw_h5_reset_decode` (`soc_reset.c`), which reports SFTRSTF as software
  only behind the firmware's reset-request mark; a debugger's SYSRESETREQ
  sets SFTRSTF without the mark, so it reads unknown
  (`test_a_software_reset_is_software_only_with_the_request_mark` and
  `test_a_mark_one_bit_off_the_request_is_not_the_request` in
  `test/unit/test_stm32h5_soc.c`). A pin reset alone (PINRSTF) decodes as
  external, BORRSTF as power-on and the watchdog flags as the watchdog;
  `peerBoards["stm32h573i-dk"]` expects unknown after the probe's reset.

## The lock check

`make lock-check BOARD=stm32h573i-dk CM_FLASH_TOOL=pyocd
CM_PROBE_SERIAL=<serial>` reads whether the UDS in `tfw-boot`'s region is
protected. The steps, the lock record and the limits are in
[`../security/fuses-and-lockbits.md`](../security/fuses-and-lockbits.md#the-stm32h573s-lock-check).
**No part has been read with it.** It is tested against a stand-in for pyOCD,
`scripts/fake_probe_tool.py`, by `scripts/test_lock_check.py`.

| Read | Address | Value asked for | Source |
|---|---|---|---|
| `DBGMCU_SR`, through access port 0 | `0xE00E40FC` | bit 17 clear: access port 1, the core's, is disabled. Bits 16, 1 and 0 are set in every value access port 0 can give | RM0481 Rev 6, 66.4 and 66.12.4 |
| `WRP1R_CUR` | `0x400220E8` | bit 0 clear: sectors 0 to 3 of bank 1 are write protected | RM0481 Rev 6, 7.11.35 |
| `HDP1R_CUR` | `0x400220F8` | bits 6:0 are 0 and bits 22:16 are 3: the hide area is sectors 0 to 3. The factory value is first sector 1, last sector 0, an area of no size | RM0481 Rev 6, 7.6.2 and 7.11.39 |
| the unique id, 96 bits | `0x08FFF800` | recorded, not compared | RM0481 Rev 6, 67.1 |

`profile.mk` works the sectors out from `BOOT_BASE` and `BOOT_SECTION`. The
product state that closes the debug port with a regression still possible is
Closed, `0x72` (7.6.10). TZ-Closed, `0xC6`, leaves the Non-secure debug open,
so it does not count as closed.

The port's state is read by one pyOCD session that opens no core (`-N`):

```sh
pyocd cmd -t stm32h573iitx -u <serial> -N -c "initdp" \
    -c "writeap 0 0x04 0xE00E40FC" -c "readap 0 0x0C"
```

`writeap` sets access port 0's address register and `readap` reads its data
register. The commands and the line they print are from the source of pyOCD
0.47.0.

**To confirm on a part (#1902):**

- That this session reads `DBGMCU_SR`, on an open part and on a closed one.
  RM0481 names two buses for it: 66.4 has access port 0 reach the DBGMCU over
  an APB bus, and 66.12.4 speaks of the AHB access port.
- That access port 0 asks for 32-bit accesses without being told to.
- That an open part never shows bit 17 clear for a time after a reset. The
  register's reset value has it clear.
- The two `FLASH` addresses against the CMSIS header above. They come from the
  device pack's `STM32H573.svd`.

## TF-M bench run (slice 9)

Not run: no TF-M image has been written to the board.
The run is the commands below, in this order. `<serial>` is the kit's ST-LINK serial, `<port>` its console.

**This BL2 is a development build.** It runs without the write protection
(WRP) and the hide protection (HDP) of its own flash: nothing stops the secure
world from writing BL2's pages, or from reading them after BL2 has handed over.
TF-M's own build programs both on the first boot; `scripts/tfm-build.sh`
builds this board's to program no option byte
(`src/tz/tfm/bl2_no_option_bytes.h`). It is never for a shipped board.

1. **The board record.** `make board-record BOARD=stm32h573i-dk
   CM_FLASH_TOOL=pyocd CM_PROBE_SERIAL=<serial>` reads the whole flash into
   `build/records/` and the option-byte registers into the record's
   `.extra.txt`, with `TZEN`, `PRODUCT_STATE` and `SECBOOTR_CUR` as
   `NAME : 0xVALUE` lines, the form `make tfm-flash` reads; it writes nothing.
2. **TZEN, the secure boot address and the secure watermarks.** These may be
   set on this development board, by hand: no file here carries a command for
   the write. Each is read and recorded first (step 1), and set back from the
   record at the end of the run. While TZEN is off `SECBOOTR_CUR` reads 0, so
   the record to set SECBOOTADD back from is one taken after TZEN is on and
   before SECBOOTADD is changed.

   | Option byte | Set it to | In the record |
   |---|---|---|
   | TZEN | on | `TZEN : 0xB4` (`0xC3` is off, as delivered) |
   | SECBOOTADD | 0xC0100, BL2's start at 0x0C010000 | `SECBOOTR_CUR : 0x0C0100C3` (0x0C0000C3 as delivered) |
   | Secure watermark, bank 1 | start page 0, end page 0x43 | `SECWM1R_CUR : 0x00430000` |
   | Secure watermark, bank 2 | no secure page: start page 0x7F, end page 0 | `SECWM2R_CUR : 0x0000007F` |

   BL2 checks all four and stops at one that differs; it sets none of them.
   Bank 1 is secure to the end of the secure image's slot: `make tfm-layout`
   puts the non-secure slot after it, at offset 0x88000 of the flash, and a
   page is 8 KiB (0x88000 / 0x2000 = 0x44 pages). The secure slot ends in
   bank 1, so BL2 wants bank 2 without a secure page, that is a start above
   its end. As delivered both banks read 0 to 0x7F, which does not pass.

   No other option byte changes: SECBOOT_LOCK, the boot address's lock in the
   low byte of `SECBOOTR_CUR`, is never set, and there is no WRP, HDP, RDP,
   product state change, OTP or fuse. BL2 also checks SWAP_BANK, BOOT_UBE,
   SRAM2_RST and SRAM2_ECC, which are not among the four: if the board's
   values do not pass, the run stops there.

   Then step 1 again: `make tfm-flash` reads TZEN and `SECBOOTR_CUR` from the
   newest record and refuses while either is not what this step sets.
3. **The secure image.** `make tfm-secure-dev BOARD=stm32h573i-dk
   TFM_WORK=<dir>` builds BL2 (MCUboot) and TF-M v2.3.1 with our DICE
   partition on fixed test inputs: a development image, never for a shipped
   board, and the one whose DeviceID key the host can derive for step 6. `make
   tfm-secure` builds the same without the test inputs and without TF-M's dummy
   provisioning data, and it and `make tfm-image-set` refuse an image that still
   holds any
   ([why](../manifest-device-layers/engineering.md#mcuboots-measurements-under-tf-m)).
   The hashes of the signing keys BL2 trusts are part of that data, so they are
   written when the board is provisioned.
4. **The firmware.** `make tfm-ns-image BOARD=stm32h573i-dk TFM_WORK=<dir>`
   reads the non-secure code and data region from the TF-M build
   (`scripts/tfm-ns-layout.sh`), links our application there with
   `TFM_NS=1`, and signs it with TF-M's development non-secure key
   (`scripts/tfm-ns-sign.sh`) to `TFM_WORK/tfw-ns/tfw_ns_signed.bin`;
   `make tfm-image-set BOARD=stm32h573i-dk TFM_WORK=<dir>
   TFM_NS_IMAGE=<signed image>`, with step 3's `<dir>`, gathers BL2, the secure
   image and it with their addresses from the build's `flash_layout.h`
   (`scripts/tfm-flash-layout.sh`) and their SHA-256 list. The layout also
   carries `BL2_SETS_OB`, 1 when the file of BL2 that programs option bytes
   was compiled with `TFM_ENABLE_SET_OB` (read from the build's compile
   commands), that is when BL2 programs option bytes on its first boot, and 0
   otherwise: 0 for this board's build. `BL2_PROTECTED` is 1 only when BL2
   was compiled to start with WRP and HDP on its own pages, and 0 when it was
   not or the build left no record. This board's build gives 0: a development
   BL2, never for a shipped board, and `make tfm-secure-dev`,
   `make tfm-image-set` and `make tfm-flash` each print a `DEVELOPMENT BL2`
   line. CI's tfm-secure job runs the same
   layout (`make tfm-layout`) on the v2.3.1 checkout and shows it in its
   summary; it fails when the build's `BL2_SETS_OB` is not the
   `TFM_BL2_SETS_OB` this board's `profile.mk` expects at the pin.
5. **The write.** `make tfm-flash BOARD=stm32h573i-dk TFM_WORK=<dir>
   CM_FLASH_TOOL=pyocd CM_PROBE_SERIAL=<serial>`, with the same `<dir>` and
   step 1's tool, whose record it reads,
   copies the set into a directory of its own, checks the copy, writes the
   three from it and reads each back. It refuses without a whole record,
   when the record does not show TZEN on, when the copy does not match its
   list (not one build) or its `layout.env` fails the layout check, when
   the set's BL2 programs option bytes on its first boot (`BL2_SETS_OB` not
   0), or when bits 31 to 8 of the record's `SECBOOTR_CUR` are not that BL2's
   address (step 2); the low byte, the lock, is not compared. It does not
   check the watermarks. It writes no option byte, RDP, watermark, OTP or key.
6. **The wire.** `make hw-test BOARD=stm32h573i-dk PORT=<port>
   CM_PROBE_SERIAL=<serial> HW_TFM=1 DEVICEID=<hex X||Y>
   APP_REFERENCE=<hex 32 bytes> [CRI_DIGEST=<hex 32 bytes>]` runs the tfwctl
   rows a TF-M image answers
   ([a TF-M board](../development/hardware-enrollment.md#a-tf-m-board)), then
   `xkms/e2e/tfm_wire_test.go`: `ATTEST`, `ATTEST_CERT` and `ATTEST_CSR` over
   the wire, and the enrolment through device-attest-01 accepted by go-xkms.
   `HW_TFM=1` needs `DEVICEID` and `APP_REFERENCE`, and refuses to start
   without either:
   - `DEVICEID` is the board's 64-byte DeviceID public key, 128 hex digits.
     The board sends its alias certificate alone, and that key signs it
     without being in it, so the run cannot take the key from the wire. Step
     3's development image has the key `make tfm-smoke-expected` derives on
     the host, `TFW_DICE_SMOKE_DEVICEID_PUB` in the header it names.
   - `APP_REFERENCE` is the approved image's reference, read over serial as
     for `make hw-enroll`
     ([the application reference](../development/hardware-enrollment.md#the-application-reference)).
     It is the hash of step 4's signed image, which `make tfm-image-expected
     TFM_SIGNED=<signed image>` reads: the last 32 bytes of
     `TFW_DICE_SMOKE_ATTEST_HEAD` in the header it names.
   - `CRI_DIGEST` is optional and adds the two rows that check the request's
     signature over that digest: `TFW_DICE_SMOKE_CRI_DIGEST` in the same
     header, for the development image.

What the run shows and what it does not:

- **Development evidence, not DICE layer 0 (plan Q6).** The part has no DICE
  engine in ROM; the chain starts at BL2 in flash, so the relying party admits
  it as not secure, and nothing from this board is production evidence.
- **BL2 runs TF-M's test keys (plan Q8, open).** Nothing is provisioned; which
  keys a production board carries is the owner's question.

## Feature matrix

One line per `docs/SPEC.md` row that names this board; each claim is
verified (evidence), fails (what, and whether it is open) or owner (a write
only the owner makes: option bytes or provisioning).

**`stm32h5`**

- Board as data, board id 0x43: verified (#535), CAPS board id 0x43.
- HSI 64 MHz clock: timer ratio only (#535); the absolute frequency is
  pending a scope or counter. The PWM period (999.9 Hz) and the tone pitch were
  measured on the pins by `PULSE_CAPTURE`, which counts SysTick cycles and
  converts them with the assumed `TFW_CM_CPU_HZ`. The timers and SysTick all
  run from HSI, so an error in HSI scales the signal and its measurement alike:
  the run shows the timers' dividers are right relative to the core clock, not
  that the core clock is 64 MHz.
- ST-LINK console on USART1, 115200: verified (#535), boot frame, CAPS,
  `ping`.
- Watchdog: verified only in that the image runs for minutes without a reset;
  the 4 s period is not measured.
- GPIO: verified (#535), pin levels read through `PULSE_IN` and `read`.
- ADC, A0 to A5: verified (#541) at levels the board sets itself (a pin
  driven low reads 0 to 19 counts, driven high reads high); a known voltage is
  not run, none wired.
- tfw-boot's flash writes: not runnable, no OTA row for this board; the shared
  sequence ran from the application's EEPROM.
- Cortex-M33 with TrustZone: TF-M's non-secure build (`TFM_NS=1`) is built
  on the host, not run on the board; TZEN, the secure boot address and the
  secure watermarks may be set and set back on this development board
  ("TF-M bench run", step 2).
- Hardware crypto: the default image is the soft tier (CAPS offers it only);
  the `CRYPTO=stm32h5` tier drives the HASH and the PKA (#544) and is built in
  CI (#596).
- ST Secure Manager: not taken
  ([`../multi-arch/adr-mcu-dice-attestation.md`](../multi-arch/adr-mcu-dice-attestation.md));
  the secure world is upstream TF-M Profile Medium with our DICE layer as an
  Application RoT partition (ADR #15 (b1)), not our own
  TrustZone-M firmware.
- Factory device certificate: not the identity root (the same ADR); whether
  the part carries one is a hardware fact, owner (provisioning writes).
- Ethernet PHY and link: verified, the
  `ETH_PROBE=1` image's boot line `eth: phy addr=0 id=0007:C131 link=up`
  (a LAN8742A at MDIO address 0, link up; #579).
- Ethernet frames: verified, the `ETH_MAC=1` image: a whole DHCP exchange sent
  and received through the MAC and DMA (#581).
- DHCP: verified, the same image's console line `eth: dhcp bound` with its
  address (#581).
- IP stack: lwIP 2.2.1, NO_SYS, vendored unmodified (`third_party/lwip`).
- tfw-wire over TCP: to re-run on the outbound transport, in which the image
  dials its network block's endpoint and listens on nothing. Verified only on
  an inbound listener the image no longer has (`make hw-test
  BOARD=stm32h573i-dk PORT=tcp:<board>:21574`, #582). The link is
  `src/hal/cortex-m/stm32h5/hal_eth_wire.c` over `hal_eth_wire_tcp.c`,
  host-tested by `test/unit/test_h5_eth_wire.c`.
  The P4's row set on that listener:
  - pass: `Ping`, `PingAfterAMalformedBurst`, `Caps`, `Sys` (after a fresh
    boot), `Pin`, `Write`, `Timer`, `EEPROM`, `Analog`, `PWM`, `PulseIn`,
    `Tone`, `AppIsAnUnknownCommandWithoutAnApplication`,
    `AttestCSRReportsADeviceThatCannotIssueOne`,
    `ElementWithoutTheCapsBitIsRefusedAsUnsupported`,
    `SoftwareTierStillCannotIssueACertificate`, the I2C, SPI and 1-Wire
    refusals, `RefusesTheAuthSessionItsCapsLacks`,
    `RefusesAttestCSRItsCapsLacks`.
  - fails, as on the P4: `PingDeliversTheBootEventWithNoBootWait`, a `tcp:`
    connect resets nothing, so no boot event; `Sys` after the malformed-burst
    row counts that row's framer format errors.
  - not runnable on this image: `I2CConfig` (I2C off by default),
    `OTAInfo` and `SoftTierOTAActivateWithoutOTAAuthIsAuthRequired` (no OTA
    stager, `OTA_STATUS` unknown).
- Building and writing the `ETH_MAC=1` image: `make BOARD=stm32h573i-dk
  ETH_MAC=1 cortex-m-dk-image`, then `boot.bin`, `app.bin` and `platform.bin`
  with `pyocd load -t stm32h573iikx -e sector --format bin` at the `addrs.env`
  addresses: verified (#584). Write the three together: each build signs with a
  fresh key that only its own `boot.bin` and `platform.bin` carry, so tfw-boot
  refuses an `app.bin` from another build (a status-only event, status 14,
  `TFW_ERR_CRYPTO`, and no BOOT event). The packed `bench.hex` carries one
  start-address record, as pyOCD requires; loading it has not run on the board.
  - PHY ID and link (#579): this image prints no `eth: phy` line when it finds
    a PHY. With the core halted, MDIO reads through MACMDIOAR/MACMDIODR at PHY
    address 0 (`pyocd cmd -c halt -c write32 … -c read32 …`, then `go`) give
    the PHYID1, PHYID2 and link bit of the `ETH_PROBE=1` line above.
- The hw-test form for the outbound transport: `make
  hw-test BOARD=stm32h573i-dk PORT=tcp-listen:<host-port>`. The host
  listens on `<host-port>` (all interfaces; `<host>:<port>` binds one) and
  accepts the connection the board dials to the endpoint in its network
  block, so the block's peer and port must name the bench host and
  `<host-port>`. Each row opens a new listener and waits for the board's
  redial (at most 16 s after the last connection ended). With `HW_RESET`
  set, the listener opens before the reset, so the rebooted board's first
  dial is accepted. A `tcp-listen:` run selects the same rows as a `tcp:`
  run (no boot-event row). Host-tested by `sdk/go/internal/peer` and
  `TestTheDKRowsRunOverTheDevicesOutboundConnection` (tfwsim); not verified
  on the board (below). A changed network block applies at the next dial: the
  netif is reconciled with the block first (address, DHCP, MAC), and the
  lwIP and DHCP timers run while a signature is computed (#584).
- The outbound-transport image on the board (#584):
  - No network block: verified, the BOOT event, then the console line `eth: not
    provisioned`; the UART is served.
  - Network block: written over the UART with `tfwctl netcfg set
    --mac 00:00:00:00:00:00 --dhcp --endpoint <host>:<host-port>`; then
    `eth: dhcp bound`, verified (#581). The image prints no PHY, link or dial
    line.
  - tfw-wire over TCP, outbound (#582, #584): not verified. The rows need a
    listener at an address the board can reach, and the one attempt had none:
    each row failed with `no connection from the board: accept ... i/o
    timeout`, which says nothing of the firmware.
- Enrolling over Ethernet: CAPS and the attestation refusals verified over
  TCP (above); attestation itself is owner (provisioning).

**`cortex-m`**

- Written through one debug-probe tool, record first, refusal without it:
  verified with pyOCD (#535); STM32CubeProgrammer, the tool the row names,
  was not used.
- tfw-boot verifies a P-256 signature in software and boots the firmware:
  verified, the bench image (above).
- A boot of the plain image without a provisioning step: fails, tfw-boot
  halts silently. `make cortex-m-dk-image` builds the signed set with the
  bench key (run on the board); the plain `make boot-flash` and `make flash` path writes no key
  and no platform block, and `make boot-flash` names that target after its write.
- `make hw-test` on the board: runs; `boardImages` and
  `peerBoards` carry `stm32h573i-dk` (`sdk/go/cmd/tfwctl/e2e_rows_test.go`,
  `e2e_pins_test.go`) and the reset is the probe's (`HW_RESET`); the rows in
  "Feature matrix: the hw-test rows" ran that way.
- No option-byte, protection, lock, OTP or fuse operation: verified, none run.

**`ota`**

- Signed OTA on the Cortex-M33 (MCUboot, TF-M, PSA Firmware Update): not
  runnable, the board's tfw-boot row has no OTA; the TF-M path is built on the host
  (`TFM_NS=1`) and not run on the board.

## What this page bears on

- **ADR #15 open question 2** (vendor secure worlds): closed; the Secure
  Manager (UM3254, export-controlled access kit) is not taken
  ([`../multi-arch/adr-mcu-dice-attestation.md`](../multi-arch/adr-mcu-dice-attestation.md)).
- **ADR #15 open question 1**: the upstream TF-M platform is this board, not
  the NUCLEO-H563ZI.
- **The `stm32h5` row's "enrolling over Ethernet"**: this board has Ethernet on
  board, so no W5x00 module is needed for it. With no hardware TCP/IP stack,
  an IP stack runs on the MCU: the `ETH_MAC=1` image builds lwIP 2.2.1, and the
  choice is still the Ethernet ADR's open question 1
  ([`../multi-arch/adr-stm32h5-ethernet.md`](../multi-arch/adr-stm32h5-ethernet.md)).

## Owner question

**The whole-sector rewrite.** A quad-word on this part is programmed once
between erases, and the smallest erase is an 8 KiB sector. So a write over
programmed bytes copies the sector to RAM, erases it and programs it back. A
reset inside that window loses the sector's other bytes. Two writes hit it:

- the platform block, one sector, rewritten whenever a field already written
  changes;
- an OTA page (256 bytes) over an older image, which rewrites its sector once
  per page: 32 erases of each sector per update.

The rewrite stands until the owner rules on it. The alternatives are a second
sector for the platform block written alternately, and an OTA writer that
erases a sector once and then programs it page by page.

## Feature matrix: the hw-test rows

The rows ran on the board (#543), on the bench image's `I2C=1` build unless the
row says otherwise, each from a probe reset. The command for one row: `make
hw-test BOARD=stm32h573i-dk PORT=<vcom> HW_RESET='cmd:pyocd reset
-t stm32h573iitx -u <probe serial>' HW_TEST_RUN='^TestFirmware<Row>$'`; without
`HW_TEST_RUN` it runs the whole list. The `HW_RESET` above replaces the default
reset where STM32CubeProgrammer is not installed. The board's first byte comes
about 16 s after the reset starts (tfw-boot's software P-256 check), so the
seam gives it 30 s (`Target.Bound`, `sdk/go/internal/peer`).

- `TestFirmwarePing`: verified.
- `TestFirmwarePingDeliversTheBootEventWithNoBootWait`: verified.
- `TestFirmwarePingAfterAMalformedBurst`: verified.
- `TestFirmwareCaps`: verified (board id 0x43, the board's CAPS features).
- `TestFirmwareSys`: verified (reset cause unknown, as `peerBoards` expects).
- `TestFirmwarePin`: verified.
- `TestFirmwareWrite`: verified.
- `TestFirmwareTimer`: verified.
- `TestFirmwareEEPROM`: verified.
- `TestFirmwareAnalog`: verified (the refusal on the LED pin, LD2).
- `TestFirmwarePWM`: verified (D6, TIM5_CH1).
- `TestFirmwarePulseIn`: verified (D5).
- `TestFirmwareTone`: verified (D3, TIM3).
- `TestFirmwareRefusesSPIItsCapsLacks`: verified.
- `TestFirmwareRefusesOneWireItsCapsLacks`: verified.
- `TestFirmwareAttestRefusedUnprovisioned`: **verified** (#570)
  on the unprovisioned boot; held from the bench boot's list. The bench boot,
  `cm_image`'s `boot.bin`, carries a UDS, so there the soft tier is provisioned
  and `attest` signs, the row's precondition does not hold and it fails.
  `attest` on that image answers with evidence in 27.7 s (`tfwctl -timeout 60s
  <vcom> attest <nonce>`), almost all of it software P-256 at 64 MHz, so the hw
  suite's attest timeout on this board is 45 s (`attestTimeout` in
  `e2e_rows_test.go`), 5 s elsewhere. To run the row, build the signed set with
  `make cortex-m-dk-image BOARD=stm32h573i-dk`: the default build, signed by
  `cm_image` with the board's load addresses, into
  `build/integration/stm32h573i-dk/bench/`.
  There `bench-unprovisioned.hex` packs `boot-unprovisioned.bin`, `app.bin`
  and `platform.bin` at the addresses in `addrs.env`, and `bench.hex` the
  same with `boot.bin`, the bench boot. Write the first with `make
  bench-flash BOARD=stm32h573i-dk CM_PROBE_SERIAL=<serial>
  BENCH_FLASH_HEX=<bench>/bench-unprovisioned.hex`
  (the packed HEX carries one start-address record, so it loads directly;
  the three blobs with `pyocd load -t stm32h573iikxq -e sector` also work), and
  run the row by name. On that boot `attest` is refused, "device has no
  provisioned identity": no UDS, so no CDI. Send a command only after the boot
  frame: the board does not read the UART before it, and a `caps` sent at the
  reset gets no reply.
- `TestFirmwareRefusesI2CItsCapsLacks`: **verified** on the default image,
  built with no `I2C=1` and signed by `cm_image` as the bench image is. On the
  `I2C=1` build it fails by design (`this row needs a peer without CAPS feature
  i2c`).
- `TestFirmwareI2C`, `TestFirmwareI2CConfig`: verified,
  `HW_TEST_RUN='^TestFirmware(I2C|I2CConfig)$'`. They need the `I2C=1` image on
  the board.

## What is not verified

Apart from the hw-test rows above, the bench run (#535) checked the console, the timers' clock ratio to
SysTick (the absolute 64 MHz is pending a scope or counter), the PWM, the tone, the pulse timing, the EEPROM, the I2C NACK path and the ADC on A0 to A5 at
levels the board sets itself (see the ADC section); not a known voltage on the
ADC (none wired), the watchdog's period or tfw-boot's own flash writes. Of the
`CRYPTO=stm32h5` image only CAPS and the PKA start have run on the board
("Hardware crypto on the kit"). The port's register
values are ST's source code, not RM0481. The rest of the
ST-sourced values above are from indexed summaries of UM3143 and UM3254, not
from the documents.

The tone ran on the board (#535), its pitch measured on the pin by
`PULSE_CAPTURE`, so TIM3 counts at the core clock's rate (SysTick's, from the
same HSI; the absolute 64 MHz is not measured). Not settled by the bench run:

- That UG with CEN clear loads PSC and ARR and zeroes CNT without a stray
  toggle of the output, and that the first toggle after a retarget comes one
  full half-period later.
- That forcing OC2M to inactive drives PB5 low at once while CC2E stays set.
- That PB5 reaches the Arduino header's D3 with no solder bridge or jumper
  to set: the board file names the label, not the kit's wiring; UM3143's
  solder-bridge table has not been read.
- The pitch measured with a scope or counter, not the board's own SysTick:
  not done.
