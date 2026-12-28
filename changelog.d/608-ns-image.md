### Added

- **Our firmware as TF-M's non-secure image** (#608 slice 9, Refs #608): `make tfm-ns-image BOARD=mps2-an505 TFM_WORK=...` links the firmware with `TFM_NS=1` at the non-secure region of the TF-M build in `TFM_WORK`, which `scripts/tfm-ns-layout.sh` reads from the platform's `region_defs.h` through the preprocessor, and signs it for BL2's non-secure slot with TF-M's `wrapper.py` and TF-M's public development key, writing `tfw_ns_signed.bin` and its SHA-256. The `TFM_NS=0` build of mps2-an505 is unchanged.

### Changed

- **mps2-an505 under `TFM_NS=1` uses TF-M's Non-secure memory** (#608 slice 9c, ruling 109, Refs #608): TIMER0 at its Non-secure alias 0x40000000, the application region at TF-M's `NS_CODE_START`, and the platform block and image store at the top of TF-M's Non-secure data (0x281BD000 to 0x281FFFFF, from TF-M an521's `region_defs.h` and `target_cfg.c`), where the Secure addresses faulted. New host tests `test_mps2_map_ns` and `test_mps2_map_s` check both maps; the Secure build is unchanged.
