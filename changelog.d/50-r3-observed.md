### Changed

- **R3 takes a signal the M7 observes itself, never one the A55 reports**
  (#50 slice 1). HSM_REPORT's S4 and S5 run their rule's other actions and
  never the wipe, so a compromised A55 can no longer wipe go-xkms's keys by
  sending both the verdict and the signal. A policy set pairing S4 with a
  wipe is refused at load (`TFW_ERR_UNSUPPORTED`). The QEMU hsm row's
  "wipe" case is now "reported", with no wipe. This is the plan's
  recommended answer to owner question 3; the owner may overrule.
