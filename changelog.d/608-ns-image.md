### Added

- **Our firmware as TF-M's non-secure image** (#608 slice 9, Refs #608): `make tfm-ns-image BOARD=mps2-an505 TFM_WORK=...` links the firmware with `TFM_NS=1` at the non-secure region of the TF-M build in `TFM_WORK`, which `scripts/tfm-ns-layout.sh` reads from the platform's `region_defs.h` through the preprocessor, and signs it for BL2's non-secure slot with TF-M's `wrapper.py` and TF-M's public development key, writing `tfw_ns_signed.bin` and its SHA-256. The `TFM_NS=0` build of mps2-an505 is unchanged.
