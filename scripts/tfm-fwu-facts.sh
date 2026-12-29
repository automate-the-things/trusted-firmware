#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# scripts/tfm-fwu-facts.sh WORK
#
# What the update path needs of the TF-M build in WORK (scripts/tfm-build.sh),
# read from the api_ns tree that build exported, never from the source or the
# arguments: the Firmware Update partition is on, MCUboot's upgrade strategy
# can revert, the non-secure image is a component of its own, and the
# installed psa/update.h declares the PSA Firmware Update API 1.0 calls, the
# component states and the largest write. It prints the facts it read. A
# missing file, a missing name or a value it does not know is a refusal that
# names the fact (#1692).
set -euo pipefail

die() { echo "tfm-fwu-facts: $*" >&2; exit 1; }

[ $# -eq 1 ] && [ -n "$1" ] || die "usage: tfm-fwu-facts.sh WORK"
api=$1/build/api_ns
spe=$api/cmake/spe_config.cmake
include=$api/interface/include
header=$include/psa/update.h
[ -f "$spe" ] || die "no exported configuration $spe"

# cfg NAME: the first word of NAME's set(NAME VALUE ...) in spe_config.cmake,
# without its quotes.
cfg() {
	local line value
	line=$(grep -m 1 -E "^[[:space:]]*set\($1[[:space:]]" "$spe") || die "$1 is not in $spe"
	read -r _ value _ <<<"${line%%)*}"
	value=${value//\"/}
	[ -n "$value" ] || die "$1 has no value in $spe"
	echo "$value"
}

# define NAME PATH: the first word of NAME's #define in PATH, a header or a
# directory of headers.
define() {
	local lines value
	lines=$(grep -rhE "^[[:space:]]*#define[[:space:]]+$1([[:space:]]|\$)" "$2") ||
		die "$1 is not defined in $2"
	read -r _ _ value _ <<<"$lines"
	[ -n "$value" ] || die "$1 has no value in $2"
	echo "$value"
}

# number NAME VALUE: VALUE without its parentheses and integer suffix, refused
# when it is not a number.
number() {
	local n=${2//[()]/}
	n=${n%%[uUlL]*}
	[[ $n =~ ^(0[xX][0-9a-fA-F]+|[0-9]+)$ ]] || die "$1 is $2, not a number"
	echo "$n"
}

partition=$(cfg TFM_PARTITION_FIRMWARE_UPDATE)
case ${partition^^} in
ON | TRUE | YES | 1) ;;
*) die "TFM_PARTITION_FIRMWARE_UPDATE is $partition: the Firmware Update partition is not in the build" ;;
esac

strategy=$(cfg MCUBOOT_UPGRADE_STRATEGY)
case $strategy in
SWAP_USING_SCRATCH | SWAP_USING_MOVE) ;;
*) die "MCUBOOT_UPGRADE_STRATEGY is $strategy, not a strategy known to revert" ;;
esac

images=$(cfg MCUBOOT_IMAGE_NUMBER)
images=$(number MCUBOOT_IMAGE_NUMBER "$images")
[ "$((images))" -gt 1 ] ||
	die "MCUBOOT_IMAGE_NUMBER is $images: the non-secure image is no component of its own"

[ -f "$header" ] || die "no installed header $header"
calls=(query start write finish cancel clean install request_reboot reject accept)
for call in "${calls[@]}"; do
	# A declaration, not a comment that names the call.
	grep -qE "^[[:space:]]*psa_status_t[[:space:]]+psa_fwu_${call}[[:space:]]*\(" "$header" ||
		die "psa_fwu_$call is not declared in $header"
done

states=()
for state in READY WRITING CANDIDATE STAGED FAILED TRIAL REJECTED UPDATED; do
	value=$(define "PSA_FWU_$state" "$header")
	value=$(number "PSA_FWU_$state" "$value")
	states+=("$state=$value")
done

# The header names the largest write by the build's own setting, which another
# installed header defines, as one does the component ids.
write=$(define PSA_FWU_MAX_WRITE_SIZE "$header")
case $write in
[A-Za-z_]*) write=$(define "$write" "$include") ;;
esac
write=$(number PSA_FWU_MAX_WRITE_SIZE "$write")
[ "$((write))" -gt 0 ] || die "PSA_FWU_MAX_WRITE_SIZE is $write: the service takes no write"

component=$(define FWU_COMPONENT_ID_NONSECURE "$include")
component=$(number FWU_COMPONENT_ID_NONSECURE "$component")

echo "firmware update: partition on, $strategy, $images images, the non-secure image is component $component"
echo "psa/update.h: ${#calls[@]} calls, states ${states[*]}, largest write $write bytes"
