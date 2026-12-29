#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Our firmware in place of the DICE smoke image (row #608 slice 9e,
# docs/plans/608.md): the tfm-secure job's "Wire suite on our non-secure
# image" step runs it in the toolchain image, after the "DICE smoke on QEMU
# mps2-an521" step has built the an521 tree.
#
# scripts/tfm-qemu-wire-ci.sh [WORK]
#
# WORK (default /var/tmp/tfm-work) is the job's TF-M work tree; the an521
# tree is WORK/an521. It links and signs our firmware for the an521's
# non-secure slot (make tfm-ns-image, slice 9c), logging to
# WORK/an521/logs/tfw-ns-image.log, and drives it with the tfwctl wire suite
# over QEMU's UART pty (make integration-test-tfm-wire,
# test/integration/cortex-m/qemu_tfm_wire_test.sh): CAPS, ATTEST,
# ATTEST_CERT and ATTEST_CSR answered by the partition through our
# non-secure client, the evidence verified against the development DeviceID
# key the host derives and the signed image's hash (make tfm-image-expected).
#
# A failure prints its logs here, in the container: the step runs without
# IN_IMAGE_CACHE_SAVE, so the work tree is not copied back and the job's
# "Show the TF-M build logs" step finds nothing of this step's (#1614).
set -euo pipefail

an521=${1:-/var/tmp/tfm-work}/an521

# The last 80 lines of each log that exists, in a folded group.
show() {
	local f
	for f in "$@"; do
		[ -f "$f" ] || continue
		echo "::group::$f (last 80 lines)"
		tail -n 80 "$f"
		echo "::endgroup::"
	done
}

mkdir -p "$an521/logs"
if ! make tfm-ns-image BOARD=mps2-an505 TFM_WORK="$an521" >"$an521/logs/tfw-ns-image.log" 2>&1; then
	show "$an521/logs/tfw-ns-image.log"
	echo "tfm-qemu-wire-ci: make tfm-ns-image failed (its log: $an521/logs/tfw-ns-image.log)" >&2
	exit 1
fi
if ! make integration-test-tfm-wire BOARD=mps2-an505 TFM_WORK="$an521"; then
	show "$an521"/tfw-ns/*.log
	echo "tfm-qemu-wire-ci: the wire suite failed (QEMU's log: $an521/tfw-ns/wire-tfm.qemu.log)" >&2
	exit 1
fi
