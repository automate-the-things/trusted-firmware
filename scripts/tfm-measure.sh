#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Measure the flash and RAM footprint of TF-M v2.3.1, Profile Medium with BL2
# (MCUboot), on the STM32H573I-DK, with our DICE partition (src/tz/tfm) and
# without it (row #608 slice 8, ADR #15 follow-up F1).
#
# scripts/tfm-measure.sh [--dice-build DIR] [WORK]
#
# --dice-build DIR takes the dice tree from DIR, a tree scripts/tfm-build.sh
# built without --dev-inputs (make tfm-secure; the same flags as the dice
# build below), and builds only base: CI's tfm-secure job measures the tree it
# has just built and checked.
#
# Two secure trees, both without TF-M's dummy provisioning data: base, without
# TF-M's Initial Attestation service, and dice, with the partition and the
# service it reads the image hashes from, built as scripts/tfm-build.sh builds
# them (no development inputs, the service closed to the non-secure side).
#
# Two figures: the secure image's growth over base, which is what the partition
# costs with all it brings, the attestation service included; and the
# partition's own input
# sections in the secure image's link map (bin/tfm_s.map), summed over the
# objects of libtfm_app_rot_partition_tfw_dice.a.
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
REPO=$(dirname "$HERE")
PARTITION=$REPO/src/tz/tfm
PARTITION_LIB=libtfm_app_rot_partition_tfw_dice.a

# The pins and fetch, shared with scripts/tfm-build.sh.
# shellcheck source=scripts/tfm-pins.sh
. "$HERE/tfm-pins.sh"
PLATFORM=stm/stm32h573i_dk
PROFILE=profile_medium
BUILD_TYPE=MinSizeRel

die() { echo "tfm-measure: $*" >&2; exit 1; }
step() { echo "tfm-measure: $*" >&2; }

DICE_BUILD=
if [ "${1:-}" = --dice-build ]; then
	[ -n "${2:-}" ] || die "usage: tfm-measure.sh [--dice-build DIR] [WORK]"
	[ -d "$2" ] || die "no dice build tree $2"
	DICE_BUILD=$(cd "$2" && pwd -P)
	shift 2
fi

WORK=${1:-/tmp/tfm-measure}
mkdir -p "$WORK"
WORK=$(cd "$WORK" && pwd -P)
LOGS=$WORK/logs
mkdir -p "$LOGS"

command -v arm-none-eabi-gcc >/dev/null || die "arm-none-eabi-gcc not found"
command -v arm-none-eabi-size >/dev/null || die "arm-none-eabi-size not found"

step "fetching TF-M $TFM_TAG"
fetch "$WORK/tf-m" "$TFM_URL" "$TFM_TAG" "$TFM_COMMIT"

step "installing CMake $CMAKE_PIN and TF-M's Python tools"
if [ ! -x "$WORK/venv/bin/python" ]; then
	python3 -m venv "$WORK/venv"
fi
"$WORK/venv/bin/pip" install -q "cmake==$CMAKE_PIN" "ninja==$NINJA_PIN" \
	"$WORK/tf-m" >"$LOGS/pip.log" 2>&1 ||
	die "pip install failed; see $LOGS/pip.log"
export PATH="$WORK/venv/bin:$PATH"

# secure NAME [extra cmake args]: configure and build one secure tree.
secure() {
	local name=$1
	shift
	step "building the secure side ($name)"
	cmake -S "$WORK/tf-m" -B "$WORK/build-$name" -G Ninja \
		-DTFM_PLATFORM="$PLATFORM" \
		-DTFM_PROFILE="$PROFILE" \
		-DTFM_TOOLCHAIN_FILE="$WORK/tf-m/toolchain_GNUARM.cmake" \
		-DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
		-DTFM_DUMMY_PROVISIONING=OFF \
		"$@" >"$LOGS/configure-$name.log" 2>&1 ||
		die "configure $name failed; see $LOGS/configure-$name.log"
	cmake --build "$WORK/build-$name" -- install \
		>"$LOGS/build-$name.log" 2>&1 ||
		die "build $name failed; see $LOGS/build-$name.log"
}

secure base -DTFM_PARTITION_INITIAL_ATTESTATION=OFF
if [ -z "$DICE_BUILD" ]; then
	MANIFEST_LIST=$(python3 -B "$HERE/tfm-attest-manifest.py" "$WORK/tf-m" "$WORK/attest") ||
		die "cannot close TF-M's attestation service to the non-secure side"
	secure dice \
		-DTFM_PARTITION_INITIAL_ATTESTATION=ON \
		-DTFM_MANIFEST_LIST="$MANIFEST_LIST" \
		-DTFW_PARTITION_DICE=ON \
		-DTFW_DICE_DEV_INPUTS=OFF \
		-DTFM_EXTRA_MANIFEST_LIST_FILES="$PARTITION/manifest_list.yaml" \
		-DTFM_EXTRA_PARTITION_PATHS="$PARTITION"
	DICE_BUILD=$WORK/build-dice
