#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The tfwctl wire suite against our firmware as TF-M's non-secure image on
# QEMU mps2-an521 (#608 slice 9e), run by `make integration-test-tfm-wire`
# (mk/arch/cortex-m-targets.mk), then go-xkms's enrolment of it (slice 9g).
#
#   qemu_tfm_wire_test.sh <bl2.axf> <tfm_s_signed.bin>[@ADDR] <tfw_ns_signed.bin>@ADDR
#
# One QEMU boots TF-M's BL2 (the ELF, as -kernel), the secure image with the
# DICE partition and our firmware signed for the non-secure slot (make
# tfm-ns-image), each binary at its own load address as scripts/tfm-qemu-run.sh
# takes them (the secure image's default is 0x10080000, the an521's first
# primary slot). As qemu_wire_test.sh does, the UART is on a pty and the QMP
# monitor on a Unix socket; qmp_pty.py reads the pty's path from QMP, and
# `make hw-test BOARD=mps2-an505` runs the suite with PORT set to the pty,
# HW_RESET to the socket (a QMP system_reset reboots BL2, the secure image and
# ours) and DEVICEID to the development DeviceID key.
#
# That key is the one the partition derives from src/tz/tfm/dice_inputs_dev.c,
# read from the header `make tfm-smoke-expected` writes on the host (slice
# 9a; TFM_WIRE_EXPECTED, default build/host/tfm_smoke/tfw_dice_smoke_expected.h),
# so the evidence frame and the certificate are verified against a key the host
# computed, not one the guest reported. The certification request is signed by
# the certificate's subject, the per-boot alias key, over a digest the host
# computed with that key in it (slice 9g).
#
# The rows this image serves, the identity commands answered by the DICE
# partition through our non-secure client (src/tz/dice_client_psa.c):
#
#   Caps and CapsNamesAttestCSROnADeviceThatOffersIt: CAPS;
#   AttestEvidenceFrame, EvidenceFrameRejectsTamperingAndOtherKeys and
#   EvidenceAndCertificateShareOneKey: ATTEST's evidence frame, verified
#   against DEVICEID (on this tier the certificate is DICE layer 1's, its
#   subject the per-boot alias key and its issuer DEVICEID, plan 608 Q2, so
#   the shared key is the certificate's issuer, not its subject);
#   AttestCertIsDICEEvidenceBoundToTheCallersNonce,
#   AttestCertSignatureVerifiesUnderTheDeviceIDKey,
#   AttestCertSignatureRejectsTamperingAndOtherKeys and
#   AttestCertDiffersWithTheNonce: ATTEST_CERT;
#   AttestCSRPrintsTheSignatureAsHex,
#   AttestCSRSignatureVerifiesOverTheKnownDigest,
#   AttestCSRSignatureIsOverTheNonce and
#   AttestCSRRefusesBWithNoCertificateMintedForIt: ATTEST_CSR, with CRI_DIGEST
#   the digest of the CertificationRequestInfo for b = 00 01 .. 1f, which the
#   same header carries;
#   TestTFMWire/enrol (xkms/e2e/tfm_wire_test.go, hw-test's HW_TFM=1): go-xkms
#   enrols the image through device-attest-01 under DEVICEID, with APP_REFERENCE
#   the development inputs' firmware hash, both from the same header.
#
# Left out by name, each with its reason:
#
#   AttestCertWithoutAnApplicationCarriesTheFirmwareMeasurement: under TF-M
#   the measurement is BL2's record of the non-secure image, not tfw-boot's
#   of an application slot, so the row's expectation does not apply.
#   SoftwareTierStillCannotIssueACertificate,
#   AttestCSRReportsADeviceThatCannotIssueOne, RefusesAttestCSRItsCapsLacks,
#   ElementWithoutTheCapsBitIsRefusedAsUnsupported, BlankElementRefusesToAttest
#   and AttestRefusedUnprovisioned: the soft and element tiers' refusals,
#   which a partition that issues certificates cannot show.
#   TestTFMWire/wire: the ATTEST_CERT and ATTEST_CSR rows above check more.
#   Every other row (pins, timers, EEPROM, buses, OTA, the operator session,
#   the application, the reset and fault cycles): this slice's scope is the
#   identity commands; those rows run on the soft image (qemu_wire_test.sh).
#
# The rows are printed before the boot, so a stub QEMU sees them
# (scripts/test_qemu_tfm_wire_args.py). Nothing here waits on a clock of its
# own: QEMU daemonizes once its sockets are bound, qmp_pty.py's exchange is
# bounded, every wait in the suite is bounded, and the trap kills QEMU on
# every exit.
set -eu

usage() { echo "usage: qemu_tfm_wire_test.sh <bl2.axf> <tfm_s_signed.bin>[@ADDR] <tfw_ns_signed.bin>@ADDR" >&2; exit 2; }
[ $# -eq 3 ] || usage
case $3 in *@0x*) ;; *) usage ;; esac
bl2=$1
qemu=${QEMU:-qemu-system-arm}
make=${MAKE:-make}
machine=mps2-an521
board=mps2-an505
here=$(cd "$(dirname "$0")" && pwd)
expected=${TFM_WIRE_EXPECTED:-build/host/tfm_smoke/tfw_dice_smoke_expected.h}
die() { echo "qemu_tfm_wire_test: $*" >&2; exit 1; }

