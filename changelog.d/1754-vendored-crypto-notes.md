### Changed

- **The vendored crypto carries one file less and declares both of its hooks**
  (#1754). `ed25519-hash-custom.h`, which no build includes, is removed. micro-ecc's
  `uECC.h` declares `uECC_set_yield` (patch 0002) and `uECC_sign_with_k` (new
  patch 0005), and the hand-written prototypes are gone. The compiled code is
  the same. `test/third_party/MANIFEST.md` names the parts of ed25519-donna that no
  build uses, and micro-ecc's `README.md` says which platform setting an ARM
  build needs.