else
	step "the dice tree is $DICE_BUILD (not rebuilt)"
fi

# berkeley ELF: prints "text data bss" from arm-none-eabi-size.
berkeley() {
	local text data bss rest
	read -r text data bss rest < <(arm-none-eabi-size -B "$1" | tail -n 1)
	echo "$text $data $bss"
}

# mapsize MAP LIB: prints "text data bss", the sizes of LIB's input sections
# in a GNU ld map, counted only under "Linker script and memory map" (the
# discarded list is not linked). text = .text*, .rodata*, .ARM.extab*,
# .ARM.exidx*; data = .data*; bss = .bss*, .noinit*, COMMON. A section name
# too long for its column is printed alone, its address, size and file on the
# next line. Unallocated sections (.debug_*, .comment) are not counted.
mapsize() {
	awk -v lib="$2" '
	function hex(s,   i, c, n) {
		n = 0
		s = tolower(substr(s, 3))
		for (i = 1; i <= length(s); i++) {
			c = index("0123456789abcdef", substr(s, i, 1))
			if (c == 0) return -1
			n = n * 16 + c - 1
		}
		return n
	}
	function add(name, size, file) {
		if (index(file, lib "(") == 0 || size < 0) return
		if (name ~ /^\.(text|rodata|ARM\.extab|ARM\.exidx)/) t += size
		else if (name ~ /^\.data/) d += size
		else if (name ~ /^\.(bss|noinit)/ || name == "COMMON") b += size
	}
	BEGIN { t = d = b = 0; on = 0; pending = "" }
	/^Linker script and memory map/ { on = 1; next }
	!on { next }
	/^[^ ]/ { pending = ""; next }
	{
		if ($1 ~ /^0x/) {
			if (pending != "" && NF >= 3 && $2 ~ /^0x/) add(pending, hex($2), $3)
			pending = ""
		} else if ($1 ~ /^\./ || $1 == "COMMON") {
			if (NF == 1) pending = $1
			else {
				pending = ""
				if (NF >= 4 && $2 ~ /^0x/ && $3 ~ /^0x/) add($1, hex($3), $4)
			}
		} else pending = ""
	}
	END { printf "%d %d %d\n", t, d, b }
	' "$1"
}

kib() { printf '%d.%d' $(($1 / 1024)) $((($1 % 1024) * 10 / 1024)); }

# row LABEL TEXT DATA BSS: one table row; flash = text + data (the data
# section's load image), RAM = data + bss.
row() {
	local flash=$(($2 + $3)) ram=$(($3 + $4))
	printf '| %s | %d | %d | %d | %d (%s KiB) | %d (%s KiB) |\n' \
		"$1" "$2" "$3" "$4" "$flash" "$(kib "$flash")" "$ram" "$(kib "$ram")"
}

MAP=$DICE_BUILD/bin/tfm_s.map
[ -f "$MAP" ] || die "no $MAP after the build"

read -r bt bd bb < <(berkeley "$WORK/build-base/bin/bl2.axf")
read -r st sd sb < <(berkeley "$WORK/build-base/bin/tfm_s.axf")
read -r pt pd pb < <(berkeley "$DICE_BUILD/bin/tfm_s.axf")
read -r mt md mb < <(mapsize "$MAP" "$PARTITION_LIB")

[ $((pt + pd)) -gt $((st + sd)) ] ||
	die "the dice build's secure image is no larger than base: the partition was not linked"
[ $((mt + md + mb)) -gt 0 ] ||
	die "no input sections from $PARTITION_LIB in $MAP"

echo "TF-M $TFM_TAG ($TFM_COMMIT)"
echo "platform $PLATFORM, $PROFILE, BL2 on, Initial Attestation with the DICE partition only, CMAKE_BUILD_TYPE=$BUILD_TYPE"
echo "$(arm-none-eabi-gcc --version | head -n 1); cmake $CMAKE_PIN"
echo
echo "| Image | text | data | bss | flash, bytes | RAM, bytes |"
echo "|---|---|---|---|---|---|"
row "BL2 (MCUboot)" "$bt" "$bd" "$bb"
row "secure image, Profile Medium" "$st" "$sd" "$sb"
row "secure image with the DICE partition" "$pt" "$pd" "$pb"
row "the DICE partition and the attestation service (difference)" $((pt - st)) $((pd - sd)) $((pb - sb))
row "the DICE partition (link map, $PARTITION_LIB)" "$mt" "$md" "$mb"
row "BL2 + secure image with the DICE partition" $((bt + pt)) $((bd + pd)) $((bb + pb))
