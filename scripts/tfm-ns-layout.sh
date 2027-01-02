#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# scripts/tfm-ns-layout.sh [WORK]
#
# Prints the non-secure image's region of one TF-M build (#608 slice 9), one
# NAME=0xVALUE line each:
#
#   NS_CODE_START NS_CODE_SIZE NS_DATA_START NS_DATA_SIZE
#
# read from the platform's region_defs.h, in its partition/ directory or, as
# the STM32 platforms have it, in include/, in the TF-M checkout
# WORK/tf-m (default WORK: $TFM_WORK), through the C preprocessor, with the
# definitions the build in WORK/build configured (its CMakeCache.txt: the
# platform, BL2, MCUBOOT_IMAGE_NUMBER, BL2_HEADER_SIZE and BL2_TRAILER_SIZE), so the numbers are the build's and
# none is written down here. make tfm-ns-image links our firmware at them.
#
# TFM_CPP names the preprocessor (default cpp). A macro that is not defined,
# or that does not come out as a number, stops the script with its name.
set -euo pipefail

die() { echo "tfm-ns-layout: $*" >&2; exit 1; }

WORK=${1:-${TFM_WORK:-}}
[ -n "$WORK" ] || die "usage: tfm-ns-layout.sh WORK (or TFM_WORK), the directory make tfm-secure or make tfm-secure-dev built in"
TFM=$WORK/tf-m
CACHE=$WORK/build/CMakeCache.txt
[ -d "$TFM" ] || die "no TF-M checkout at $TFM (make tfm-secure or make tfm-secure-dev, with TFM_WORK=$WORK)"
[ -f "$CACHE" ] || die "no TF-M build cache at $CACHE (make tfm-secure or make tfm-secure-dev, with TFM_WORK=$WORK)"

# One cache entry's value: NAME:TYPE=VALUE.
cache() {
	local line
	while IFS= read -r line; do
		case "$line" in
		"$1":*=*) echo "${line#*=}"; return 0 ;;
		esac
	done <"$CACHE"
	return 1
}

PLATFORM=$(cache TFM_PLATFORM) || die "TFM_PLATFORM is not in $CACHE"
case "$PLATFORM" in
/*) PLAT_DIR=$PLATFORM ;;
*) PLAT_DIR=$TFM/platform/ext/target/$PLATFORM ;;
esac
REGION_DIR=
for d in partition include; do
	[ -f "$PLAT_DIR/$d/region_defs.h" ] || continue
	[ -z "$REGION_DIR" ] || die "two region_defs.h under $PLAT_DIR: $REGION_DIR and $PLAT_DIR/$d"
	REGION_DIR=$PLAT_DIR/$d
done
[ -n "$REGION_DIR" ] || die "no partition/region_defs.h or include/region_defs.h under $PLAT_DIR"

DEFS=()
case "$(cache BL2 || true)" in
ON | on | TRUE | true | 1) DEFS+=(-DBL2) ;;
esac
# BL2's header and trailer sizes are CMake cache variables TF-M passes as
# compile definitions, not macros of a header; the region's start and size
# are written in them.
for v in MCUBOOT_IMAGE_NUMBER BL2_HEADER_SIZE BL2_TRAILER_SIZE; do
	if n=$(cache "$v"); then
		DEFS+=("-D$v=$n")
	fi
done

NAMES=(NS_CODE_START NS_CODE_SIZE NS_DATA_START NS_DATA_SIZE)
src='#include "region_defs.h"'$'\n'
for name in "${NAMES[@]}"; do
	src+="tfw_layout_$name=$name"$'\n'
done

out=$(printf '%s' "$src" | "${TFM_CPP:-cpp}" -P -undef -x c "${DEFS[@]}" \
	-I"$REGION_DIR" -I"$PLAT_DIR" -I"$TFM/platform/include" -) ||
	die "the preprocessor failed on $REGION_DIR/region_defs.h"

result=
for name in "${NAMES[@]}"; do
	expr=
	while IFS= read -r line; do
		case "$line" in
		"tfw_layout_$name="*) expr=${line#*=} ;;
		esac
	done <<<"$out"
	expr=${expr//[[:space:]]/}
	[ -n "$expr" ] && [ "$expr" != "$name" ] || die "$name is not defined by $REGION_DIR/region_defs.h"
	# Only numbers, their U and L suffixes, parentheses and operators: any
	# name left in the expansion is a macro the build did not define.
	[[ "$expr" =~ ^[0-9a-fA-FxXuUlL()+*/%\<\>\&\|~^-]+$ ]] || die "$name does not expand to a number: $expr"
	expr=${expr//[uUlL]/}
	val=$( (echo $((expr))) 2>/dev/null) || die "$name does not evaluate: $expr"
	result+=$(printf '%s=0x%X' "$name" "$val")$'\n'
done
# All four or none: a make recipe reads the lines as a whole.
printf '%s' "$result"
