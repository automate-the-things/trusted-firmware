# The development-only layer 0 image key

`DEVELOPMENT-ONLY-esp32-l0-image-key-p256.pem` is an ECDSA P-256 private key
for layer 0's ES256 image gate on the ESP32 port (row #48, plan slice 0).

- It is for tests and the bench only: `make esp32-build` and
  `make esp32-qemu-test` use it when no `ESP_IMAGE_KEY` is given.
- It is public by being in this repository. Anyone can sign an image with it.
- It is never valid for a production image. A production build
  (`ESP_PRODUCTION=1`) hashes the public key of the key it is given and stops
  when the SHA-256 equals the one recorded in
  `DEVELOPMENT-ONLY-esp32-l0-image-key-p256.pub.sha256`: the SHA-256 of the
  DER SubjectPublicKeyInfo, as
  `openssl pkey -in <key> -pubout -outform DER | sha256sum` prints it.
- No fuse is burned with it. Bench boards run it under the no-eFuse
  configuration only.

It is the only private key in this repository. The gitleaks scan allows this
one file by its full path (`.gitleaks.toml`); no other key is ever committed.
