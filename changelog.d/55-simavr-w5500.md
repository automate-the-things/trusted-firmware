### Added

- **The Mega's W5500 image answers over TCP under simavr** (Refs #55).
  `make integration-test-boot` runs its `net-attest` mode a second time, on
  the ATmega2560's `ETH=1 ETH_CHIP=w5500` image: the harness's network leg
  now gathers the W5500's frame (a three-byte header, then any number of
  data bytes under one select) beside the W5100's, and the same CAPS,
  APP_INFO, attestation and refusal checks pass on both chips. A simulator
  rehearsal; the profile's default stays `ETH_CHIP ?= w5100`.
