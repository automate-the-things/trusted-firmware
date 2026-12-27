### Added

- **The Mega's DHCP=1 image takes a lease under simavr** (Refs #55).
  `make integration-test-boot` gains the `net-dhcp` mode: the ATmega2560's
  `ETH=1 DHCP=1` image asks the harness, playing the DHCP server on the
  W5100 model, for its address, probes the offered address before taking
  it, dials the TCP endpoint from the lease and answers CAPS, and at T1
  renews on socket 1 while the connection on socket 0 stays up. A simulator
  rehearsal, not slice 2's board measurement; `DHCP=1` stays off by default.
