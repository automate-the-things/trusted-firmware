### Added

- **The DICE partition reads the image hashes BL2 recorded** (#1555, row
  `manifest-device-layers`). `src/tz/tfm/dice_boot_record.c` takes the secure
  and the non-secure image's hash from the token of TF-M's Initial Attestation
  service and refuses every token that is not in the shape TF-M writes. A
  development build signs the non-secure image's hash as the firmware
  measurement in place of a fixed value; a refused or absent token gives 32 zero
  bytes. `make tfm-image-expected TFM_SIGNED=<signed image>` derives what a
  development image must answer.

### Security

- **TF-M's attestation service is closed to the non-secure side** (#1555).
  `scripts/tfm-build.sh` hands TF-M a copy of the service's manifest that
  refuses non-secure clients, and stops when the pinned manifest is not the one
  this was read from. TF-M is not patched.
- **A release build under TF-M holds no dummy provisioning data** (#1555).
  `scripts/tfm-build.sh` without `--dev-inputs` leaves TF-M's dummy hardware
  unique key, attestation key, seeds and trusted key hashes out, and it and
  `make tfm-image-set` refuse an image that still holds any of the secrets or the
  hash of a public test key. On the STM32H573, whose platform compiles that data
  into BL2 whatever TF-M's switch says, BL2 is built with a blank area instead,
  and starts no image until the board is provisioned. The device's own values
  are written when it is provisioned.