[ -f "$bl2" ] || die "no image $bl2"
# image[@ADDR] -> one QEMU loader each; the secure image defaults to its slot.
# Each loader is one array element, so a path with a space stays one argument;
# the checks are scripts/tfm-qemu-run.sh's.
loads=()
for arg in "$2" "$3"; do
    img=${arg%@*}
    addr=0x10080000
    [ "$img" = "$arg" ] || addr=${arg##*@}
    [ -f "$img" ] || die "no image $img"
    # A comma would end QEMU's file= suboption and start another.
    case $img in
    *,*) die "image path $img holds a comma, which QEMU's -device loader cannot take" ;;
    esac
    [[ $addr =~ ^0x[0-9a-fA-F]+$ ]] || die "load address $addr of $img is not 0x-hex"
    loads+=(-device "loader,file=$img,addr=$addr")
done

# DEVICEID: the header's byte list as hex, the 0x04 prefix dropped, 64 bytes.
[ -f "$expected" ] || die "no expected key header $expected (make tfm-smoke-expected writes it)"
deviceid=$(sed -n 's/.*DEVICEID_PUB {\(.*\)}.*/\1/p' "$expected" | sed 's/0x//g; s/[ ,]//g')
[ ${#deviceid} -eq 130 ] && [ "${deviceid#04}" != "$deviceid" ] && deviceid=${deviceid#04}
[ ${#deviceid} -eq 128 ] || die "$expected holds no 64-byte (or 0x04-prefixed 65-byte) DeviceID point"
# CRI_DIGEST: the SHA-256 of the CertificationRequestInfo the partition signs
# for b = 00 01 .. 1f, which the same header carries, as hex.
cri=$(sed -n 's/.*CRI_DIGEST {\(.*\)}.*/\1/p' "$expected" | sed 's/0x//g; s/[ ,]//g')
[ ${#cri} -eq 64 ] || die "$expected holds no 32-byte CertificationRequestInfo digest"
# APP_REFERENCE: the firmware hash, which claim 273 carries for this image. It
# is the last 32 bytes of the header's 65-byte evidence frame head (version,
# challenge, UEID, firmware hash).
head=$(sed -n 's/.*ATTEST_HEAD {\(.*\)}.*/\1/p' "$expected" | sed 's/0x//g; s/[ ,]//g')
[ ${#head} -eq 130 ] || die "$expected holds no 65-byte evidence frame head"
appref=${head:66}

caps='Caps|CapsNamesAttestCSROnADeviceThatOffersIt'
attest='AttestEvidenceFrame|EvidenceFrameRejectsTamperingAndOtherKeys|EvidenceAndCertificateShareOneKey'
cert='AttestCertIsDICEEvidenceBoundToTheCallersNonce|AttestCertSignatureVerifiesUnderTheDeviceIDKey|AttestCertSignatureRejectsTamperingAndOtherKeys|AttestCertDiffersWithTheNonce'
csr='AttestCSRPrintsTheSignatureAsHex|AttestCSRSignatureVerifiesOverTheKnownDigest|AttestCSRSignatureIsOverTheNonce|AttestCSRRefusesBWithNoCertificateMintedForIt'
rows="^TestFirmware($caps|$attest|$cert|$csr)\$"
enrol='^TestTFMWire$/^enrol$'
echo "qemu_tfm_wire_test: runs $rows"
echo "qemu_tfm_wire_test: enrols with $enrol"
echo "qemu_tfm_wire_test: DEVICEID $deviceid (from $expected)"
echo "qemu_tfm_wire_test: CRI_DIGEST $cri (from $expected)"
echo "qemu_tfm_wire_test: APP_REFERENCE $appref (from $expected)"

# The sockets in a short directory of their own (a Unix socket's path is
# limited to about a hundred bytes); the logs beside the non-secure image.
sockdir=$(mktemp -d)
outdir=$(dirname "${3%@*}")
qmp=$sockdir/tfm.sock
pidfile=$outdir/wire-tfm.pid
log=$outdir/wire-tfm.qemu.log
pid=
stop() {
    if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
        kill "$pid"
        timeout 10 tail --pid="$pid" -f /dev/null || true
    fi
    pid=
}
trap 'stop; rm -rf "$sockdir"' EXIT

rm -f "$pidfile" "$log"
"$qemu" -M "$machine" -display none -monitor none \
    -serial pty \
    -qmp "unix:$qmp,server=on,wait=off" \
    -kernel "$bl2" "${loads[@]}" \
    -d guest_errors,unimp -D "$log" \
    -daemonize -pidfile "$pidfile" ||
    die "$board tfm: $qemu -M $machine did not start (its log: $log)"
read -r pid < "$pidfile"

pty=$(python3 -I "$here/qmp_pty.py" "$qmp" serial0 10) ||
    die "$board tfm: no pty path from QMP at $qmp"
[ -e "$pty" ] || die "$board tfm: QMP named $pty, which does not exist"
echo "qemu_tfm_wire_test: $board tfm: QEMU $pid, serial0 on $pty, QMP at $qmp"

# make expands a variable given on its command line, so each $ is doubled.
"$make" --no-print-directory hw-test BOARD="$board" PORT="$pty" HW_RESET="qmp:$qmp" \
    DEVICEID="$deviceid" CRI_DIGEST="$cri" HW_TEST_RUN="$rows" \
    HW_TFM=1 APP_REFERENCE="$appref" HW_TFM_RUN="${enrol//\$/\$\$}" ||
    die "$board tfm: the wire suite or the enrolment failed (QEMU's log: $log)"
kill -0 "$pid" 2>/dev/null || die "$board tfm: QEMU exited during the run (its log: $log)"
stop
echo "qemu_tfm_wire_test: $board tfm row: green"
