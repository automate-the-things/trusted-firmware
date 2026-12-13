#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Check scripts/tfm-flash-layout.sh's output on stdin and pass it through
# (row #608 slice 9; make tfm-layout, tfm-image-set and CI's tfm-secure job).
#
# scripts/tfm-layout-check.sh S_BASE NS_BASE FLASH_TOTAL < layout.env
#
# BL2_AT, S_AT and NS_AT must each be there once, as hex, distinct, and inside
# the part's flash: BL2 and the secure image in the secure alias
# [S_BASE, S_BASE + FLASH_TOTAL), the non-secure image in the non-secure one
# [NS_BASE, NS_BASE + FLASH_TOTAL). Anything else stops here, before a flash.
set -euo pipefail

die() { echo "tfm-layout-check: $*" >&2; exit 1; }

[ $# -eq 3 ] || die "usage: tfm-layout-check.sh S_BASE NS_BASE FLASH_TOTAL < layout.env"
S_BASE=$(($1)) NS_BASE=$(($2)) TOTAL=$(($3))

declare -A at=()
lines=()
while IFS= read -r line; do
	[ -n "$line" ] || continue
	case "$line" in
	BL2_AT=* | S_AT=* | NS_AT=*) ;;
	*) die "unexpected line: $line" ;;
	esac
	name=${line%%=*} val=${line#*=}
	case "$val" in 0x[0-9A-Fa-f]*) ;; *) die "$name is not a hex address: '$val'" ;; esac
	case "${val#0x}" in *[!0-9A-Fa-f]*) die "$name is not a hex address: '$val'" ;; esac
	[ -z "${at[$name]:-}" ] || die "$name given twice"
	at[$name]=$((val))
	lines+=("$line")
done

for name in BL2_AT S_AT NS_AT; do
	[ -n "${at[$name]:-}" ] || die "no $name in the layout"
done
[ "${at[BL2_AT]}" -ne "${at[S_AT]}" ] || die "BL2_AT and S_AT are the same address"
[ $((at[S_AT] - S_BASE)) -ne $((at[NS_AT] - NS_BASE)) ] ||
	die "S_AT and NS_AT are the same flash offset"

inside() { # NAME BASE
	local a=${at[$1]}
	[ "$a" -ge "$2" ] && [ "$a" -lt $(($2 + TOTAL)) ] ||
		die "$1 $(printf '0x%08X' "$a") is outside the flash [$(printf '0x%08X' "$2"), $(printf '0x%08X' $(($2 + TOTAL))))"
}
inside BL2_AT "$S_BASE"
inside S_AT "$S_BASE"
inside NS_AT "$NS_BASE"

printf '%s\n' "${lines[@]}"
