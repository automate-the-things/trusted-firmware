### Added

- **A tfw-boot row for the FRDM-MCXN947 that keeps the DICE CDI in the ELS** (#426).
  The new row is `frdm-mcxn947:enclave:soft:p256-soft:0:0` (`BOOT_TIER=enclave`).
  It links `boot/hal/cortex-m/mcxn94x/boot_els.c` on the shared ELS driver.
  The flow after a good P-256 verify:
  - it derives a layer 0 intermediate from the device key;
  - it derives the CDI into its own ELS slot, with the measured image hash as
    the derivation data;
  - it deletes the intermediate, since the SDK names no slot lock;
  - it hands over, and the CDI never leaves the ELS.

  A refused image issues no ELS command. A failed derivation leaves no slot
  live. The slot numbers are still not confirmed. Whether the CDI may ever be
  exported to RAM is the owner's open question (Q2 in the plan). The row's
  size has not been measured yet, and it has not run on a board. The soft row
  is unchanged.
