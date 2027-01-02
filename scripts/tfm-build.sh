#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Build TF-M v2.3.1 (Profile Medium, MCUboot as BL2) with the DICE partition
# (src/tz/tfm) and TF-M's Initial Attestation service, closed to the
# non-secure side, for one TF-M platform (row #608 slice 4; make tfm-secure).
#
# scripts/tfm-build.sh [--dev-inputs] [--uccs-v3 BOARD] PLATFORM [WORK]
#
# --dev-inputs (make tfm-secure-dev) builds a development image: the partition
# initialises its DICE core from fixed test inputs (-DTFW_DICE_DEV_INPUTS=ON).
# Without it the core stays unprovisioned. The symbol check holds each build
# to its kind: tfw_dice_dev_inputs_marker is refused in a non-development
# image and required in a development one.
#
# --uccs-v3 (make tfm-secure ALIAS_UCCS_V3=1) has the partition mint version 3's
# claims set, with the secure image as the layer "s" (#1555). BOARD names the
# board's number (boards/BOARD/board_profile.h). The image's tag-id is drawn
# over this build's inputs once it is configured and before it compiles, and
# WORK/alias-v3 holds it; its version is TFW_ALIAS_V3_VERSION of the
# environment, by default the VERSION file's. The secure image's reference
# CoSWID is build/bin/tfm_s.coswid, its "s" the signed image's hash.
#
# The partition reads the image hashes BL2 recorded from the attestation
# service's token (#1555), on every platform. TF-M is handed a copy of its
# manifest list that closes the service (scripts/tfm-attest-manifest.py).
# Without --dev-inputs TF-M's dummy provisioning data stays out of the build,
# and an image that still holds any is refused (scripts/tfm-dummy-data.py).
#
# WORK (default /tmp/tfm-build) holds the TF-M checkout, a venv with the pinned
# CMake and TF-M's Python tools, the build tree and the logs; it must be
# outside this repository. The pins are scripts/tfm-pins.sh's, shared with
# scripts/tfm-measure.sh. After the build the secure image's symbols are
# checked: the partition and the attestation service are linked, and no
# micro-ecc and no src/crypto/sha256.c is (the partition's crypto is PSA
# Crypto).
# A platform that asks for firmware update is then held to
# scripts/tfm-fwu-facts.sh: the update path's needs of the build (#1692), and
# stm/stm32h573i_dk to a BL2 that programs no option byte.
# The secure image's SBOM, build/bin/tfm_s.cdx.json, comes last, from the map
# of its link; cyclonedx validates it.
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

DEV_INPUTS=OFF
if [ "${1:-}" = --dev-inputs ]; then
	DEV_INPUTS=ON
	shift
fi
V3_BOARD=
if [ "${1:-}" = --uccs-v3 ]; then
	V3_BOARD=${2:-}
	case $V3_BOARD in
	"" | *[!a-z0-9-]*) die "--uccs-v3: '$V3_BOARD' is not a board" ;;
	esac
	shift 2
fi
[ $# -ge 1 ] && [ -n "$1" ] || die "usage: tfm-build.sh [--dev-inputs] [--uccs-v3 BOARD] PLATFORM [WORK]"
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

# Every secure image this script builds carries the DICE partition, which
# signs ATTEST with deterministic ECDSA; TF-M's profiles (profile_medium on
# the STM32H573I-DK) leave PSA_ALG_DETERMINISTIC_ECDSA out, so every platform,
# the STM32H573I-DK's included, takes crypto_extra_config.h (#1586). TF-M
# v2.3.1 reads the variable in secure_fw/partitions/crypto/CMakeLists.txt:129.
EXTRA_CRYPTO=(-DTFM_TF_PSA_CRYPTO_PLATFORM_EXTRA_CONFIG_PATH="$PARTITION/crypto_extra_config.h")

# The platforms the update path runs on (#1692), and what turns TF-M's Firmware
# Update partition on where the platform's own config.cmake does not:
# stm/stm32h573i_dk sets all of it, arm/mps2/an521 none. TF-M refuses the
# partition without the platform's support and MCUboot's data sharing, and its
# default strategy, OVERWRITE_ONLY, cannot revert.
#
# stm/stm32h573i_dk's BL2 would program the secure watermarks, WRP and HDP on
# its first boot, which no recipe here may do: BL2_ARGS compiles it without
# that (scripts/tfm-bl2-no-option-bytes.cmake), and BL2_ARGS set also asks for
# the check of it after the build.
FWU=OFF
FWU_ARGS=()
BL2_ARGS=()
case $PLATFORM in
stm/stm32h573i_dk)
	FWU=ON
	BL2_ARGS=(-DCMAKE_PROJECT_INCLUDE="$HERE/tfm-bl2-no-option-bytes.cmake") ;;
