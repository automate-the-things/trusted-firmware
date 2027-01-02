#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The wire suite's round of version 3's claims set under TF-M (#1555): one
# changed byte of the secure image changes the layer "s" and no other. make
# integration-test-tfm-wire runs it after the round on WORK's own images,
# which mint version 1.
#
# scripts/tfm-wire-layers.sh WORK LOGS
#
# WORK is the an521's TF-M work tree, whose checkout (tf-m) and venv are
# reused through links, as scripts/tfm-qemu-smoke.sh does. The round has a tree
# of its own, WORK/v3: TF-M's secure image and our non-secure one, both built
# with ALIAS_UCCS_V3=1. It boots the two images (qemu_tfm_wire_test.sh ... v3,
# which takes each layer's hash from the signed image on the host), changes one
# byte of the unsigned secure image (test/tfm/change_secure_byte.py), has
# TF-M's build sign it again with the development key it signed the first
# with, and boots the changed image with the same non-secure one.
#
# A failed boot's QEMU log is copied to LOGS, where scripts/tfm-qemu-wire-ci.sh
# shows the logs of a failed run.
set -euo pipefail

die() { echo "tfm-wire-layers: $*" >&2; exit 1; }
step() { echo "tfm-wire-layers: $*"; }

[ $# -eq 2 ] || { echo "usage: tfm-wire-layers.sh WORK LOGS" >&2; exit 2; }
work=$(realpath -m "$1") logs=$2
tree=$work/v3
bin=$tree/build/bin
ns=$tree/tfw-ns
here=$(cd "$(dirname "$0")" && pwd)
change=$here/../test/tfm/change_secure_byte.py

v3() {
	"${MAKE:-make}" --no-print-directory "$@" BOARD=mps2-an505 ALIAS_UCCS_V3=1 \
		TFM_WORK="$tree" TFM_NS_OUT="$ns"
}

# boot NAME: the version 3 rows against the tree's two images.
boot() {
	v3 integration-test-tfm-wire || {
		[ ! -f "$ns/wire-tfm.qemu.log" ] || cp "$ns/wire-tfm.qemu.log" "$logs/wire-tfm-v3-$1.qemu.log"
		die "the boot of the $1 secure image failed (QEMU's log: $logs/wire-tfm-v3-$1.qemu.log)"
	}
}

mkdir -p "$tree" "$logs"
rm -f "${logs:?}/wire-tfm-v3-built.qemu.log" "${logs:?}/wire-tfm-v3-changed.qemu.log"
ln -sfn "$work/tf-m" "$tree/tf-m"
ln -sfn "$work/venv" "$tree/venv"
# A round before this one left its changed image here, newer than the ELF file
# the build takes it from.
rm -f "${bin:?}/tfm_s.bin"

step "building the secure and the non-secure image with version 3's claims set"
v3 tfm-secure-dev TFM_PLATFORM=arm/mps2/an521 || die "the secure image's build failed"
v3 tfm-ns-image || die "the non-secure image's build failed"
cp "$bin/tfm_s_signed.bin" "$tree/tfm_s_signed.built.bin"
boot built

step "changing one byte of the secure image and signing it again"
python3 -B "$change" "$bin/tfm_s.bin" || die "the secure image was not changed"
PATH="$tree/venv/bin:$PATH" "$tree/venv/bin/cmake" --build "$tree/build" --target tfm_s_signed_bin ||
	die "the changed secure image was not signed"
python3 -B "$change" --signed "$tree/tfm_s_signed.built.bin" "$bin/tfm_s_signed.bin" ||
	die "the two signed secure images do not differ in one byte"
boot changed
step "one changed byte of the secure image changes the layer s and no other"
