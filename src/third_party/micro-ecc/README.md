# micro-ecc, vendored

- Upstream: https://github.com/kmackay/micro-ecc
- Tag: `v1.2`
- Commit: `541b3a78026420a3e369c4c9281c396b5e531113` (2024-11-13)
- Licence: BSD-2-Clause, upstream's `LICENSE.txt` committed unchanged as
  `LICENSE.micro-ecc.txt` (Unity owns the name `LICENSE.txt` in
  `make verify-vendor`).
- Pinned by hash in `test/third_party/MANIFEST.md`. This one copy also serves the
  host ATECC608A model (`test/model/atecc608a.c`, `mk/host.mk`).

Files are copied from that commit, byte for byte except the local changes below: `uECC.c`, `uECC.h`,
`uECC_vli.h`, `types.h`, `curve-specific.inc`, `platform-specific.inc`,
`asm_avr.inc`. The unrolled `asm_avr_mult_square.inc` (930 KB, only used at
`uECC_OPTIMIZATION_LEVEL` 3) is not vendored. `asm_arm.inc` is not vendored
either: `uECC.c` includes it when it detects an ARM compiler, so an ARM build
must set `-DuECC_PLATFORM=uECC_arch_other`, as `mk/arch/cortex-m.mk` does
(`ARCH_UECC_CFLAGS`), and gets the portable C.

tfw-boot links it as `BOOT_SIG=p256-soft` (`boot/verify/verify_p256_soft.c`,
issue #130): secp256r1 only, verify only, no compressed points. The
configuration is set by `-D` flags in `mk/boot.mk`; no file here is edited for
it.

## Local changes

- `patches/0001-verify-shamir-doubling-and-infinity.patch`, in `uECC.c`
  `uECC_verify`. The joint u1·G + u2·Q loop adds with the co-Z formula
  `XYcZ_add`, which handles neither R == T nor R at infinity. Upstream
  rejects two valid Wycheproof P-256 / SHA-256 P1363 signatures (FIPS 186-5
  §6.4.2 requires a verifier to accept every valid one):
  - tcId 60 (EdgeCaseShamirMultiplication): R == -T at bit 8 makes R the
    point at infinity, and the additions at bits 1 and 0 are then made to it;
  - tcId 210 (extreme value for k and s^-1): R == T at bit 0.

  The patch takes the identity path (R + T = T when Z = 0) and the doubling
  path (R == T). Verify takes public inputs only, so the branches leak nothing.
  Upstream: open issues https://github.com/kmackay/micro-ecc/issues/141 and
  https://github.com/kmackay/micro-ecc/issues/196; no fix in its history up to
  541b3a7 (checked 2026-10-17).
- `patches/0002-ladder-yield-hook.patch`, in `uECC.c` `EccPoint_mult` and
  `uECC.h` (#584). A software P-256 sign takes about 26 s at 64 MHz and holds a
  single-threaded main loop for all of it. The Montgomery ladder now calls a
  hook set by `uECC_set_yield` after every step; the call sits at the same
  place on every step whatever the scalar's bits, and NULL (the default, and
  every build but the signer's) is upstream's loop. `src/crypto/deviceid_p256.c`
  sets it to `tfw_sign_yield` for the length of a sign; the STM32H5 ETH_MAC
  image runs the scheduler's deadline sweep there.
- `patches/0003-avr-asm-add-sub-one-curve.patch`, in `asm_avr.inc`
  `uECC_vli_add` and `uECC_vli_sub` (`uECC_OPTIMIZATION_LEVEL` >= 2, #55).
  Each loads Z, its result pointer, only in the computed-jump table, and the
  table is compiled only when more than one curve is built
  (`uECC_MAX_WORDS != uECC_MIN_WORDS`). With secp256r1 alone, as every build
  here is, Z is whatever the caller left in r30:r31 and the sum is stored
  there: on the 2560 the first public-key multiplication overwrote its own
  return address (found with `make p256-stages-run`). The patch
  loads Z from the result in the one-curve branch.
- `patches/0004-avr-asm-memory-clobber.patch`, in `asm_avr.inc` (#55): the
  clobber list of every block the build compiles (level 2's clear, set,
  right shift, add and subtract; the "small" add, subtract, multiply and
  square every level links) gains `"memory"`. Each block loads and stores
  through pointers it receives in registers, which tells the compiler nothing
  about the bytes behind them, so with `-flto` it kept values in registers
  across a call that had rewritten them and moved stores past one that read
  them. On the 2560 level 2's and level 1's signatures did not verify and
  their public points were wrong; `make uecc-avr-vectors-run` checks the add
  and subtract edges and RFC 6979 A.2.5's key and signature at both levels,
  and failed at its first check before the patch. Level 3's blocks and the
  other curves' reductions are not compiled here and are left as upstream.
- `patches/0005-declare-sign-with-k.patch`, in `uECC.h` and in the comment of
  `uECC.c` `uECC_sign_with_k`. Upstream defines that function, which signs with
  the caller's k, and declares it nowhere. `src/crypto/deviceid_p256.c` signs
  through it with the k that RFC 6979 derives, so `uECC.h` declares it. No code
  changes.
