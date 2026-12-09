### Changed

- **The `stm32h5` SPEC row names TF-M as the secure world** (Refs #608, owner
  ruling 1881 on plan question Q9). The row said "our own TrustZone-M secure
  world"; it now says upstream Trusted Firmware-M on the STM32H573I-DK with our
  DICE layer as an Application RoT partition, as rulings 935 and 1024 decided.
  The `nrf54l15` row keeps the old wording while it is under the owner's hold.
