### Changed

- **`make xkms-vet` also vets `xkms/` without the `tfwsim` tag** (row
  `xkms-adapter`, #1754), as a project that imports it builds it.

### Fixed

- **A reset asked for over Ethernet waits until its reply has left** (row
  `ethernet-transport`, #1754): the W5x00 link and the STM32H5's own MAC hold
  the reset while they owe the reply, for 2 s at most. Before, it waited only
  for the UART, so the answer to an `OTA_ACTIVATE` could be lost.
- **`image-seal` and `suit-emit` refuse a file they cannot read** (#1754) and
  name it. They called it empty, or took what was read before the error for the
  whole file.
