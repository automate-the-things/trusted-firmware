#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# tfm-secure-check.sh IMAGE.axf [IMAGE.axf ...]: the size check of a TF-M
# build (row #608, slice 7). Each image is checked against the memory regions
# its own link map names, IMAGE.map beside IMAGE.axf ("Memory Configuration",
# which TF-M's linker script takes from the platform's flash layout: the
# board's secure flash and RAM partitions). What the image uses in a region is
# read from its ELF program headers (arm-none-eabi-readelf -lW): a LOAD
# segment's file bytes count against the region of its load address (flash),
# and its memory bytes against the region of its run address when that is
# another region (RAM: .data and .bss). A region over its length, a segment
# outside every named region, or a missing map or ELF fails the check. A
# segment at file offset 0 holds the ELF headers ahead of its first section
# (arm-none-eabi-readelf -SW): they are not flashed, and are not counted.
#
# READELF overrides the readelf it runs (the tests' stub).
set -euo pipefail

die() {
	echo "tfm-secure-check: $*" >&2
	exit 1
}

READELF=${READELF:-arm-none-eabi-readelf}
[ $# -ge 1 ] || die "usage: tfm-secure-check.sh IMAGE.axf [IMAGE.axf ...]"
command -v "$READELF" >/dev/null || die "$READELF not found"

# check IMAGE: one image against its map; prints one line per region.
check() {
	local axf=$1 map=${1%.axf}.map
	[ -f "$axf" ] || die "no image $axf"
	[ -f "$map" ] || die "no link map $map (beside $axf)"

	# The named regions: "Name Origin Length [Attributes]" lines between
	# "Memory Configuration" and "Linker script and memory map".
	local -a names=() origins=() lengths=() used=()
	local in=0 name origin length _
	while read -r name origin length _; do
		case $name in
		Memory) [ "$origin" = Configuration ] && in=1 && continue ;;
		Linker) [ $in = 1 ] && break ;;
		esac
		[ $in = 1 ] || continue
		case $origin in 0x*) ;; *) continue ;; esac
		[ "$name" = '*default*' ] && continue
		names+=("$name")
		origins+=($((origin)))
		lengths+=($((length)))
		used+=(0)
	done <"$map"
	[ ${#names[@]} -gt 0 ] || die "$map names no memory region (no Memory Configuration)"

	# region ADDR: the index of the named region holding ADDR, or -1.
	region() {
		local a=$1 i
		for i in "${!names[@]}"; do
			if [ "$a" -ge "${origins[$i]}" ] && [ "$a" -lt $((origins[i] + lengths[i])) ]; then
				echo "$i"
				return
			fi
		done
		echo -1
	}

	# The file offsets of the sections that hold file bytes (allocated, not
	# NOBITS, not empty). GNU ld may put the ELF and program headers in the
	# first LOAD segment: at file offset 0 and at the page-aligned address
	# below the first section (BL2 on the STM32H573I-DK: 0x0c000000, under
	# its first region at 0x0c00e000). objcopy writes sections, not
	# segments, so those header bytes are never flashed: the check counts a
	# segment at file offset 0 from its first section.
	local -a secoffs=()
	local secs line stype soff ssize flg
	secs=$("$READELF" -SW "$axf") || die "$READELF -SW $axf failed"
	while read -r line; do
		case $line in '['*']'*) ;; *) continue ;; esac
		read -r _ stype _ soff ssize _ flg _ <<<"${line#*]}"
		case $flg in *A*) ;; *) continue ;; esac
		[ "$stype" != NOBITS ] && [ $((16#$ssize)) -gt 0 ] || continue
		secoffs+=($((16#$soff)))
	done <<<"$secs"

	local out type off vaddr paddr filesz memsz seen=0 lr vr skip s
	out=$("$READELF" -lW "$axf") || die "$READELF -lW $axf failed"
	while read -r type off vaddr paddr filesz memsz _; do
		[ "$type" = LOAD ] || continue
		seen=1
		vaddr=$((vaddr))
		paddr=$((paddr))
		filesz=$((filesz))
		memsz=$((memsz))
		if [ $((off)) -eq 0 ] && [ "$filesz" -gt 0 ]; then
			# The headers run to the first section in the segment, or
			# fill it when it holds no section.
			skip=$filesz
			for s in "${secoffs[@]}"; do
				[ "$s" -lt "$skip" ] && skip=$s
			done
			vaddr=$((vaddr + skip))
			paddr=$((paddr + skip))
			filesz=$((filesz - skip))
			memsz=$((memsz - skip))
		fi
		[ "$memsz" -gt 0 ] || continue
		lr=$(region "$paddr")
		vr=$(region "$vaddr")
		if [ "$filesz" -gt 0 ]; then
			[ "$lr" -ge 0 ] || die "$axf: a segment loads at $(printf '0x%08x' "$paddr"), outside every region in $map"
		fi
		[ "$vr" -ge 0 ] || die "$axf: a segment runs at $(printf '0x%08x' "$vaddr"), outside every region in $map"
		if [ "$lr" = "$vr" ]; then
			used[vr]=$((used[vr] + memsz))
		else
			[ "$filesz" -gt 0 ] && used[lr]=$((used[lr] + filesz))
			used[vr]=$((used[vr] + memsz))
		fi
	done <<<"$out"
	[ $seen = 1 ] || die "$axf has no LOAD segment"

	local i bad=0
	for i in "${!names[@]}"; do
		printf '%s %-12s %8d of %8d bytes (%d%%)\n' "${axf##*/}" "${names[$i]}" \
			"${used[$i]}" "${lengths[$i]}" $((used[i] * 100 / (lengths[i] > 0 ? lengths[i] : 1)))
		if [ "${used[$i]}" -gt "${lengths[$i]}" ]; then
			echo "tfm-secure-check: $axf: ${names[$i]} uses ${used[$i]} bytes, over its ${lengths[$i]}" >&2
			bad=1
		fi
	done
	return $bad
}

rc=0
for axf in "$@"; do
	check "$axf" || rc=1
done
exit $rc
