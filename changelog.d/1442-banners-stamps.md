### Changed

- **Eight pages checked against main and stamped** (Refs #1442). The TF-M
  trust model ADR, the ISP route, the MCU DICE attestation ADR, the OPTIGA
  Trust M, SE052F and STM32H5 Ethernet ADRs, the ESP32-P4 engineering status
  and the lwIP import audit each open with a status banner and
  `Last verified: 2026-12-10`. Claims that no longer held are corrected: the
  M33 TrustZone-M split and the TF-M DICE partition are built on QEMU and the
  host, the OPTIGA driver is written and host-tested, and the STM32H5's lwIP
  Ethernet (option (a)) is built and ran on the board.
- The hsm-self-defence and xkms-adapter requirement tables cite the record
  test by its name on main, `TestSimHSMRecordKeepsAReportedSignalAndItsActionsAndNoWipe`.
