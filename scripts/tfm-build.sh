#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Build TF-M v2.3.1 (Profile Medium, MCUboot as BL2) with the DICE partition
# (src/tz/tfm) and without TF-M's Initial Attestation service, for one TF-M
# platform (row #608 slice 4; make tfm-secure).
#
# scripts/tfm-build.sh PLATFORM [WORK]
#
# WORK (default /tmp/tfm-build) holds the TF-M checkout, a venv with the pinned
# CMake and TF-M's Python tools, the build tree and the logs; it must be
# outside this repository. The pins are scripts/tfm-pins.sh's, shared with
# scripts/tfm-measure.sh. After the build the secure image's symbols are
# checked: the partition is linked, and no micro-ecc, no src/crypto/sha256.c
# and no Initial Attestation code is (the partition's crypto is PSA Crypto).
set -euo pipefail

die() { echo "tfm-build: $*" >&2; exit 1; }
step() { echo "tfm-build: $*" >&2; }

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
REPO=$(dirname "$HERE")
PARTITION=$REPO/src/tz/tfm

# The pins and fetch, shared with scripts/tfm-measure.sh.
# shellcheck source=scripts/tfm-pins.sh
. "$HERE/tfm-pins.sh"

PROFILE=profile_medium
BUILD_TYPE=MinSizeRel

[ $# -ge 1 ] && [ -n "$1" ] || die "usage: tfm-build.sh PLATFORM [WORK]"
PLATFORM=$1

# The work directory, absolute, refused inside the tree before anything is
# created in it.
WORK=$(realpath -m "${2:-/tmp/tfm-build}")
case "$WORK/" in
"$REPO/"*) die "work directory $WORK is inside the tree $REPO" ;;
esac
mkdir -p "$WORK"
WORK=$(cd "$WORK" && pwd -P)
LOGS=$WORK/logs
mkdir -p "$LOGS"
BUILD=$WORK/build

command -v arm-none-eabi-gcc >/dev/null || die "arm-none-eabi-gcc not found"
command -v arm-none-eabi-nm >/dev/null || die "arm-none-eabi-nm not found"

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

step "building BL2 and the secure image for $PLATFORM with the DICE partition"
cmake -S "$WORK/tf-m" -B "$BUILD" -G Ninja \
	-DTFM_PLATFORM="$PLATFORM" \
	-DTFM_PROFILE="$PROFILE" \
	-DTFM_TOOLCHAIN_FILE="$WORK/tf-m/toolchain_GNUARM.cmake" \
	-DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
	-DTFM_PARTITION_INITIAL_ATTESTATION=OFF \
	-DTFW_PARTITION_DICE=ON \
	-DTFM_EXTRA_MANIFEST_LIST_FILES="$PARTITION/manifest_list.yaml" \
	-DTFM_EXTRA_PARTITION_PATHS="$PARTITION" \
	>"$LOGS/configure.log" 2>&1 ||
	die "configure failed; see $LOGS/configure.log"
cmake --build "$BUILD" -- install >"$LOGS/build.log" 2>&1 ||
	die "build failed; see $LOGS/build.log"

BL2=$BUILD/bin/bl2.axf
SECURE=$BUILD/bin/tfm_s.axf
[ -f "$BL2" ] || die "no $BL2 after the build"
[ -f "$SECURE" ] || die "no $SECURE after the build"

# The secure image's symbols against what the partition must and must not
# bring: its dispatch in; micro-ecc, src/crypto/sha256.c and TF-M's Initial
# Attestation service out.
arm-none-eabi-nm "$SECURE" >"$LOGS/tfm_s.nm" 2>&1 ||
	die "arm-none-eabi-nm failed; see $LOGS/tfm_s.nm"
# syms: one name per line ("ADDR TYPE NAME", or "TYPE NAME" undefined).
syms() {
	local _ b c
	while read -r _ b c; do echo "${c:-$b}"; done <"$LOGS/tfm_s.nm"
}
names=$(syms)
grep -qx 'tfw_dice_partition_dispatch' <<<"$names" ||
	die "the DICE partition is not in $SECURE"
for pat in '^uECC_' '^tfw_sha256' '^tfw_hmac_sha256$' '^tfm_attest_' '^initial_attest_'; do
	if bad=$(grep -m 1 -e "$pat" <<<"$names"); then
		die "$SECURE links $bad (matches $pat)"
	fi
done

echo "TF-M $TFM_TAG ($TFM_COMMIT), $PLATFORM, $PROFILE, CMAKE_BUILD_TYPE=$BUILD_TYPE"
echo "BL2: $BL2"
echo "secure image: $SECURE"
