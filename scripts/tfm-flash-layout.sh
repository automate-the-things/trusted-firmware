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
#   BL2_AT=0x...  S_AT=0x...  NS_AT=0x...  BL2_SETS_OB=0|1  BL2_PROTECTED=0|1
# BL2_SETS_OB is 1 when the build compiled BL2 with TFM_ENABLE_SET_OB defined
# (the platform's boot_hal_cfg.h under the build's own flags): ST's BL2 then
# programs option bytes itself on its first boot (the secure watermarks, WRP
# and HDP; TF-M v2.3.1's stm32h5xx/bl2/low_level_security.c,
# LL_SECU_CheckStaticProtections), and make tfm-flash refuses the set. The
# answer is scripts/tfm-build-sets-ob.py's, from the compile commands the build
# recorded in WORK/build/compile_commands.json; a build that left none, or none
# of a file that uses the flag, answers 1.
# BL2_PROTECTED is 1 only when the same record shows BL2 compiled with both
# TFM_WRP_PROTECT_ENABLE and TFM_HDP_PROTECT_ENABLE: it then starts only with
# WRP and HDP on its own pages. 0, and no record answers 0, is a development BL2.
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
[ -f "$CACHE" ] || die "no $CACHE: run make tfm-secure-dev or make tfm-secure first"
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
# The build's own answer (scripts/tfm-build-sets-ob.py): the compile command of each file that names
# TFM_ENABLE_SET_OB, from the build's compile_commands.json; no record answers 1.
sets_ob=$(python3 -B "$(dirname "$0")/tfm-build-sets-ob.py" "$WORK/build" TFM_ENABLE_SET_OB) ||
	die "cannot tell whether the build's BL2 defines TFM_ENABLE_SET_OB"
case "$sets_ob" in 0 | 1) ;; *) die "tfm-build-sets-ob.py answered '$sets_ob', not 0 or 1" ;; esac
protected=$(python3 -B "$(dirname "$0")/tfm-build-sets-ob.py" --all "$WORK/build" \
	TFM_WRP_PROTECT_ENABLE TFM_HDP_PROTECT_ENABLE) ||
	die "cannot tell whether the build's BL2 wants WRP and HDP"
case "$protected" in 0 | 1) ;; *) die "tfm-build-sets-ob.py answered '$protected', not 0 or 1" ;; esac

bl2=$(value BL2_OFF)
s=$(value S_OFF)
ns=$(value NS_OFF)
printf 'BL2_AT=0x%08X\nS_AT=0x%08X\nNS_AT=0x%08X\nBL2_SETS_OB=%s\nBL2_PROTECTED=%s\n' \
	$((S_BASE + bl2)) $((S_BASE + s)) $((NS_BASE + ns)) "$sets_ob" "$protected"
