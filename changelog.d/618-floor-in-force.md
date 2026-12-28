### Fixed

- **`OTA_INFO` reports the rollback floor tfw-boot enforces** (#618). On the
  ATmega2560 the floor followed the application's `CRYPTO`: a `CRYPTO=soft`
  image under an element-tier tfw-boot reported the platform block's floor, not
  the element's counter, and a `CRYPTO=atecc608a` image under a software-tier
  one the reverse. Every image for that board now reads the tier from
  tfw-boot's handoff. With no handoff `OTA_INFO` answers `TFW_ERR_BAD_STATE`,
  as a `CRYPTO=auto` image did. Under an element-tier tfw-boot that found no
  element, a `CRYPTO=auto` image reports the platform block's floor, which is
  the one enforced there, where it answered `TFW_ERR_CRYPTO`.
- The confirm steps in `docs/ota/user.md` say that a board which resets when
  its serial port opens ends the trial before `ota-confirm` is sent, and what
  to use there.
