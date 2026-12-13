### Changed

- CI: "Free hosted runner disk" runs only where a job needs the space (#1493).
  A hosted runner showed 110G free of 145G on `/` (green merge_group run
  48147415437), so Unit, Lint and Cortex-M, which only load the toolchain
  image, no longer have the step. The image, SDK, OP-TEE, ESP32, Lint Gates,
  Integration and Soak jobs print `df -h /` and remove the preinstalled
  toolchains only when `/` has less than `NEED` (40) GB free.
