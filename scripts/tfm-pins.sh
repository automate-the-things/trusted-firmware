# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The TF-M pins and fetch, sourced by scripts/tfm-measure.sh and
# scripts/tfm-build.sh so the two build the same TF-M (row #608, Q3: stay on
# TF-Mv2.3.1 by tag and commit). The sourcing script defines die.
# shellcheck shell=bash
# The pins are read by the sourcing script:
# shellcheck disable=SC2034

TFM_URL=https://git.trustedfirmware.org/TF-M/trusted-firmware-m.git
TFM_TAG=TF-Mv2.3.1
TFM_COMMIT=0b40d7806136baadf489febf8e2f91bf87aca63d
EXTRAS_URL=https://git.trustedfirmware.org/TF-M/tf-m-extras.git
# The tf-m-extras commit TF-M v2.3.1 itself fetches
# (lib/ext/tf-m-extras in its build tree).
EXTRAS_COMMIT=2ac90aff6da35cde4a67f2d34076b1adf6ca9161
CMAKE_PIN=3.31.6
NINJA_PIN=1.11.1.4

# fetch DIR URL REF COMMIT: a shallow clone of REF that must be COMMIT.
fetch() {
	local dir=$1 url=$2 ref=$3 want=$4 got
	if [ ! -d "$dir/.git" ]; then
		if [ "$ref" = "$want" ]; then
			git init -q "$dir"
			git -C "$dir" fetch -q --depth 1 "$url" "$want"
			git -C "$dir" checkout -q FETCH_HEAD
		else
			git clone -q --depth 1 --branch "$ref" "$url" "$dir" 2>/dev/null
		fi
	fi
	got=$(git -C "$dir" rev-parse HEAD)
	[ "$got" = "$want" ] || die "$url $ref is $got, pinned $want"
}
