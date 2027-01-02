### Added

- **A development signer for the second signature of a hybrid image** (#1807,
  slice 5). `scripts/dev_hsslms.py` makes an HSS/LMS signature under a seed
  published in the script: one tree of height 5, LM-OTS with `w` = 8. It is for
  development only and takes no key. `make bench-sign` uses it to write
  `.suit-sig-pq` when `.suit-tbs-pq` stands beside the image's `.tbs`, and
  writes what it did before when it does not.