arm/mps2/an521)
	FWU=ON
	FWU_ARGS=(-DPLATFORM_HAS_FIRMWARE_UPDATE_SUPPORT=ON
		-DTFM_PARTITION_FIRMWARE_UPDATE=ON
		-DTFM_FWU_BOOTLOADER_LIB=mcuboot
		-DTFM_CONFIG_FWU_MAX_WRITE_SIZE=1024
		-DTFM_CONFIG_FWU_MAX_MANIFEST_SIZE=0
		-DMCUBOOT_DATA_SHARING=ON
		-DMCUBOOT_UPGRADE_STRATEGY=SWAP_USING_SCRATCH)
	;;
esac

# TF-M's manifests with the attestation service closed to the non-secure side.
MANIFEST_LIST=$(python3 -B "$HERE/tfm-attest-manifest.py" "$WORK/tf-m" "$WORK/attest") ||
	die "cannot close TF-M's attestation service to the non-secure side"
# TF-M compiles its dummy provisioning data in unless it is told not to.
# stm/stm32h573i_dk's BL2 holds such data whatever that switch says, so a second
# file goes to CMAKE_PROJECT_INCLUDE (scripts/tfm-bl2-no-dummy-otp.cmake).
PROVISIONING_ARGS=()
if [ "$DEV_INPUTS" != ON ]; then
	PROVISIONING_ARGS=(-DTFM_DUMMY_PROVISIONING=OFF)
	[ "$PLATFORM" != stm/stm32h573i_dk ] ||
		BL2_ARGS=("${BL2_ARGS[0]};$HERE/tfm-bl2-no-dummy-otp.cmake")
fi

# Version 3's claims set. alias_v3_layout.h follows from the version alone;
# the tag-id's header needs the configured build. The switch is always given,
# so a WORK that built one version builds the other when asked.
V3_ARGS=(-DTFW_DICE_UCCS_V3=OFF)
V3_DIR=$WORK/alias-v3
REFERENCE=$BUILD/bin/tfm_s.coswid
rm -f "${REFERENCE:?}"
rm -rf "${V3_DIR:?}"
if [ -n "$V3_BOARD" ]; then
	number=$(sed -n 's/^#define TFW_HWMODEL_BOARD  *\(0x[0-9A-F]*u\).*$/\1/p' \
		"$REPO/boards/$V3_BOARD/board_profile.h" 2>/dev/null) || true
	[ -n "$number" ] || die "$V3_BOARD states no TFW_HWMODEL_BOARD in its board_profile.h"
	version=${TFW_ALIAS_V3_VERSION:-$(<"$REPO/VERSION")}
	mkdir -p "$V3_DIR"
	python3 -B "$HERE/ref_coswid.py" --layout-header "$V3_DIR/alias_v3_layout.h" \
		--version "$version" --secure || die "cannot lay out version 3's claims set"
	echo "-DTFW_HWMODEL_BOARD=$number" >"${V3_DIR:?}/cflags"
	V3_ARGS=(-DTFW_DICE_UCCS_V3=ON -DTFW_HWMODEL_BOARD="$number" -DTFW_DICE_ID_DIR="$V3_DIR")
fi

# CMAKE_EXPORT_COMPILE_COMMANDS leaves build/compile_commands.json: how BL2 was
# compiled, which scripts/tfm-build-sets-ob.py reads (make tfm-layout's
# BL2_SETS_OB and BL2_PROTECTED).
step "building BL2 and the secure image for $PLATFORM with the DICE partition"
cmake -S "$WORK/tf-m" -B "$BUILD" -G Ninja \
	-DTFM_PLATFORM="$PLATFORM" \
	-DTFM_PROFILE="$PROFILE" \
	-DTFM_TOOLCHAIN_FILE="$WORK/tf-m/toolchain_GNUARM.cmake" \
	-DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
	-DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
	-DTFM_PARTITION_INITIAL_ATTESTATION=ON \
	-DTFM_MANIFEST_LIST="$MANIFEST_LIST" \
	-DTFW_PARTITION_DICE=ON \
	-DTFW_DICE_DEV_INPUTS="$DEV_INPUTS" \
	-DTFM_EXTRA_MANIFEST_LIST_FILES="$PARTITION/manifest_list.yaml" \
	-DTFM_EXTRA_PARTITION_PATHS="$PARTITION" \
	"${PROVISIONING_ARGS[@]}" \
	"${EXTRA_CRYPTO[@]}" \
	"${FWU_ARGS[@]}" \
	"${BL2_ARGS[@]}" \
	"${V3_ARGS[@]}" \
	>"$LOGS/configure.log" 2>&1 ||
	die "configure failed; see $LOGS/configure.log"
if [ -n "$V3_BOARD" ]; then
	# The manifests handed to TF-M are made from its checkout by the script
	# named here, and hold this WORK's path.
	(cd "$REPO" && TFW_ALIAS_V3_IDENTITY="platform=$PLATFORM profile=$PROFILE type=$BUILD_TYPE dev-inputs=$DEV_INPUTS tf-m=$TFM_TAG $TFM_COMMIT" \
		python3 -B "$HERE/ref_coswid.py" --id-header "$V3_DIR/alias_v3_id.h" --secure \
		--tag-name "tfw:$V3_BOARD:tfm-s:$version" --version "$version" \
		--identity-env TFW_ALIAS_V3_IDENTITY --tfm-build "$BUILD" --input-tree src/tz/tfm \
		--identity-file scripts/tfm-build.sh --identity-file scripts/tfm-pins.sh \
		--identity-file scripts/tfm-attest-manifest.py \
		--input-root tfm="$WORK/tf-m" --input-root work="$WORK") ||
		die "cannot draw the secure image's tag-id"
