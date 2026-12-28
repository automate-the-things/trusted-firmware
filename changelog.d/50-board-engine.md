### Added

- **The tamper-response engine in the i.MX 95 M7's object list** (#50 slice
  2). `make BOARD=frdm-imx95-m7 HSM=1` links the engine, its SUIT reader,
  the channel's commands and the loop behind the board's `hsm_port.c`; CI's
  firmware matrix builds it in the new `soft:HSM=1` row. `HSM` defaults to 0
  and the image is never loaded on the board. The policy signature is
  checked by micro-ecc on the M7, and the board's tenant key is all zero
  until go-trusted-platform names it, so every policy load is refused and
  lockdown stands (the plan's recommended answers to owner questions 1 and
  2; the owner may overrule).
- **A3 (keys locked) powers the A55 off on the i.MX 95** (#50 slice 3), the
  way A2 does, while the enclave offers no lock on go-xkms's store (owner
  question 4's recommended answer). With the A55's ids zero, as on the board
  today, A3 answers unsupported and sends nothing.
