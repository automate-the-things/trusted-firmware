### Added

- **The Mega's soft-root enrolment rehearsed under simavr over a loopback
  bridge** (Refs #55). `make integration-test-boot-enrol` starts
  `make hw-enroll DEVICE=localhost:<port> SOFT_ROOT=1` and runs the simavr
  harness's new `net-bridge` mode against it: the ATmega2560's `ETH=1`,
  `CRYPTO=auto` image boots on its soft root with no element on the bus, and
  the TCP connection its W5100 opens is carried byte for byte to that loopback
  listener, so the bench's own enrolment test drives the simulated part. A
  rehearsal, not the board proof; its own target, outside
  `integration-test-host`.
