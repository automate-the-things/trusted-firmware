### Changed

- **`scripts/tfm-measure.sh` measures the DICE partition, not the stub**
  (#608 slice 8, ADR #15 F1). It builds TF-M v2.3.1 Profile Medium for the
  STM32H573I-DK twice, both without Initial Attestation, once with
  `src/tz/tfm`, and prints the partition as the secure image's growth and as
  its own input sections in `tfm_s.map`. It no longer fetches tf-m-extras or
  builds the non-secure stub. The Cortex-M docs put the partition beside the
  stub's 580 B of flash and 576 B of RAM, keep the row #590 `TZ=1` image as the
  frozen SAU and NSC fixture, give tfw-boot no row on the TF-M boards ("none;
  BL2 is MCUboot") and cite #608 for the secure world.
- **CI's tfm-secure job reports the DICE partition's flash and RAM** (#608
  slice 8). After the build and size check it runs `scripts/tfm-measure.sh
  --dice-build` on the tree `make tfm-secure` built (only the base tree is
  built again) and writes the table to the job summary; a failed measurement
  fails the job. `--dice-build DIR` is new. The Cortex-M docs give no partition
  figure until a green run reports one.
