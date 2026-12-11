### Changed

- **FRDM-MCXN947: tfw-boot's enclave row fits the 32 KB region** (#426). `make
  bootloader BOARD=frdm-mcxn947 BOOT_TIER=enclave` measures flash 8308 / 32768
  and RAM 8596 / 319488, and `boot-size-check` passes; the board page carries
  the size line. The SPEC row mcxn947 now names the enclave tier and the
  measured fit, and no longer says the EdgeLock subsystem is not driven.
