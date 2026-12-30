#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The DICE partition under TF-M's own arm/mps2/an521 platform, no platform
# code of ours, booted on QEMU's mps2-an521 (row #608 slice 9a; the plan's
# Q4, docs/plans/608.md). The tfm-secure job's "DICE smoke on QEMU
# mps2-an521" step runs it in the toolchain image.
#
# scripts/tfm-qemu-smoke.sh [WORK]
#
# WORK (default /var/tmp/tfm-work) holds the job's TF-M fetch (WORK/tf-m)
# and venv (WORK/venv); the an521 tree reuses both through links in
# WORK/an521. It derives the host's expected key (make tfm-smoke-expected),
# builds the an521 secure image with the development inputs
# (scripts/tfm-build.sh --dev-inputs), builds the non-secure smoke image
# (test/tfm/ns_dice_smoke) against its api_ns export, logging the configure
# and build to WORK/an521/logs/ns-{configure,build}.log, and boots BL2, the
# secure image and the smoke image with scripts/tfm-qemu-run.sh, which
# passes only on the smoke's PASS line. The smoke asks for TF-M's attestation
# token itself and passes only when that is refused. An image cannot hold its
# own hash, so the evidence is compared with the signed smoke image's here on
# the host (make tfm-image-expected, scripts/tfm-smoke-attest-check.py).
set -euo pipefail

work=${1:-/var/tmp/tfm-work}
an521=$work/an521

# The header's path is the one make prints, so HOST_DIR stays make's.
expected=$(make --no-print-directory tfm-smoke-expected)
expected=${expected##*tfm-smoke-expected: }
[ -f "$expected" ] || { echo "tfm-qemu-smoke: no expected header $expected" >&2; exit 1; }
mkdir -p "$an521"
ln -sfn "$work/tf-m" "$an521/tf-m"
ln -sfn "$work/venv" "$an521/venv"
scripts/tfm-build.sh --dev-inputs arm/mps2/an521 "$an521"
# The api_ns tree signs the smoke image with mcuboot_imagesign_wrapper, a
# console script of the venv.
export PATH="$work/venv/bin:$PATH"
"$work/venv/bin/cmake" -S test/tfm/ns_dice_smoke -B "$an521/ns" -G Ninja \
	-DCMAKE_MAKE_PROGRAM="$work/venv/bin/ninja" \
	-DCONFIG_SPE_PATH="$an521/build/api_ns" \
	-DTFW_SMOKE_EXPECTED_DIR="${expected%/*}" \
	-DPython3_EXECUTABLE="$work/venv/bin/python" \
	>"$an521/logs/ns-configure.log" 2>&1
"$work/venv/bin/cmake" --build "$an521/ns" >"$an521/logs/ns-build.log" 2>&1
signed=$an521/ns/bin/tfw_dice_smoke_signed.bin
expected=$(make --no-print-directory tfm-image-expected TFM_SIGNED="$signed")
expected=${expected##*tfm-image-expected: }
[ -f "$expected" ] || { echo "tfm-qemu-smoke: no expected header $expected" >&2; exit 1; }
TFM_QEMU_LOG="$an521/logs/qemu.log" scripts/tfm-qemu-run.sh "$an521/build/bin/bl2.axf" \
	"$an521/build/bin/tfm_s_signed.bin@0x10080000" \
	"$signed@0x10100000"
"$work/venv/bin/python" scripts/tfm-smoke-attest-check.py "$an521/logs/qemu.log" "$expected"
