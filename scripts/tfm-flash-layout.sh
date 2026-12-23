#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Print where BL2, the secure image and the non-secure image go in flash, from
# the TF-M build in WORK (row #608 slice 9; make tfm-flash).
#
# scripts/tfm-flash-layout.sh PLATFORM WORK S_BASE NS_BASE
#
# The offsets are TF-M's own: the platform's flash_layout.h in WORK's TF-M
# checkout, through the C preprocessor with the build's MCUBOOT_IMAGE_NUMBER
# (WORK/build/CMakeCache.txt), so no address is written down a second time
# here. S_BASE and NS_BASE are the part's flash aliases (the board's
# profile.mk): BL2 and the secure image are written through the secure alias,
# the non-secure image through the non-secure one. Output, one per line:
#   BL2_AT=0x...  S_AT=0x...  NS_AT=0x...  BL2_SETS_OB=0|1
# BL2_SETS_OB is 1 when the platform's boot_hal_cfg.h defines
# TFM_ENABLE_SET_OB: ST's BL2 then programs option bytes itself on its first
# boot (the secure watermarks, WRP and HDP; TF-M v2.3.1's
# stm32h5xx/bl2/low_level_security.c, LL_SECU_CheckStaticProtections), and
# make tfm-flash refuses the set. The headers boot_hal_cfg.h includes (the HAL)
# are read as empty: only its own defines decide.
# The macro names are TF-M v2.3.1's for stm/stm32h573i_dk (FLASH_AREA_BL2_OFFSET,
# FLASH_AREA_0_OFFSET for the secure image, FLASH_AREA_1_OFFSET for the
# non-secure one); CI's tfm-secure job runs this on that checkout (make
# tfm-layout). A platform that names them otherwise stops here. TFM_LAYOUT_CPP and TFM_LAYOUT_CFLAGS override the
# preprocessor and add include paths.
set -euo pipefail

die() { echo "tfm-flash-layout: $*" >&2; exit 1; }

[ $# -eq 4 ] || die "usage: tfm-flash-layout.sh PLATFORM WORK S_BASE NS_BASE"
PLATFORM=$1 WORK=$2 S_BASE=$3 NS_BASE=$4

CACHE=$WORK/build/CMakeCache.txt
[ -f "$CACHE" ] || die "no $CACHE: run make tfm-secure first"
images=
while IFS= read -r line; do
	case "$line" in MCUBOOT_IMAGE_NUMBER:*=*) images=${line#*=} ;; esac
done <"$CACHE"
[ "$images" = 2 ] ||
	die "the build has MCUBOOT_IMAGE_NUMBER '$images', not 2: BL2, the secure and the non-secure image are written as three only with two MCUboot images"

PLATDIR=$WORK/tf-m/platform/ext/target/$PLATFORM
[ -d "$PLATDIR" ] || die "no $PLATDIR in the TF-M checkout"
layouts=()
while IFS= read -r -d '' f; do layouts+=("$f"); done < <(find "$PLATDIR" -name flash_layout.h -print0)
[ ${#layouts[@]} -eq 1 ] || die "${#layouts[@]} flash_layout.h under $PLATDIR, want 1"
LAYOUT=${layouts[0]}

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
printf '#include "flash_layout.h"\nBL2_OFF= FLASH_AREA_BL2_OFFSET\nS_OFF= FLASH_AREA_0_OFFSET\nNS_OFF= FLASH_AREA_1_OFFSET\n' >"$tmp/layout.c"
# shellcheck disable=SC2086 # TFM_LAYOUT_CFLAGS is a list of flags
${TFM_LAYOUT_CPP:-cc -E -P} -DBL2 -DMCUBOOT_IMAGE_NUMBER="$images" \
	-I"$(dirname "$LAYOUT")" -I"$PLATDIR" ${TFM_LAYOUT_CFLAGS:-} "$tmp/layout.c" >"$tmp/out" ||
	die "the preprocessor failed on $LAYOUT"

# value NAME: the preprocessed expression, integer suffixes dropped, evaluated.
value() {
	local line expr
	while IFS= read -r line; do
		case "$line" in "$1= "*) expr=${line#"$1= "} ;; esac
	done <"$tmp/out"
	[ -n "${expr:-}" ] || die "no $1 line in the preprocessed layout"
	case "$expr" in *FLASH_AREA_*) die "$LAYOUT does not define ${expr%% *}" ;; esac
	expr=$(printf '%s' "$expr" | tr -d 'uUlL')
	case "$expr" in *[!0-9a-fA-FxX\ \(\)+*-]*) die "$1 is not an integer expression: $expr" ;; esac
	echo $((expr))
}

cfgs=()
while IFS= read -r -d '' f; do cfgs+=("$f"); done < <(find "$PLATDIR" -name boot_hal_cfg.h -print0)
[ ${#cfgs[@]} -eq 1 ] || die "${#cfgs[@]} boot_hal_cfg.h under $PLATDIR, want 1"
mkdir "$tmp/stub"
while IFS= read -r line; do
	case "$line" in
	*'#'*include*'"'*'"'*) h=${line#*\"} h=${h%%\"*} ;;
	*'#'*include*'<'*'>'*) h=${line#*<} h=${h%%>*} ;;
	*) continue ;;
	esac
	case "$h" in */* | .*) continue ;; esac
	: >"$tmp/stub/$h"
done <"${cfgs[0]}"
printf '#include "boot_hal_cfg.h"\n#ifdef TFM_ENABLE_SET_OB\nSETS_OB= 1\n#else\nSETS_OB= 0\n#endif\n' >"$tmp/ob.c"
# shellcheck disable=SC2086 # TFM_LAYOUT_CFLAGS is a list of flags
${TFM_LAYOUT_CPP:-cc -E -P} -DBL2 -I"$tmp/stub" -I"$(dirname "${cfgs[0]}")" ${TFM_LAYOUT_CFLAGS:-} "$tmp/ob.c" >"$tmp/ob" ||
	die "the preprocessor failed on ${cfgs[0]}"
sets_ob=
while IFS= read -r line; do
	case "$line" in "SETS_OB= "[01]) sets_ob=${line#"SETS_OB= "} ;; esac
done <"$tmp/ob"
[ -n "$sets_ob" ] || die "no SETS_OB line from ${cfgs[0]}"

bl2=$(value BL2_OFF)
s=$(value S_OFF)
ns=$(value NS_OFF)
printf 'BL2_AT=0x%08X\nS_AT=0x%08X\nNS_AT=0x%08X\nBL2_SETS_OB=%s\n' $((S_BASE + bl2)) $((S_BASE + s)) $((NS_BASE + ns)) "$sets_ob"
