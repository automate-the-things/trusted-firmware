### Changed

- **The Cortex-M docs carry #15's follow-ups F1, F3 and F4 as main has them**
  (#15). The reference-part ADR's tfw-boot cell for the STM32H573I-DK is
  "none; BL2 is MCUboot"; the trust-model ADR's F1 gives our DICE partition's
  measured 3536 B of flash and 4151 B of RAM; `docs/multi-arch/architecture.md`
  states the STM32H5 port's state on main and its support matrix gains
  `mps2-an500`, the FRDM-MCXN947 and the NUCLEO-H563ZI.
