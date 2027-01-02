### Changed

- Boot and session comments (#1754): `mk/boot.mk` names the supported and refused `tfw-boot` rows and leaves their sizes to `docs/ota/engineering.md`; `config.h`, `auth_session.h` and `commands.def` say that the tier and the board decide together whether an image has the operator session, and what an image without it answers. `docs/development/building.md` documents `OPTEE_JOBS`, `UECC_WORD` and `IMAGE_CLASS`. The unused `TFW_ATECC_OP_PRIVWRITE` is removed.
