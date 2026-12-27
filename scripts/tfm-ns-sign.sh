#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# scripts/tfm-ns-sign.sh WORK IN OUT
#
# Signs the non-secure image IN for BL2's non-secure slot of the TF-M build in
# WORK (#608 slice 9e; make tfm-ns-image), writing OUT. The arguments are the
# ones the build's api_ns export signs a non-secure image with (its
# CMakeLists.txt, MCUBOOT_IMAGE_NUMBER > 1): the export's wrapper, layout and
# non-secure key, and the MCUboot settings of its cmake/spe_config.cmake, so
# BL2 takes the image as it takes test/tfm/ns_dice_smoke's. That key is the
# build's development key (plan Q8), never a provisioned one. The wrapper runs
# under WORK/venv's Python (TFM_PYTHON overrides).
set -euo pipefail

die() { echo "tfm-ns-sign: $*" >&2; exit 1; }

[ $# -eq 3 ] || die "usage: tfm-ns-sign.sh WORK IN OUT"
# Every path is made absolute here: the wrapper runs after a cd into the
# export, so a relative WORK (TFM_WORK=../tfm) or TFM_PYTHON would name a
# file under that directory. A TFM_PYTHON without a slash stays a PATH lookup.
# -s keeps symlinks: a venv's bin/python is one, and the interpreter it names
# finds the venv (and TF-M's Python tools) only when started by that name.
work=$(realpath -ms "$1") in=$2 out=$3
py=${TFM_PYTHON:-$work/venv/bin/python}
case $py in
*/*) py=$(realpath -ms "$py") ;;
esac
api=$work/build/api_ns
spe=$api/cmake/spe_config.cmake
[ -f "$spe" ] || die "no api_ns export at $api (make tfm-secure-dev TFM_WORK=$work)"
[ -f "$in" ] || die "no image $in"

# One set(NAME VALUE) of spe_config.cmake, the value's first word.
cfg() {
	local line rest
	while IFS= read -r line; do
		case $line in
		"set($1 "*)
			rest=${line#"set($1"}
			rest=${rest%%)*}
			read -r rest _ <<<"$rest"
			echo "$rest"
			return 0
			;;
		esac
	done <"$spe"
	return 1
}
on() { case ${1^^} in ON | TRUE | YES | 1) return 0 ;; esac; return 1; }

n=$(cfg MCUBOOT_IMAGE_NUMBER) || die "MCUBOOT_IMAGE_NUMBER is not in $spe"
[ "$n" -gt 1 ] || die "MCUBOOT_IMAGE_NUMBER is $n: the build signs one combined image, not a non-secure one"
for v in MCUBOOT_IMAGE_VERSION_NS MCUBOOT_ALIGN_VAL BL2_HEADER_SIZE MCUBOOT_SECURITY_COUNTER_NS \
	MCUBOOT_ENC_KEY_LEN MCUBOOT_S_IMAGE_MIN_VER; do
	cfg "$v" >/dev/null || die "$v is not in $spe"
done

args=(--version "$(cfg MCUBOOT_IMAGE_VERSION_NS)"
	--layout "$api/image_signing/layout_files/signing_layout_ns.o"
	--key "$api/image_signing/keys/image_ns_signing_private_key.pem")
if on "$(cfg MCUBOOT_HW_KEY || echo OFF)"; then
	args+=(--public-key-format full)
else
	args+=(--public-key-format hash)
fi
args+=(--align "$(cfg MCUBOOT_ALIGN_VAL)" --pad --pad-header
	-H "$(cfg BL2_HEADER_SIZE)" -s "$(cfg MCUBOOT_SECURITY_COUNTER_NS)"
	-L "$(cfg MCUBOOT_ENC_KEY_LEN)" -d "(0, $(cfg MCUBOOT_S_IMAGE_MIN_VER))")
[ "$(cfg MCUBOOT_UPGRADE_STRATEGY || true)" != OVERWRITE_ONLY ] || args+=(--overwrite-only)
! on "$(cfg MCUBOOT_CONFIRM_IMAGE || echo OFF)" || args+=(--confirm)
! on "$(cfg MCUBOOT_ENC_IMAGES || echo OFF)" || die "MCUBOOT_ENC_IMAGES is on: an encrypted image is not signed here"
! on "$(cfg MCUBOOT_IMAGE_BINDING || echo OFF)" || die "MCUBOOT_IMAGE_BINDING is on: a bound image is not signed here"
! on "$(cfg MCUBOOT_MEASURED_BOOT || echo OFF)" || args+=(--measured-boot-record)
if on "$(cfg MCUBOOT_BUILTIN_KEY || echo OFF)"; then
	id=$(cfg TFM_NS_KEY_ID) || die "MCUBOOT_BUILTIN_KEY is on and TFM_NS_KEY_ID is not in $spe"
	args+=(--psa-key-ids "$id")
fi

in=$(realpath "$in")
out=$(realpath -m "$out")
# The export's wrapper imports its siblings (imgtool, macro_parser) from its
# own directory, where the export runs it.
cd "$api/image_signing/scripts"
"$py" wrapper.py "${args[@]}" "$in" "$out"
