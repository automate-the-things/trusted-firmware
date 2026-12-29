### Changed

- **`make lock-check` and `make boot-provision-uds` refuse each Cortex-M board
  with its own reason** (#1902). An emulated board has nothing to lock, the
  soft rows of the Pico 2 W and the FRDM-MCXN947 are development rows, and the
  STM32H573I-DK and the nRF54L15-DK have no lock check yet. Before,
  `make boot-provision-uds` told each of them to name AVR lock bits. The
  architecture file now says whether each target may run: one that says nothing
  is refused, and so is an answer from the command line or the environment. A
  `BOOT_LOCK_PROGRAMMED` of blanks alone is refused too, where `make lock-check`
  asked for no bit. An AVR board's checks and output are the same.
