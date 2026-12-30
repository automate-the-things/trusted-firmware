### Added

- **The NUCLEO-H563ZI has a tfw-boot row** (#1891):
  `nucleo-h563zi:soft:soft:p256-soft:0:0`, built by `make bootloader-check`.
  `make cortex-m-dk-image` signs the board's set, `make bench-flash` writes it
  once the board's factory state is recorded, and `make hw-test` has its row
  list and resets it through its ST-LINK. Nothing has run on the board.

### Changed

- **tfw-boot on the STM32H5 talks on the board's console** (#1891): its UART
  takes the USART, clock enable and pins from `soc_console.h`, as the
  application's does. The STM32H573I-DK keeps USART1 on PA9 and PA10.