fi
cmake --build "$BUILD" -- install >"$LOGS/build.log" 2>&1 ||
	die "build failed; see $LOGS/build.log"

BL2=$BUILD/bin/bl2.axf
SECURE=$BUILD/bin/tfm_s.axf
[ -f "$BL2" ] || die "no $BL2 after the build"
[ -f "$SECURE" ] || die "no $SECURE after the build"

# The secure image's symbols against what the partition must and must not
# bring: its dispatch and the attestation service it asks in; micro-ecc and
# src/crypto/sha256.c out.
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
grep -qx 'attest_partition_init' <<<"$names" ||
	die "TF-M's attestation service is not in $SECURE"
for pat in '^uECC_' '^tfw_sha256' '^tfw_hmac_sha256$'; do
	if bad=$(grep -m 1 -e "$pat" <<<"$names"); then
		die "$SECURE links $bad (matches $pat)"
	fi
done
# The fixed test inputs are in the image exactly when they were asked for.
if grep -qx 'tfw_dice_dev_inputs_marker' <<<"$names"; then
	[ "$DEV_INPUTS" = ON ] ||
		die "$SECURE carries the fixed test DICE inputs (tfw_dice_dev_inputs_marker) without --dev-inputs"
else
	[ "$DEV_INPUTS" = OFF ] ||
		die "--dev-inputs, but $SECURE has no tfw_dice_dev_inputs_marker"
fi

# The ELF files and what is flashed of them.
[ "$DEV_INPUTS" = ON ] ||
	python3 -B "$HERE/tfm-dummy-data.py" "$BUILD" "$BL2" "$BUILD/bin/bl2.bin" \
		"$SECURE" "$BUILD/bin/tfm_s_signed.bin" >&2 ||
	die "a build without --dev-inputs holds TF-M's dummy provisioning data, or could not be checked for it"

[ "$FWU" = OFF ] || "$HERE/tfm-fwu-facts.sh" "$WORK" ||
	die "the $PLATFORM build cannot carry the update path"

[ ${#BL2_ARGS[@]} -eq 0 ] ||
	python3 -B "$HERE/tfm-build-sets-ob.py" --none "$BUILD" \
		TFM_ENABLE_SET_OB TFM_WRP_PROTECT_ENABLE TFM_HDP_PROTECT_ENABLE ||
	die "the $PLATFORM build's BL2 programs option bytes, or stops where WRP or HDP is not set"

[ -z "$V3_BOARD" ] ||
	python3 -B "$HERE/ref_coswid.py" --from-header "$V3_DIR/alias_v3_id.h" \
		--signed-image "s=$BUILD/bin/tfm_s_signed.bin" --out "$REFERENCE" ||
	die "no reference CoSWID of $BUILD/bin/tfm_s_signed.bin"

# TF-M's secure_fw/CMakeLists.txt has the link write its map to bin/tfm_s.map.
# The partition's archive is our own code.
SBOM=$BUILD/bin/tfm_s.cdx.json
rm -f "${SBOM:?}"
if ! { python3 -B "$HERE/sbom_firmware.py" --name "tfm_s-${PLATFORM//\//-}" \
	--version "$(<"$REPO/VERSION")" --source-commit "$(git -C "$REPO" rev-parse HEAD)" \
	--dpkg-query dpkg-query --cc arm-none-eabi-gcc --build tfm --map "$BUILD/bin/tfm_s.map" \
	--own libtfm_app_rot_partition_tfw_dice.a >"${SBOM:?}.new" &&
	cyclonedx validate --input-format json --input-version v1_6 --fail-on-errors \
		--input-file "$SBOM.new" >&2 &&
	mv -fT "${SBOM:?}.new" "${SBOM:?}"; }; then
	rm -f "${SBOM:?}.new"
	die "no SBOM of $SECURE"
fi

echo "TF-M $TFM_TAG ($TFM_COMMIT), $PLATFORM, $PROFILE, CMAKE_BUILD_TYPE=$BUILD_TYPE"
if [ "$DEV_INPUTS" = ON ]; then
	echo "DEVELOPMENT IMAGE: the DICE partition runs on fixed test inputs; its evidence is development evidence"
else
	echo "DICE inputs: none (the partition answers TFW_ERR_NOT_PROVISIONED until a UDS is provisioned)"
fi
[ ${#BL2_ARGS[@]} -eq 0 ] ||
	echo "DEVELOPMENT BL2: it programs no option byte and runs without WRP and HDP on its own pages; never for a shipped board"
echo "BL2: $BL2"
echo "secure image: $SECURE"
echo "SBOM: $SBOM"
[ -z "$V3_BOARD" ] || echo "reference: $REFERENCE"
