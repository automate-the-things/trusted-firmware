### Added

- **The Mega's Ethernet image, attested over TCP under simavr** (Refs #55).
  `make integration-test-boot` gains the `net-attest` mode: the ATmega2560's
  default image (`ETH=1`, W5100, `CRYPTO=auto`), with the example application
  linked so APP_INFO has a profile to answer, dials the harness over the
  W5100 model; CAPS, APP_INFO, ATTEST, ATTEST_CERT and ATTEST_CSR are
  answered, SYS_INFO, OTA_AUTH and OTA_ACTIVATE get the link's refusal with
  the connection kept, and a serial exchange is answered beside it. A
  simulator rehearsal of the bench's `TestEthernet*` rows, not the board
  proof.
