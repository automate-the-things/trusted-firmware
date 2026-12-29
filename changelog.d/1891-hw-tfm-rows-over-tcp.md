### Added

- **The TF-M bench rows over a TCP link are held to the link's allow-list**
  (#1891). `make hw-test HW_TFM=1` names its rows itself, so the board's own
  row selection never checked them. A test now reads those rows from `make` and
  fails when a `PORT=tcp-listen:` run of the STM32H573I-DK selects one that
  sends a command the Ethernet allow-list refuses. All thirteen rows stay
  selected.
