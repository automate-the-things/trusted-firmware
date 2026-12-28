### Added

- **No image names a `"boot"` layer without a hand-over** (row `manifest-device-layers`, #1555 slice 5): a boot stage is a layer of the version-3 claims set only where something that ran before it took its hash and handed it over, and no platform does. A unit test holds every layer set to that, and `board-check.py` refuses a board profile that names the layer while the boot hand-off block has no `TFW_BOOT_HO_BOOT_MEASUREMENT` field. `docs/manifest-device-layers/engineering.md` lists each platform and what runs before its boot stage. No claims set, vector or wire byte changes.
