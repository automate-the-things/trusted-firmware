# Ethernet transport — engineering

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

## Requirements

One line per requirement of the row in [`docs/SPEC.md`](../SPEC.md)
(`ethernet-transport`) and of this file's invariants (marked *inv*). Every
requirement a host build or host test can close is done. Each one still open
needs a board, go-trusted-platform or an owner decision ([Remaining
slices](#remaining-slices)). The clause table
[below](#acceptance-clauses-row-ethernet-transport-431)
says the same with the bench runs beside it.

| Requirement | Status | Code | Test |
|---|---|---|---|
| A device reaches the network, enrols (device-attest-01, through go-trusted-platform) and attests without a serial host | partial: done on `tfwsim` over TCP; no board has enrolled over Ethernet | `src/proto/link_eth.c`, `src/net/w5x00.c` | `sdk/go/cmd/tfwctl/e2e_ethernet_test.go` `TestEthernetDeviceAttestsOverTCP`, `TestEthernetDeviceSignsTheCSRDigestOverTCP`; the board run: slices 1 and 2 |
| The controller's TCP/IP stack carries the existing frames unchanged over a TCP connection the device opens | done | `src/proto/link_eth.c`, `src/net/w5x00.c` | `test/unit/test_link_eth.c` `test_a_frame_over_ethernet_is_answered_over_ethernet`; `e2e_ethernet_test.go` `TestEthernetDeviceAnswersCapsOverTCP` |
| Frames, command ids and wire vectors do not change | done | `src/proto/frame.c`, `src/proto/transport.c` (one framer for both links) | `e2e_ethernet_test.go` `TestEthernetAndSerialAreAnsweredSideBySide` |
| The Ethernet link accepts only `CAPS`, `APP_INFO`, the three attestation reads, the OTA staging ids 0x68–0x6B (OTA ADR decision 8) and 0x6D–0x6F; an authorization is held only by its connection | done | the allow-list table `tfw_link_eth_allows` in `src/proto/link_eth.h`, checked by `src/proto/link_eth.c` (and by `src/hal/cortex-m/stm32h5/hal_eth_wire.c`); `tfw_link_new_conn` (`include/tfw/link.h`) in `src/proto/transport.c` | `test_link_eth.c` `test_ethernet_admits_the_enrolment_attestation_and_ota_commands_and_nothing_else`, `test_every_id_off_the_list_is_answered_unknown_over_ethernet`; `test_ota_hold_link.c` `test_an_ota_auth_holds_nothing_past_255_reconnects`; `e2e_ethernet_test.go` `TestEthernetDeviceRefusesWhatIsNotOnTheAllowList`, `TestEthernetDeviceAdmitsOTAControlButNotAuthOverTCP`; `e2e_links_test.go` `TestE2ELinksOTAControlState` |
| Provisioning and the capabilities stay on serial, which the host SDK keeps | done | `src/proto/link_eth.c` (only Ethernet frames go through `tfw_link_eth_allows`, `src/proto/link_eth.h`) | `test_link_eth.c` `test_serial_admits_every_command`, `test_events_go_to_serial_only`; `e2e_ethernet_test.go` `TestEthernetNetworkBlockReadsBackOverSerial` |
| One driver file per controller, chosen by the board profile, over the HAL's SPI | done | `src/net/w5100.c`, `src/net/w5500.c`; `ETH_CHIP` in the `profile.mk` of `boards/atmega2560`, `boards/atmega328p` and `boards/rp2350-pico2w`, checked by `mk/firmware.mk` | `test/unit/test_w5x00.c` `test_start_refuses_the_other_chip_and_never_writes_to_it` (built as `test_w5100` and `test_w5500`); `scripts/test_board_rows.py` `test_every_avr_ethernet_row_links_its_shields_driver`; `scripts/test_rp2350_rows_mk.py` `test_the_ethernet_rows_link_the_w5x00_link_and_the_pl022` |
| No IP stack, TLS or ACME client of ours on the device | done (an absence: the Ethernet objects are `LINK_SRCS` in `mk/firmware.mk`, the controller's sockets only) | `include/tfw/eth.h`, `src/net/w5x00.c` | `scripts/test_board_rows.py` `test_every_avr_ethernet_row_links_its_shields_driver`, `test_every_avr_row_without_ethernet_links_no_network_driver`, `test_a_vendored_source_is_compared_too`; `test_w5x00.c` `test_send_puts_each_reply_on_the_wire` |
| The device's evidence is signed and nonce-bound end to end | done | `src/caps/attest.c`, `src/caps/csr.c` | `e2e_ethernet_test.go` `TestEthernetDeviceAttestsOverTCP`, `TestEthernetDeviceSignsTheCSRDigestOverTCP` |
| Address, MAC and endpoint are configuration, never hardcoded in `src/` | done | `src/net/netcfg.c`, `sdk/go/netcfg.go` | `test_link_eth.c` `test_every_field_the_controller_is_given_comes_from_the_block`, `test_the_block_from_eeprom_is_what_the_controller_is_given`; `sdk/go/cmd/tfwctl/e2e_netcfg_test.go` `TestE2ENetcfgSetPointsTheDeviceAtTheWrittenEndpoint` |
| Static addresses until DHCP; a DHCP block is leased by the RFC 2131 client linked with `DHCP=1`, off by default | done | `src/net/dhcp_none.c`, `src/net/dhcp.c`; `DHCP ?= 0` in `mk/firmware.mk` | `test_link_eth.c` `test_a_block_asking_for_dhcp_stays_down_without_the_client` |
| The client probes the offered address | done | `src/net/dhcp.c` | `test/unit/test_dhcp.c` `test_an_ack_probes_the_address_from_no_address_before_taking_it`, `test_an_address_in_use_is_declined_and_asked_for_again_after_10_s` |
| It renews at T1 and T2 beside the connection | done | `src/net/dhcp.c`, `src/proto/link_eth.c` | `test_dhcp.c` `test_at_t1_the_lease_is_renewed_beside_the_connection`, `test_at_t2_any_server_may_rebind_the_lease`; `test/unit/test_link_dhcp.c` `test_at_t1_the_link_renews_beside_its_connection_and_keeps_its_address` |
| `tfwctl netcfg set --dhcp` writes a DHCP block and refuses `--ip`, `--mask`, `--gateway` beside it | done | `sdk/go/cmd/tfwctl/netcfg.go` | `sdk/go/cmd/tfwctl/netcfg_test.go` `TestNetcfgSetDHCPWritesTheFlagAndNoAddress`, `TestNetcfgSetDHCPRefusesAStaticAddressBesideIt`; `e2e_netcfg_test.go` `TestE2ENetcfgSetDHCPRoundTripsThroughTheDevice` |
| `tfwprov --bake-netblock --dhcp` does the same | done | `sdk/go/cmd/tfwprov/netblock.go` | `sdk/go/cmd/tfwprov/netblock_test.go` `TestNetblockDHCPIsTheFlagAndNoAddress`, `TestNetblockDHCPRefusesAStaticAddressBesideIt` |
| Until the shields' MACs are supplied, a locally administered MAC derived from the DeviceID | partial: the derived MAC is done; the shields' values are the owner's (slice 4) | `sdk/go/netcfg.go` `DerivedMAC` | `sdk/go/netcfg_test.go` `TestDerivedMACIsPinned`, `TestDerivedAndStickerMACsAreAccepted` |
| Reference boards: the Nano (ATmega328P) with a W5100 shield, the Mega 2560 with the Arduino Ethernet shield | partial: both profiles name the W5100, and the Nano's element tier builds `ETH=1`; the Mega has run over serial only (slice 1) | `ETH_CHIP ?= w5100` in both boards' `profile.mk` | `test_w5x00.c` `test_the_sd_card_is_parked_and_the_chip_select_is_d10` |
| The Mega enrols on the soft DICE root when no element answers; the Nano only with an element | partial: the tier choice is done; the enrolment run is open (slice 1) | `src/crypto/auto/provider.c`; `BOARD_TIERS` and `BOARD_REFUSED_TIERS` in both boards' `profile.mk` | `test/unit/test_crypto_auto.c` `test_no_element_runs_the_soft_root`; `scripts/test_board_rows.py` `test_the_nanos_one_tier_is_the_element`, `test_crypto_soft_on_the_nano_is_refused` |
| The ATECC608C element tier runs once the owner wires it | not started: the owner's wiring; nothing waits on it (slice 5) | `src/crypto/atecc608a/provider.c` | `test_crypto_auto.c` `test_an_element_that_answers_is_chosen` (host only) |
| `ETH=1` is the ATmega2560 default; the shieldless bench Mega is an explicit `ETH=0` row | done | `ETH ?= 1` and `BOARD_ROWS` in `boards/atmega2560/profile.mk` | `scripts/test_build_dirs.py` `test_firmware_defaults`; every row built by `make firmware-matrix` |
| The soft-crypto 328P Ethernet node is withdrawn; the 328P builds Ethernet on its element tier only | done | `boards/atmega328p/profile.mk` (`BOARD_ROWS := atecc608a:ETH=1 atecc608a:ETH=1,ETH_CHIP=w5500`, `BOARD_REFUSED_TIERS := soft auto`); the refusal in `mk/firmware.mk` | `scripts/test_board_rows.py` `test_the_matrix_builds_no_soft_nano`, `test_crypto_soft_on_the_nano_is_refused` |
| The 328P element image fits its 28 672-byte budget with `ETH=1`, on the W5100 and the W5500 | done | `FLASH_BUDGET` and `BOARD_ROWS` in `boards/atmega328p/profile.mk`; `size-check` in `mk/firmware.mk` | [Flash and RAM](#flash-and-ram) below: 23 072 / 28 672 bytes and 1 024 / 1 024 of RAM, `ATTEST_CSR` included; every row built by `make firmware-matrix` |
| `sdk/go` gains a TCP transport beside serial | done | `sdk/go/tcp.go` | `sdk/go/tcp_test.go` `TestAcceptReturnsAWorkingDeviceWithoutWaitingForBoot`; `sdk/go/tfwsim/fake_test.go` `TestStartElementEthernetAcceptsTheConnectionTheDeviceOpens` |
| Serial or network chosen at build time by object list, never `#if` in logic | done | `LINK_SRCS` in `mk/firmware.mk` (`link_eth.c` or `link_serial.c`); `TFW_PIN_ETH` in `include/tfw/board.h` uses the flag as a value | `lint-conditionals` in `mk/host.mk` |
| Seam: go-trusted-platform's device-facing endpoint accepts these connections | not started here: that repository's side (slice 2) | none in this repository | none in this repository |
| *inv* One transport, one framer, one response buffer; a reply goes back on the link that delivered its first byte | done | `src/proto/transport.c`, `src/proto/link_eth.c` | `test_link_eth.c` `test_a_frame_over_serial_is_answered_over_serial_while_ethernet_is_up`; `test/unit/test_link_eth_mutate.c` `test_the_end_of_a_serial_reply_never_sends_on_ethernet` |
| *inv* The allow-list is checked before dispatch and only for Ethernet frames; a test pins all 128 ids | done | `src/proto/link_eth.c` (the check), `tfw_link_eth_allows` in `src/proto/link_eth.h` (the table) | `test_link_eth.c` `test_every_id_off_the_list_is_answered_unknown_over_ethernet`, `test_serial_admits_every_command` |
| *inv* The driver sets SPI mode 0 before every access | done | `src/net/w5x00.c` | `test_w5x00.c` `test_every_transaction_reapplies_mode_0_msb_first` |
| *inv* Every wait is bounded; chip command completion is polled a bounded number of times | done | `src/net/w5x00.c`, `src/net/w5100.c`, `src/net/w5500.c` | `test_w5x00.c` `test_a_command_the_chip_never_takes_is_given_up`, `test_a_connect_the_chip_never_takes_is_given_up`; `test/unit/test_w5100_spi_mutate.c` `test_init_accepts_rst_clearing_on_the_last_poll` |
| *inv* A failure in the Ethernet path keeps that link down and never blocks serial | done | `src/proto/link_eth.c` | `test_link_eth.c` `test_a_blank_block_never_starts_the_controller_and_serial_still_answers`, `test_a_reply_to_a_dropped_connection_is_abandoned_and_serial_carries_on`, `test_reconnect_backs_off_from_1_s_to_64_s_and_resets_once_up`; `test_link_eth_mutate.c` `test_a_hostile_socket_never_wedges_the_link_and_caps_answers_after` |

### Acceptance clauses (row ethernet-transport, #431)

One line per clause of the row in [`docs/SPEC.md`](../SPEC.md), with the file
and test that proves it, or why it is open.

| Clause | Proof, or open |
|---|---|
| A device reaches the network, enrols (device-attest-01, through go-trusted-platform) and attests without a serial host | open: needs the Mega's enrolment run over Ethernet against go-trusted-platform's device-facing endpoint on the bench; [the run over TCP](../development/bench/mega2560.md#the-mega-over-tcp-on-the-bench-network-block-171) stopped at the board not answering on the bench block (#171) |
| The hardware TCP/IP stack carries the existing frames unchanged over a TCP connection the device opens | `test/unit/test_link_eth.c` `test_a_frame_over_ethernet_is_answered_over_ethernet`; `sdk/go/cmd/tfwctl/e2e_ethernet_test.go` `TestEthernetDeviceAnswersCapsOverTCP` (the device dials the listener) |
| Frames, command ids and wire vectors do not change | one framer for both links (`src/proto/link_eth.c`, `link_serial.c`); `e2e_ethernet_test.go` `TestEthernetAndSerialAreAnsweredSideBySide`; the wire vectors' tests (`sdk/go/cmd/tfwctl/e2e_wire_test.go`) are unchanged by this row |
| The Ethernet link accepts only attestation and enrolment, the allow-list widened by the OTA ADR's decision 8 to the staging ids 0x68–0x6B and to `OTA_ACTIVATE`, `OTA_CONFIRM` and `OTA_AUTH` (0x6D–0x6F), an authorization held only by its connection | `test_link_eth.c` `test_ethernet_admits_the_enrolment_attestation_and_ota_commands_and_nothing_else`, `test_every_id_off_the_list_is_answered_unknown_over_ethernet`; `test_ota_hold_link.c` `test_an_ota_auth_holds_nothing_past_255_reconnects`; `test_h5_eth_wire.c` `test_new_conn_answers_serial_then_open_then_drop_and_reopen`; `e2e_ethernet_test.go` `TestEthernetDeviceRefusesWhatIsNotOnTheAllowList`, `TestEthernetDeviceAdmitsTheOTAIdsOverTCP`, `TestEthernetDeviceAdmitsOTAControlButNotAuthOverTCP`; `e2e_ota_test.go` `TestE2EOTAControlOverTCPNeedsASessionOfItsOwn` |
| Provisioning and the capabilities stay on serial | `test_link_eth.c` `test_serial_admits_every_command`, `test_events_go_to_serial_only`; `e2e_ethernet_test.go` `TestEthernetNetworkBlockReadsBackOverSerial` |
| One driver file per controller, chosen by the board profile, over the HAL's SPI | `src/net/w5100.c`, `src/net/w5500.c`; `ETH_CHIP` in `boards/*/profile.mk`, checked against `src/net/*.c` by `mk/firmware.mk`; `test_w5100`, `test_w5500` (each chip's driver and the wrong-chip refusal against `test/model/w5x00_model.c` behind the mock SPI) |
| No IP stack, TLS or ACME client of ours on the device | the controller's sockets only (`include/tfw/eth.h`, `src/net/w5x00.c`); the ACME client is go-trusted-platform's |
| Evidence signed and nonce-bound end to end | `e2e_ethernet_test.go` `TestEthernetDeviceAttestsOverTCP`, `TestEthernetDeviceSignsTheCSRDigestOverTCP` |
| Address, MAC and endpoint are configuration, never hardcoded in `src/` | `test_link_eth.c` `test_every_field_the_controller_is_given_comes_from_the_block`, `test_the_block_from_eeprom_is_what_the_controller_is_given`; `e2e_netcfg_test.go` `TestE2ENetcfgSetPointsTheDeviceAtTheWrittenEndpoint` |
| Static addresses until DHCP; a DHCP block leased by the RFC 2131 client, `DHCP=1`, off by default | `DHCP ?= 0` in `mk/firmware.mk`; `test_link_eth.c` `test_a_block_asking_for_dhcp_stays_down_without_the_client`; `test/unit/test_dhcp.c` (`test_dhcp_w5100`, `test_dhcp_w5500`) |
| The client probes the offered address | `test_dhcp.c` `test_an_ack_probes_the_address_from_no_address_before_taking_it`, `test_an_address_in_use_is_declined_and_asked_for_again_after_10_s` |
| It renews at T1 and T2 beside the connection | `test_dhcp.c` `test_at_t1_the_lease_is_renewed_beside_the_connection`, `test_at_t2_any_server_may_rebind_the_lease`; `test/unit/test_link_dhcp.c` |
| `tfwctl netcfg set --dhcp` writes a DHCP block and refuses `--ip`, `--mask`, `--gateway` beside it | `sdk/go/cmd/tfwctl/netcfg_test.go` `TestNetcfgSetDHCPWritesTheFlagAndNoAddress`, `TestNetcfgSetDHCPRefusesAStaticAddressBesideIt`; `e2e_netcfg_test.go` `TestE2ENetcfgSetDHCPRoundTripsThroughTheDevice` |
| `tfwprov --bake-netblock --dhcp` does the same | `sdk/go/cmd/tfwprov/netblock_test.go` `TestNetblockDHCPIsTheFlagAndNoAddress`, `TestNetblockDHCPRefusesAStaticAddressBesideIt` |
| Until the shields' MACs are supplied, a locally administered MAC derived from the DeviceID | `sdk/go/netcfg.go` `DerivedMAC`; `sdk/go/netcfg_test.go` `TestDerivedMACIsPinned`, `TestDerivedAndStickerMACsAreAccepted`. The shields' own MAC values: open, the owner's to supply |
| Reference boards: the Nano with a W5100 shield, the Mega 2560 with the Ethernet shield | `ETH_CHIP ?= w5100` in both boards' `profile.mk`; the board runs: open, bench |
| The Mega enrols on the soft DICE root; the Nano only with an element | `BOARD_TIERS` in `boards/atmega2560/profile.mk` (`CRYPTO ?= auto`) and `boards/atmega328p/profile.mk` (`atecc608a`, `BOARD_REFUSED_TIERS := soft auto`); the enrolment run: open, bench |
| The ATECC608C element tier runs once the owner wires it | open: the owner's wiring; nothing waits on it |
| `ETH=1` is the ATmega2560 default; the shieldless Mega is an explicit `ETH=0` row | `ETH ?= 1` and `BOARD_ROWS` (`soft:ETH=0 atecc608a:ETH=0 auto:ETH=0 optiga:ETH=1 optiga:ETH=0 auto:ETH=1,DHCP=1`) in `boards/atmega2560/profile.mk` (the three `ETH=0` rows are the shieldless Mega; the optiga rows and `auto:ETH=1,DHCP=1` are measurements, `profile.mk` lines 51-52), built by `make firmware-matrix` and `make board-sweep` |
| The soft-crypto 328P Ethernet node is withdrawn; the element tier builds Ethernet | `boards/atmega328p/profile.mk` has `BOARD_TIERS := atecc608a` and `BOARD_REFUSED_TIERS := soft auto`, so no soft-crypto 328P image builds, and `BOARD_ROWS := atecc608a:ETH=1 atecc608a:ETH=1,ETH_CHIP=w5500`, so `make firmware-matrix` builds the element tier with Ethernet on either chip |
| The 328P element image fits its flash and RAM budgets with `ETH=1` | `FLASH_BUDGET := 28672` (the application region below tfw-boot) and `RAM_BUDGET := 1024` in `boards/atmega328p/profile.mk`, and its `BOARD_ROWS` size-check the `ETH=1` element images against them. [Flash and RAM](#flash-and-ram): 23 072 / 28 672 bytes of flash and 1 024 / 1 024 of RAM on the W5100, 23 120 on the W5500, `ATTEST_CSR` included, measured with avr-gcc 14.2.0 |
| `sdk/go` gains a TCP transport beside serial | `sdk/go/tcp.go`; `sdk/go/tcp_test.go` `TestAcceptReturnsAWorkingDeviceWithoutWaitingForBoot` and the rest of the file |
| Serial or network chosen at build time by object list, never `#if` in logic | `mk/firmware.mk` links `link_eth.c` or `link_serial.c` (both define `tfw/link.h`); `TFW_FEATURE_ETHERNET` is used only as a value (`include/tfw/board.h`), never in an `#if` |
| Seam: go-trusted-platform's device-facing endpoint accepts these connections | open: go-trusted-platform's side, that repository's |
| #171 static addresses for the bench boards on the development network | bench configuration, kept out of this repository (RFC 5737 here). The harness half is done: `HW_ETH` names the address the board dials and `HW_ETH_LISTEN` the wildcard the suite listens on (`sdk/go/internal/peer/peer_test.go` `TestEndpointRefusesAWildcardAndNamesTheListenVariable`, `TestListenIsTheListenAddressWhenOneIsNamed`), defect C of [the run over TCP](../development/bench/mega2560.md#the-mega-over-tcp-on-the-bench-network-block-171). Open: the board answering on the bench block, Infrastructure and the bench |

### Remaining slices

No requirement is open that a host build or host test can close: every slice
left needs a board, another project or an owner decision.

1. **Hardware.** The Mega 2560 with its Ethernet shield answers on the bench
   network block and enrols over TCP through `make hw-enroll` against
   go-trusted-platform's device-facing endpoint. It needs the board on that
   segment (#171), a published port to the harness, and a soft-tier DeviceID
   handed off by `tfw-boot`. It is recorded in
   [`../development/bench/mega2560.md`](../development/bench/mega2560.md) and proved by
   `sdk/go/cmd/tfwctl/e2e_ethernet_test.go`'s `TestEthernet*` rows under
   `make hw-test HW_ETH=… HW_ETH_LISTEN=…` and by `xkms/e2e/hw_enroll_test.go`
   `TestHardwareEnrollment`.
2. **Another project.** go-trusted-platform's device-facing endpoint accepts
   these connections and its SPEC names the seam. That is its repository's
   work, and it is proved there; slice 1 then proves it end to end.
3. **Decisions.** The Nano stays an Ethernet reference board:
   option (a) of the ADR's 328P budget (#55 Q1). The 328P's element-tier
   budget is the 28 672-byte application region, network OTA over the W5x00 is
   required on every board, the 328P included, and its element tier with
   `ETH=1` fits ([Flash and RAM](#flash-and-ram)). The
   [ADR](adr-wire-protocol-over-w5x00.md) is ACCEPTED:
   the shield is a W5100, the Mega's soft-root enrolment is a
   development identity, the DHCP lease renews on socket 1, and `DHCP=1`,
   `SYS_INFO` and `tfw.DerivedMAC`'s `id` keep their defaults. Nothing is
   left in this slice.
4. **Owner input.** The shields' MAC values. They go in through
   `tfwctl netcfg set` or `tfwprov --bake-netblock` and never in `src/`, so no
   code changes; `sdk/go/netcfg_test.go` `TestDerivedAndStickerMACsAreAccepted`
   covers a sticker MAC.
5. **Owner's wiring.** The ATECC608C (MIKROE-6774) element tier on the Mega
   over Ethernet, run as
   [When the ATECC608C (MIKROE-6774 Click board) is fitted](#when-the-atecc608c-mikroe-6774-click-board-is-fitted)
   says and recorded in [`../development/bench/mega2560.md`](../development/bench/mega2560.md). Nothing waits on it.
When slices 1 and 2 close and slices 4 and 5 are supplied or run, the row's status change to `shipped` is the owner's.

## Files

| File | Role |
|---|---|
| `include/tfw/link.h` | The transport's byte link |
| `src/proto/link_serial.c` | Link for serial-only images: the UART, admits every command |
| `src/proto/link_eth.c` | Link for Ethernet images: UART and socket 0, binding, the allow-list check, reconnect |
| `src/proto/link_eth.h` | The allow-list table, `tfw_link_eth_allows`; also called by the STM32H5's `src/hal/cortex-m/stm32h5/hal_eth_wire.c` |
| `include/tfw/eth.h` | Socket API a controller provides |
| `src/net/w5x00.c` | Socket logic shared by both chips |
| `src/net/w5100.c`, `src/net/w5500.c` | One per chip: SPI framing and identity check |
| `src/hal/cortex-m/rp2350/pl022.c` | The Pico 2 W's SPI0 master, under either chip's driver |
| `src/net/netcfg.c` | Reads and checks the network block |
| `src/net/dhcp.c` | DHCP client (RFC 2131) on socket 1 in UDP mode, beside the connection; linked with `DHCP=1` |
| `src/net/dhcp_none.c` | The block's own addresses; refuses a block that asks for DHCP |
| `tools/tfwsim/eth_socket.c` | Host implementation of `eth.h` over a TCP socket; on with `tfwsim --eth` |
| `sdk/go/tfwsim/ethernet.go` | `StartElementEthernet`: the element simulator dialling a loopback `tfw.Listener` |
| `test/model/w5x00_model.c` | Register model of both chips behind the mock SPI |
| `sdk/go/tcp.go`, `sdk/go/netcfg.go` | Listener and network block |
| `scripts/tfm-ns-needs.py` | Reads what TF-M leaves a Non-secure image that drives the STM32H5's MAC: [below](#what-tf-m-leaves-the-non-secure-image) |

## Invariants

- One transport, one framer, one response buffer. A frame's reply goes back on
  the link that delivered its first byte.
- The allow-list is checked before dispatch and only for Ethernet frames. Its
  table is `tfw_link_eth_allows` in `src/proto/link_eth.h`, shared with the
  STM32H5's `hal_eth_wire.c`, so a change to it changes that board's network
  surface too; a test pins all 128 ids.
- The driver sets SPI mode 0 before every access. A host's `SPI_CONFIG` never
  reaches the controller.
- Every wait is bounded and nothing calls a delay. Command completion on the
  chip is polled a bounded number of times.
- A failure in the Ethernet path keeps that link down; it never blocks serial.

## What TF-M leaves the Non-secure image

On the STM32H573I-DK's TF-M build the application is the Non-secure image, and
TF-M decides what of the MAC's hardware it may touch.
`scripts/tfm-ns-needs.py PLATFORM WORK NEED...` reads that from the platform's
own source in `WORK/tf-m`, the checkout `make tfm-secure` makes, and needs no
finished build. It prints a line for each need granted. It stops with the
need's name when the Secure side keeps one, or when the source states it in a
form the script does not know. `make tfm-secure` and `make tfm-secure-dev` run
it with the needs in the board's `profile.mk` (`TFM_NS_NEEDS`) before they
build the `ETH_MAC=1` image.

On the pinned TF-M (`scripts/tfm-pins.sh`):

```console
$ python3 scripts/tfm-ns-needs.py stm/stm32h573i_dk "$WORK" \
      eth pa1 pa2 pa7 pc1 pc4 pc5 pg11 pg12 pg13 \
      gpioa-clk gpioc-clk gpiog-clk eth-clk sbs-pmcr ns-data hclk=240000000
eth=ns
pa1=ns
pa2=ns
pa7=ns
pc1=ns
pc4=ns
pc5=ns
pg11=ns
pg12=ns
pg13=ns
gpioa-clk=ns
gpioc-clk=ns
gpiog-clk=ns
eth-clk=ns
sbs-pmcr=ns
ns-data=ns
hclk=240000000
$ python3 scripts/tfm-ns-needs.py stm/stm32h573i_dk "$WORK" rng
tfm-ns-needs.py: rng: the Secure side keeps it: HAL_GTZC_TZSC_ConfigPeriphAttributes(GTZC_PERIPH_RNG, GTZC_TZSC_PERIPH_SEC | GTZC_TZSC_PERIPH_PRIV);
```

What decides each need. The files are under
`platform/ext/target/stm/common/stm32h5xx/`; the sections are RM0481 Rev 6's.

| Need | Decided by |
|---|---|
| `eth`, `rng` | BL2 writes the whole of `GTZC1_TZSC_SECCFGR3` (`bl2/low_level_security.c`), then the secure image changes one peripheral at a time (`secure/target_cfg.c`). Neither names the MAC. The secure image makes the RNG Secure and privileged. |
| the pins | `pinmux_init_cfg` clears each port's `GPIOx_SECCFGR` with the port's clock on. |
| `gpioa-clk`, `gpioc-clk`, `gpiog-clk` | A port's clock enable is Secure once one of its pins is (3.6.1, "Secure clock and reset (RCC)"). |
| `eth-clk` | The MAC's clock enables are Secure exactly when `GTZC1_TZSC_SECCFGR3` makes the MAC Secure (the same section). |
| `sbs-pmcr` | `ETH_SEL_PHY` in `SBS_PMCR` follows the MAC's own security (14.5.9). The SBS clock enable is Secure once the SBS holds a Secure function; nothing in the platform writes `SBS_SECCFGR`, whose reset value holds none (14.5.8). |
| `ns-data` | `gtzc_init_cfg` opens `NS_DATA_START` for `NS_DATA_SIZE` bytes in SRAM1: 192 KiB at `0x20000000` (`stm32h573i_dk/include/region_defs.h`). |
| `hclk=<Hz>` | The PLL1 values and the bus prescalers BL2's `SetSysClock` writes (the next section). Another clock than the one asked for is refused. |

The SAU opens the peripherals' and SRAM1's Non-secure aliases, without which
none of these grants could be used; the script checks both regions.

### The bus clock TF-M leaves

**240 MHz**, on HCLK and on all three peripheral buses. BL2's `SetSysClock`
(`Device/Source/Templates/system_stm32h5xx.c`) runs PLL1 from the 64 MHz HSI
with `PLL1M` 8, `PLL1N` 60 and `PLL1P` 2, and leaves every bus prescaler at 1:
64 / 8 × 60 / 2. The comments beside it say 250 MHz; the values it writes do
not give that. The secure image does not change the clock.

The Non-secure image is built for that clock and does not set it. Under
`TFM_NS=1`, `TFW_CM_CPU_HZ` is 240 MHz, so the console's baud rate, SysTick
and the timers are computed from it, and `mk/firmware.mk` links
`src/hal/cortex-m/stm32h5/hal_clock_tfm.c` where every other image links
`hal_clock.c`:

| Setting | Without TF-M, 64 MHz | Under TF-M, 240 MHz |
|---|---|---|
| Flash wait states, `LATENCY` | 3, written by the image | 5, written by BL2 |
| Flash programming delay, `WRHIGHFREQ` | 1, its reset value | 2, written by the image |
| MDIO divider, `CR` in `ETH_MACMDIOAR` | 42: an MDC of 1.52 MHz | 102: an MDC of 2.35 MHz |
| ADC prescaler, `PRESC` in `ADC_CCR` | 2: 32 MHz | 8: 30 MHz |

IEEE 802.3 allows an MDC of 2.5 MHz. `WRHIGHFREQ` is the one field of the
clock set-up the image writes: nothing in the platform sets it, and 240 MHz
needs 2 (Table 48). `FLASH_ACR` has no secure attribute (7.11.1), so the field
times the Secure side's flash writes as well. An `I2C=1` image does not build
under TF-M: its bus timing is for 64 MHz only.

No file of the platform writes `RCC_SECCFGR`, whose reset value leaves the
oscillators, the PLLs, the prescalers and the system clock switch Non-secure
(11.8.47).

### The random words under TF-M

The link needs random words for the key of its TCP sequence numbers and for
the DHCP transaction id. TF-M keeps the RNG for the Secure side, so the
Non-secure image draws them from TF-M's crypto service. Under `TFM_NS=1`,
`mk/firmware.mk` links `src/hal/cortex-m/stm32h5/hal_rng_psa.c` where every
other image links `hal_rng.c`. It answers the same two calls with
`psa_crypto_init` and `psa_generate_random` and names no RNG or RCC register.
When the service refuses, the call returns an error and no word, and the
Ethernet interface stays down.

The calls reach the service through `tfm_crypto_api.c`, which TF-M installs
with its Non-secure interface and `make tfm-ns-bin` compiles into the image.

## Tests

- `test_h5_rng_psa` (`make host-test`): under `TFM_NS=1` each random word is
  the crypto service's own output, and a refusal is an error that leaves the
  caller's word as it was.
- `scripts/test_tfm_ns_needs.py`: `scripts/tfm-ns-needs.py` on a checkout in
  the pinned source's form: a line per need granted, a refusal by name of one
  the Secure side keeps, the clock BL2's PLL1 values make, and a refusal of
  each form the script does not know.
- `scripts/test_tfm_ns_rows_mk.py`: `make tfm-secure` and `make tfm-secure-dev`
  with stand-in tools: the needs before any row, the row's size check and
  signature in its own directory, and no row for a board that names none. The
  row links `hal_rng_psa.c` and an image without TF-M `hal_rng.c`, never the
  other's, and a changed link input of TF-M's, `s_veneers.o` among them, links
  the image again.
- `test_h5_hal_clock_tfm` (`make boot-test`): under `TFM_NS=1` the early hook
  writes the watchdog's reload and `WRHIGHFREQ`, and no RCC, PWR or `LATENCY`
  field.
- `test_stm32h5_calc`: the MDIO and ADC dividers over the clocks the part can
  run at. `test_h5_eth_mdio_regs` and `test_stm32h5_adc`, and their `_tfm`
  builds: the drivers' register values at 64 MHz and at 240 MHz.
- `test_w5100` and `test_w5500`: the socket logic and each chip's driver against
  the register model, including the wrong-chip refusal.
- `test_rp2350_w5100` and `test_rp2350_w5500`: the same link and drivers over
  the Pico 2 W's SPI0 master and a register model of it, with the one chip
  select parked high and SCK and MOSI held from the start. The module's pins are
  on [the board's page](../boards/rp2350-pico2w.md#the-port); no board has run an
  Ethernet row.
- `test_link_eth`: the allow-list over every id, frame binding, events to serial
  only, a dropped connection, the reconnect backoff, and a block asking for
  DHCP refused by an image without the client.
- `test_dhcp_w5100` and `test_dhcp_w5500`: the DHCP client against the register
  model with the test as the server: Table 5's fields, the first wait and the
  retransmission schedule, each reply it must discard, DHCPNAK, the lease
  counted from the DHCPREQUEST, the ARP probe and DHCPDECLINE, and renewal at
  T1 and rebinding at T2 on socket 1 while socket 0 stays established.
- `test_link_dhcp`: `link_eth.c` over `dhcp.c`, both sockets faked at `eth.h`,
  on the mock clock (RFC 2131 §4.4.5): nothing sent before T1, a unicast
  renewal at T1 that keeps the address and the connection, a broadcast
  rebinding at T2 that accepts any server, a DHCPNAK or the lease's end
  dropping the connection and asking again from no address, and a connection
  lost while renewing redialled on the lease still running.
- `sdk/go/cmd/tfwctl` and `sdk/go/cmd/tfwprov`: `--dhcp` sets flags bit 0 and
  is refused beside `--ip`, `--mask` or `--gateway`; the CLI E2E round-trips a
  DHCP block through `tfwsim`'s EEPROM.
- `sdk/go/tfwsim`: the cross-implementation test drives `tfwsim-atecc608a` over a
  real TCP socket through `CAPS`, `ATTEST`, `ATTEST_CERT` and `ATTEST_CSR`, and
  checks a refused command.

### Values the run writes

Each board's network block is written over serial with `sdk/go`'s
`WriteNetConfig` before the Ethernet link is tested. None of these values is
in the firmware.

The addresses below are RFC 5737 documentation addresses standing in for the
bench network's. The values the bench uses come from the operator's local
configuration and are not recorded in this repository; a result recorded here
reads the same with either.

| Board | IP / mask | Gateway | Endpoint | MAC |
|---|---|---|---|---|
| Nano | `198.51.100.21/24` | none (`0.0.0.0`) | `198.51.100.1`, at the port the endpoint listens on | the shield's sticker address if supplied, else `tfw.DerivedMAC` |
| Mega | `198.51.100.22/24` | none (`0.0.0.0`) | `198.51.100.1`, at the port the endpoint listens on | the shield's sticker address if supplied, else `tfw.DerivedMAC` |

### Matrix

| Board | Port | Shield / controller | ATECC608C (MIKROE-6774 Click board) | Tier | What is tested |
|---|---|---|---|---|---|
| Mega (ATmega2560) | USB serial; Ethernet on the bench network | W5100 (probed, [docs/development/wiznet-probe.md](../development/wiznet-probe.md)) | Not fitted (ordered) | Software (`CRYPTO=soft`; `ETH=1` is the 2560's default) | Now: everything below except the element tier and enrolment. |
| Mega (ATmega2560) | USB serial; Ethernet on the bench network | W5100 (probed) | Fitted: Click SDA to D20, SCL to D21 | Element (`CRYPTO=atecc608a`, `ETH=1` by default) | The day the ATECC608C (MIKROE-6774 Click board) arrives: the element tier and device-attest-01 enrolment. Optional: the soft DICE root is the default and the element is never required. |
| Mega (ATmega2560) | USB serial only | None used: W5100 fitted in [the first pass](../development/bench/mega2560.md#the-mega-with-its-w5100-shield-two-passes), no shield in [the first serial soft pass](../development/bench/mega2560.md#the-serial-soft-image-without-the-shield) and [the ota-stage pass](../development/bench/mega2560.md#the-hosts-ota-stage-and-ota-status-verbs) | Not used by this tier; did not answer in [the first serial soft pass](../development/bench/mega2560.md#the-serial-soft-image-without-the-shield) | Software, serial only: the shieldless bench Mega, its own row (`CRYPTO=soft ETH=0`) | Run in [the first pass](../development/bench/mega2560.md#the-mega-with-its-w5100-shield-two-passes), [the first serial soft pass](../development/bench/mega2560.md#the-serial-soft-image-without-the-shield) and [the ota-stage pass](../development/bench/mega2560.md#the-hosts-ota-stage-and-ota-status-verbs): built, size-checked, flashed with `make flash`, and `make hw-test`'s whole cross-implementation suite over serial, each a pass. In fd7a696 and train/ota75e: `0x000`–`0x0FF` read back unchanged across the flash, and the `OTA_*` commands and `tfwctl ota-stage`/`ota-status` answer "unknown command", as an image linking `ota_stage_none.c` does. No TCP item applies. |
| Nano (ATmega328P) | USB serial; Ethernet on the bench network | W5100 expected; not probed (no serial bootloader answers; Optiboot goes in by ISP first) | Fitted: Click SDA to A4, SCL to A5 | Element (`CRYPTO=atecc608a ETH=1`) | Built, not run. `BOARD_ROWS` in `boards/atmega328p/profile.mk` builds the element tier with `ETH=1` on the W5100 and on the W5500 (`ETH_CHIP=w5500`), each size-checked against `FLASH_BUDGET` (28 672) and `RAM_BUDGET` (1 024). The soft-crypto Ethernet node is refused (`BOARD_REFUSED_TIERS := soft auto`). The board run waits for Optiboot to go in by ISP first ([the Nano's page](../development/bench/nano.md)). |
| Nano (ATmega328P) | USB serial only | None | Fitted: Click SDA to A4, SCL to A5 | Element, serial only (`CRYPTO=atecc608a`, `ETH ?= 0` in `mk/firmware.mk`), the 328P's default image | No TCP item applies. Not run. It waits, as the Nano's other work does, for Optiboot to go in by ISP first ([the Nano's page](../development/bench/nano.md)). |
| ATmega32U4, ATtiny85 | — | None | — | — | Covered by the simulator. |

### What is tested on each board

Before any board run, `make integration-test-boot` rehearses items 3 to 6 on
the simulator: its `net-attest` mode runs the Mega's default image (`ETH=1`,
W5100, `CRYPTO=auto`), with the example application linked so APP_INFO has a
profile to answer, under simavr against the W5100 model, with the harness
as the TCP peer the device dials, and checks CAPS, APP_INFO and the
attestation ids are answered, SYS_INFO is refused with the connection kept,
OTA_AUTH and OTA_ACTIVATE are admitted and no MARK is written, and serial
answers beside it. The same checks
run on the Mega's `ETH_CHIP=w5500` image (Shield 2's part) against the model's
W5500 framing, so both chips' drivers answer under simavr. Its `net-dhcp`
mode runs the Mega's `ETH=1 DHCP=1` image with the harness as DHCP server:
the lease is taken after a probe, the device dials from it, and the T1
renewal goes out on socket 1 with the connection held; it is not a board
measurement, and `DHCP=1` stays off by default. Its `net-identity` mode
rehearses item 7 the same way on the soft-root image (`ETH=1`, `CRYPTO=soft`),
which links no alias certificate and no ATTEST_CSR: the whole 164-byte
evidence read over TCP verifies, before and after a reset, under the DeviceID
P-256 key the harness derives from the UDS, with AlgID 0x11, the nonce asked
and the provisioned serial; evidence from the same image under another UDS
fails under that key. None of these is the board proof: the items below,
item 7 among them, still need the board. `make integration-test-boot-enrol` rehearses the soft-root
enrolment: the harness's `net-bridge` mode carries
the soft-root Mega's TCP connection (`ETH=1`, `CRYPTO=auto` with no element on
the bus, so the soft root answers) to a loopback listener, and
`make hw-enroll DEVICE=127.0.0.1:0 SOFT_ROOT=1` enrols it through the
in-process go-xkms server. It proves, on the simulator only, over loopback and
with a development UDS, that the enrolment flow the bench runs completes
against the image's own wire answers; it proves nothing of the W5100 hardware,
the bench network or a provisioned identity. It is its own target, outside
`integration-test-host`, until a run's time on the integration image is
measured; the bench run on the board is still open.

**The rehearsal.** With patches/0004 and
level 2 in the application, `make integration-test-boot-enrol` passes:
`make hw-enroll` registers its ACME account, starts device-attest-01, and
go-xkms accepts the soft root's evidence and issues the leaf 4 s after the
attestation began (wall time, simulator on the lane's host), inside
`diceElement.attest`'s unchanged 10 s bound; the whole target, boot and module
downloads included, took 160 s. `make integration-test-boot`, with
`uecc-avr-vectors-run` first, passes, its net-identity run's
three "verifies under the key" checks among them. What the rehearsal proves
and does not prove is as above; the bench run on the board stays open.

1. **Flash.** The Ethernet image is built for the board's shield and flashed;
   its size-check passes.
2. **Firmware tests over serial.** The serial suite runs as on any image, with
   the shield's pins reported in use and tone refused.
3. **The Ethernet link with a static address.** The block above is written over
   serial. The device brings the link up from it without a reset.
4. **TCP to the control plane's endpoint.** The device opens the connection to
   `198.51.100.1` and a `tfw.Listener` there accepts it.
5. **Attestation commands over TCP on the tier the board has.** `CAPS` reports
   the software tier. `ATTEST` returns evidence over the host's nonce, and it
   verifies under the device's key. A `CRYPTO=soft` image answers `ATTEST_CERT`
   and `ATTEST_CSR` with "unknown command", as it does over serial. The default
   `CRYPTO=auto` image with no element answers both from its soft root.
6. **The off-allow-list refusal.** `PING` and `EEPROM_WRITE` over TCP answer
   "unknown command", and the EEPROM is unchanged; the same commands work over
   serial.
7. **The same identity after a reset.** After a reset the device reconnects
   with the same MAC. Its `ATTEST` evidence carries the same DeviceID and
   verifies under the same key.

Items 1 and 2 apply to the serial-only build too, with its image in place of
the Ethernet one; items 3 to 6 need the Ethernet link.

### The soft root's mint time

**The soft root's mint and the 10 s bound.** `xkms/e2e` `diceElement.attest`
gives each attestation 10 s. The mint is `tfw_crypto_pubkey` plus an RFC 6979
sign in `src/crypto/deviceid_p256.c`, on micro-ecc compiled with the boot's
`UECC_DEFS`. At micro-ecc level 0 (portable C, no fast reduction) the
device's answer to ATTEST_CERT, page 0 of a 505-byte alias certificate with
`TFW_OK`, left it 796 simulated seconds after the request: about 13 minutes on
a 16 MHz Mega, so hw-enroll failed with "context deadline exceeded" before any
ACME order, and the board would miss the deadline too. The bridge's frame
trace (`TFW_SIMAVR_BRIDGE_TRACE=<file>`, one line per chunk with its simulated
and wall time) showed nothing lost on the wire. The 10 s bound stays as it is;
the mint is made fast instead.

The breakdown (`make p256-stages-run`: the mint's calls on the
2560 under simavr, cycles per stage, 16 MHz): the mint is three P-256
multiplications, `tfw_crypto_pubkey`'s derive, `tfw_crypto_sign`'s derive of
the same scalar, and the sign, plus a 0.1 s TBS digest. The bench calls the
production paths for both mints (`tfw_soft_id_pubkey`, `tfw_alias_tbs_digest`
over the 416-byte template); a run with no end marker within 120 simulated
seconds fails and names its last stage.

| micro-ecc level | pubkey | sign's derive | sign | whole mint |
|---|---|---|---|---|
| 0 | 264.4 s | 264.4 s | 265.0 s | 793.8 s |
| 1 | 4.5 s | 4.5 s | 5.1 s | 14.1 s |
| 2 (with patches/0003) | 4.1 s | 4.1 s | 4.6 s | 13.0 s |

Unpatched, micro-ecc's AVR add and subtract at level 2 never load the result
pointer when one curve is built, and the first multiplication overwrote its own
return address (fixed by
`src/third_party/micro-ecc/patches/0003-avr-asm-add-sub-one-curve.patch`).
With that fixed and without patch 0004, the level-2 mint runs to the end but
its signature does not verify (the bench's own `uECC_verify`, and three "evidence verifies under the
DeviceID key" checks of `integration-test-boot`'s net-identity run). The cause is
micro-ecc's too: none of `asm_avr.inc`'s blocks names `"memory"` in its
clobbers, though each loads and stores through pointers it receives in
registers, so under `-Os -flto` the compiler kept values across a block that had
rewritten them. Level 1 had the same fault in the "small" add, subtract,
multiply and square (its public point was wrong too); level 0 happened to
compile into code that did not show it.
`src/third_party/micro-ecc/patches/0004-avr-asm-memory-clobber.patch` adds the
clobber to every block the build compiles, and `make uecc-avr-vectors-run`
(the first step of `integration-test-boot`) checks levels 1 and 2 on the 2560
under simavr: add and subtract on their carry, borrow and modulus edges, then
RFC 6979 A.2.5's key and signature byte for byte. Without the patch it fails
at its first check. The level 1 and 2 timings in the table above are without
it, and their results are wrong; the table below is with it.

**One derive per boot, level 2 in the application.** The sign
derives only its scalar, by compares and hashes (micro-ecc refuses exactly
1, n-2 and n-1, which `tfw_deviceid_p256_reduce` skips without a
multiplication); `src/crypto/soft/id_p256.c` keeps the public point from the
boot's first `PUBKEY`, and the seed and scalar are zeroed after every
call. `FW_UECC_OPT` (mk/firmware.mk) builds the application's micro-ecc alone
at level 2 on the 2560; tfw-boot keeps `UECC_OPT` 0 (8 164 / 8 192 bytes,
unchanged). Level 3 and up need `asm_avr_mult_square.inc`, which the vendored
tree does not carry. `make p256-stages-run` times the boot's first mint
and a later one:

| application micro-ecc | first mint: pubkey | sign's scalar | sign | first mint | later mint |
|---|---|---|---|---|---|
| 0 (`FW_UECC_OPT=0`) | 264.4 s | 0.0 s | 265.0 s | 529.5 s | 265.1 s |
| 2 (the 2560's default; patches/0004, the signature verifies) | 4.3 s | 0.0 s | 4.8 s | 9.1 s | 4.9 s |

The application at level 2, with patches/0004: flash 39 540 / 65 536 bytes,
RAM 1 552 bytes (the patch's clobbers make the compiler reload what it had
kept in registers; `make size-check BOARD=atmega2560 ETH=1 CRYPTO=auto` with the soft boot row).

### When the ATECC608C (MIKROE-6774 Click board) is fitted

The Click carries three ATECC608 parts on one I2C bus: an ATECC608C-TNGTLS at
`0x35`, an ATECC608C-TFLXTLS at `0x36` and an ECC608-TMNGTLS at `0x38`, with
4.7 kΩ pull-ups (R5, R6) to the Click's VCC
([ECC608 Trust Click schematic v100](https://download.mikroe.com/documents/add-on-boards/click/ecc608-trust-click/ecc608-trust-click-schematic.pdf)).
The element tier talks to the TFLXTLS at `0x36`, its address as shipped
(DS40002515B §3.1,
[ATECC608C-TFLXTLS data sheet](https://ww1.microchip.com/downloads/aemDocuments/documents/SCBU/ProductDocuments/DataSheets/ATECC608C-TFLXTLS-CryptoAuthentication-Data-Sheet-DS40002515.pdf)),
at 100 kHz. Both board profiles carry the address, the bus speed and the TWI
pins.

Wiring, by flying leads from the Click's mikroBUS header:

- **JP1 (VCC SEL) to 5V.** The schematic does not show which way the jumper
  ships, so set it before power. The part takes a 2.0–5.5 V supply and
  1.8–5.5 V I/O (DS40002515B, page 1), and the pull-ups then sit at the AVR's
  5 V.
- **SDA and SCL** to A4 and A5 on the Nano, D20 and D21 on the Mega. They do not
  collide with the shield's D10 and D4, or D50–D53 on the Mega.
- **+5V and GND** to the board. CS (the ClickID chip) stays unconnected.

The TFLXTLS ships with its configuration and data zones locked and its slot
policies set by Microchip (DS40002515B §3). Its slot map is not the one the
provisioning flow writes, so the element tier answers `NOT_PROVISIONED` until
the owner chooses a slot map for it
([provisioning](../device-provisioning/engineering.md#the-atecc608c-mikroe-6774-click-board);
the options and the bench reads that come first are in
[the slot-map ADR](../device-provisioning/adr-trustflex-608c-slot-map.md)).

Once it is provisioned, the element tier and device-attest-01 enrolment run
on each board whose element image builds:

- `CAPS` reports the element tier.
- `ATTEST`, `ATTEST_CERT` and `ATTEST_CSR` work over TCP and verify under the
  DeviceID key.
- The device enrols through device-attest-01 over the TCP connection.
- The MAC, unless a sticker address was supplied, is re-derived from the
  DeviceID public key and rewritten. The element tier's DeviceID differs from
  the software tier's serial-based one.

### What the simulator covers

`make sdk-test` runs the element-tier firmware, compiled for the host, as an
Ethernet device on a loopback socket (`tfwsim --eth`). It covers `CAPS`,
`ATTEST`, `ATTEST_CERT` and `ATTEST_CSR` over TCP, the off-allow-list refusal,
and serial and Ethernet answering side by side.

## Flash and RAM

Measured with avr-gcc 14.2.0 by `make firmware`'s size check, against each
board's flash and RAM budgets: 28 672 and 1 024 bytes on the ATmega328P
(the flash budget is the application region below tfw-boot), 65 536 and 2 048 on the ATmega2560. The Mega builds `ETH=1` by
default, so its serial-only rows pass `ETH=0`; `auto` is the default crypto.

| Image | Flash / budget | RAM / budget | Result |
|---|---|---|---|
| ATmega328P, `CRYPTO=atecc608a` | 17 472 / 28 672 | 883 / 1 024 | passes |
| ATmega328P, `CRYPTO=atecc608a ETH=1` (W5100) | 23 072 / 28 672 | 1 024 / 1 024 | passes |
| ATmega328P, `CRYPTO=atecc608a ETH=1 ETH_CHIP=w5500` | 23 120 / 28 672 | 1 024 / 1 024 | passes |
| ATmega2560, `CRYPTO=atecc608a ETH=0` | 19 888 / 65 536 | 1 107 / 2 048 | passes |
| ATmega2560, `CRYPTO=atecc608a ETH=1` (W5100) | 29 522 / 65 536 | 1 199 / 2 048 | passes |
| ATmega2560, `CRYPTO=atecc608a ETH=1 ETH_CHIP=w5500` | 29 576 / 65 536 | 1 199 / 2 048 | passes |
| ATmega2560, `CRYPTO=atecc608a ETH=1 DHCP=1` | 33 588 / 65 536 | 1 243 / 2 048 | passes |
| ATmega2560, `ETH=0` | 30 194 / 65 536 | 1 474 / 2 048 | passes |
| ATmega2560, `ETH=1` (W5100) | 39 790 / 65 536 | 1 566 / 2 048 | passes |
| ATmega2560, `ETH=1 DHCP=1` | 43 848 / 65 536 | 1 610 / 2 048 | passes |

The 328P is element-only: `BOARD_REFUSED_TIERS` refuses `CRYPTO=soft` and
`CRYPTO=auto` on it at build time. Its one tier, the element, builds Ethernet
(#55 Q1, option (a)): the flash budget is the 28 672-byte application region,
and 112 bytes of RAM are trimmed to fit. The handoff
keeps no CDI copy on a tier whose provider never reads one
(`src/core/handoff_cdi_none.c`, 32 bytes), and the 328P's UART rings are 32
(RX) and 16 (TX) bytes, not 64 and 64 (`boards/atmega328p/board_profile.h`
says why neither loses a byte, 80 bytes). `make firmware-matrix` builds both
`ETH=1` rows.

The RAM column counts static data, the 112-byte handoff block at the top of
RAM included. The stack runs from `__stack`, just below that block
(`mk/arch/avr.mk`), down to the end of static data: 1 024 bytes on both
`ETH=1` images and 1 165 on the serial one. `size-check` runs
`scripts/avr-stack-depth.py` on every 328P image and fails the build when
the deepest path, with the deepest interrupt on top, does not fit. The script
reads the linked image's disassembly: every push and frame allocation per
function, along the call graph from the reset vector, the dispatcher's
handlers read out of its table in flash. On the W5100 image the deepest path
is `OTA_ACTIVATE`'s: `main`, which the dispatcher is inlined into,
`tfw_otactl_cmd_activate`, its signature check, `tfw_sha256_final` and
SHA-256's block transform, 972 bytes with return addresses, plus 8 for the
deepest interrupt, 980, leaving 44. The W5500 image needs 975 and leaves 49;
the serial image needs 905 and leaves 260.

On the Mega's `CRYPTO=atecc608a` image, Ethernet costs 9 634 bytes of flash and
92 of RAM. The DHCP client costs 4 066 bytes of flash there and 4 058 on the
`auto` image, and 44 of RAM on both (`DHCP=1` against the same build without it). Its static state is 38
bytes (34, plus 4 for the lease length renewal keeps; the probe and DHCPDECLINE
add none). The Mega's `DHCP=1` image is a firmware-matrix row
(`auto:ETH=1,DHCP=1`), so CI builds it against the budgets; it leaves 21 688
bytes of flash and 438 of RAM.
