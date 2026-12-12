#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Boot TF-M's BL2, the secure image and the DICE smoke non-secure image
# (test/tfm/ns_dice_smoke) on QEMU's mps2-an521 and pass only on the smoke's
# PASS line (row #608 slice 9a; the plan's Q4: an upstream TF-M platform that
# boots on a QEMU machine in our image runs the partition with no platform code
# of ours).
#
# scripts/tfm-qemu-run.sh BL2 IMAGE[@ADDR]...
#
# BL2 is bl2.axf (loaded as an ELF). Each IMAGE is an MCUboot-signed binary
# loaded at ADDR, or at TFM_QEMU_LOAD_ADDR (default 0x10080000, the an521's
# first primary slot as BL2 reads it) when no @ADDR is given: tfm_s_signed.bin
# and the smoke's signed image in their primary slots. The UART is written to
# TFM_QEMU_LOG (default a temporary file, removed at exit). Image paths may
# not hold a comma and ADDR is 0x and hex digits only. QEMU (default qemu-system-arm) is
# stopped at the first "tfw-dice-smoke: PASS" or "tfw-dice-smoke: FAIL" line,
# or after TFM_QEMU_TIMEOUT seconds (default 120). On anything but PASS the
# last lines of the log are printed and the script exits 1.
set -euo pipefail

die() { echo "tfm-qemu-run: $*" >&2; exit 1; }

QEMU=${QEMU:-qemu-system-arm}
MACHINE=mps2-an521
LOAD_ADDR=${TFM_QEMU_LOAD_ADDR:-0x10080000}
TIMEOUT=${TFM_QEMU_TIMEOUT:-120}
PASS_LINE='tfw-dice-smoke: PASS'
FAIL_LINE='tfw-dice-smoke: FAIL'

[ $# -ge 2 ] || die "usage: tfm-qemu-run.sh BL2 IMAGE[@ADDR]..."
BL2=$1
shift
[ -f "$BL2" ] || die "no image $BL2"
loads=()
for arg in "$@"; do
	img=${arg%@*}
	addr=$LOAD_ADDR
	[ "$img" = "$arg" ] || addr=${arg##*@}
	[ -f "$img" ] || die "no image $img"
	# A comma would end QEMU's file= suboption and start another.
	case $img in
	*,*) die "image path $img holds a comma, which QEMU's -device loader cannot take" ;;
	esac
	[[ $addr =~ ^0x[0-9a-fA-F]+$ ]] || die "load address $addr of $img is not 0x-hex"
	loads+=(-device "loader,file=$img,addr=$addr")
done
command -v "$QEMU" >/dev/null || die "$QEMU not found"
case $TIMEOUT in
'' | *[!0-9]*) die "TFM_QEMU_TIMEOUT=$TIMEOUT is not a number of seconds" ;;
esac

tmp_log=
pid=
# One exit trap from the log's creation on: QEMU is stopped and the temporary
# log removed on every exit path; a TFM_QEMU_LOG stays.
trap '[ -z "$pid" ] || kill "$pid" 2>/dev/null || true; [ -z "$tmp_log" ] || rm -f "$tmp_log"' EXIT
if [ -n "${TFM_QEMU_LOG:-}" ]; then
	LOG=$TFM_QEMU_LOG
	: >"$LOG"
else
	LOG=$(mktemp)
	tmp_log=$LOG
fi

tail_log() {
	echo "tfm-qemu-run: last lines of $LOG:" >&2
	tail -n 40 "$LOG" >&2 || true
}

echo "tfm-qemu-run: $("$QEMU" --version | head -n 1), -M $MACHINE, timeout ${TIMEOUT}s" >&2
"$QEMU" -M "$MACHINE" -display none -monitor none -serial stdio \
	-kernel "$BL2" "${loads[@]}" \
	</dev/null >"$LOG" 2>&1 &
pid=$!

# Poll the log: a verdict line ends the run at once; QEMU exiting or the
# deadline without one is a failure.
verdict=
deadline=$((SECONDS + TIMEOUT))
while :; do
	if grep -qF "$PASS_LINE" "$LOG"; then
		verdict=pass
		break
	fi
	if grep -qF "$FAIL_LINE" "$LOG"; then
		verdict=fail
		break
	fi
	if ! kill -0 "$pid" 2>/dev/null; then
		# One last read: the line may have landed as QEMU exited.
		grep -qF "$PASS_LINE" "$LOG" && verdict=pass && break
		grep -qF "$FAIL_LINE" "$LOG" && verdict=fail && break
		verdict=exited
		break
	fi
	if [ "$SECONDS" -ge "$deadline" ]; then
		verdict=timeout
		break
	fi
	sleep 0.2
done
kill "$pid" 2>/dev/null || true
wait "$pid" 2>/dev/null || true
pid=

case $verdict in
pass)
	grep -F "$PASS_LINE" "$LOG" | head -n 1
	exit 0
	;;
fail)
	echo "tfm-qemu-run: the smoke image reported $(grep -F "$FAIL_LINE" "$LOG" | head -n 1)" >&2
	;;
exited)
	echo "tfm-qemu-run: $QEMU exited without a tfw-dice-smoke line" >&2
	;;
timeout)
	echo "tfm-qemu-run: no tfw-dice-smoke line in ${TIMEOUT}s" >&2
	;;
esac
tail_log
exit 1
