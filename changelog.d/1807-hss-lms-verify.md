### Added

- **HSS/LMS signature verification** (#1807, slice 1). `tfw_hsslms_verify` in
  `src/crypto/hsslms.c` checks an RFC 8554 signature with the image's own
  SHA-256: one to eight levels, trees of height 5 to 25, LM-OTS with `w` = 8.
  It is held to the test cases of the RFC. No image links it yet.
