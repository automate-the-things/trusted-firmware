### Fixed

- **An edit to a header alone rebuilds what was compiled from it (#1754).** The benchmark, the platform bake image and the Ethernet controller probe are compiled with `-MMD -MP` and read the `.d` files back, as the firmware and `tfw-boot` do. The host-side rules with the same gap now do so through `mk/ccdeps.sh`: the simulator harnesses, the Cortex-M signers, `suit-emit`, `image-seal`, the vendored host objects, the renamed `tfwsim` objects and the micro-ecc vector image. The images are byte-identical.
