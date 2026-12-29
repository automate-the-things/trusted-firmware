### Added

- **`make lock-check` reads the protections of an STM32H573** (#1902). On
  `stm32h573i-dk`, with `CM_FLASH_TOOL=pyocd`, it reads the debug port's state
  through access port 0 first. While the port is open it never passes: it names
  each part that is open with its register, its value and the value asked for,
  and with `LOCK_RECORD_KEY=<pem>` it keeps a signed record of the part. Once
  the port is closed it passes only with `LOCK_RECORD_PUBKEY=<pem>` and such a
  record of this board and probe that shows the write protection and the hide
  area set. It writes nothing to the part. No part has been read with it yet,
  and `make boot-provision-uds` stays refused on the board.

### Changed

- **The environment no longer sets why a Cortex-M board has no lock check**
  (#1902). `CM_LOCK_NONE_WHY` comes from the board's profile or from
  `mk/arch/cortex-m.mk`, and a value from the environment or the command line
  is ignored.
