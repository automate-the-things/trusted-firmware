### Added

- **`make cortex-m-dk-image BOARD=frdm-mcxn947`** (#426): the FRDM-MCXN947's
  signed soft-tier bench set, built and signed by `cm_image` as for the
  STM32H573I-DK, into `build/integration/frdm-mcxn947/bench/`: `bench.hex`
  (with a UDS) and `bench-unprovisioned.hex` (its UDS slot erased), each the
  boot at 0x10000000, the application at 0x10008000 and the platform block at
  0x101FE000. `make boot-flash` refuses either hex, as it holds the image to
  the 32 KiB boot region. Nothing is written to a board.
