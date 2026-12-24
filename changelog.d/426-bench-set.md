### Added

- **`make cortex-m-dk-image BOARD=frdm-mcxn947`** (#426): the FRDM-MCXN947's
  signed soft-tier bench set, built and signed by `cm_image` as for the
  STM32H573I-DK, into `build/integration/frdm-mcxn947/bench/`: `bench.hex`
  (with a UDS) and `bench-unprovisioned.hex` (its UDS slot erased), each the
  boot at 0x10000000, the application at 0x10008000 and the platform block at
  0x101FE000. The target writes nothing to a board.
- **`make bench-flash BOARD=frdm-mcxn947|stm32h573i-dk`** (#426): writes that
  set, `bench.hex` or the hex `BENCH_FLASH_HEX` names, through the debug
  probe, after `make board-record`: the boot, the application and the
  platform block each written and read back on its own, nothing between them,
  so the user EEPROM is left as it was. A HEX without all three parts at their
  regions' bases, or with a record outside them, is refused with nothing
  written. `make boot-flash`
  refuses either hex, as it holds the image to the 32 KiB boot region.
