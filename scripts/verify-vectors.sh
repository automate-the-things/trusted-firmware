#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The C and Go mirrors of the wire vectors must carry identical values. A
# vector only the C side pins is recomputed with sha256sum instead.
set -euo pipefail

C=testdata/vectors.h
G=sdk/go/internal/vectors/vectors.go
A=sdk/go/ota_auth_vectors_test.go
fail=0

# The values of each side, normalised to bare lowercase hex. On the Go side only
# a // comment may follow the literal: a line with anything else keeps its text,
# which equals no C value, so it is reported and never dropped. A C line that is
# more than the literal is reported whole, whether or not Go has the value.
crc='^#define TFWV_CRC_[A-Z0-9_]*_RESULT *0x([0-9A-Fa-f]+)u$'
c_vals=$(sed -nE "s/$crc/\1/p" "$C" | tr 'A-F' 'a-f' | sort)
c_odd=$(sed -nE "/^#define[[:blank:]]+TFWV_CRC_[A-Za-z0-9_]*_RESULT([^A-Za-z0-9_]|\$)/{
  /$crc/!p
}" "$C")
g_vals=$(sed -n 's/^\tCRC[A-Za-z]* *= *0x//p' "$G" \
         | sed -E 's,^([0-9A-Fa-f]+)[[:blank:]]*(//.*)?$,\1,' | tr 'A-F' 'a-f' | sort)

if [ -z "$c_vals" ]; then echo "no CRC result vectors found in $C"; fail=1; fi

if [ -n "$c_odd" ]; then
  echo "CRC result(s) in $C that are not one 0x...u literal:"; echo "$c_odd"; fail=1
fi

# Compare the value sets. Names differ by language convention; the VALUES are
# the contract, and a value present on one side and absent on the other is the
# failure this exists to catch.
c_only=$(comm -23 <(echo "$c_vals" | sort -u) <(echo "$g_vals" | sort -u))
g_only=$(comm -13 <(echo "$c_vals" | sort -u) <(echo "$g_vals" | sort -u))

if [ -n "$c_only" ]; then
  echo "value(s) in $C with no counterpart in $G:"; echo "$c_only" | sed 's/^/  0x/'; fail=1
fi
if [ -n "$g_only" ]; then
  echo "value(s) in $G with no counterpart in $C:"; echo "$g_only" | sed 's/^/  0x/'; fail=1
fi

# Wire frames: encoded byte strings rather than hex results, compared the same
# way -- by VALUE, not by name, since the two languages spell a byte string
# differently. A frame one side pins and the other does not is the failure, and
# a Go line with text after the literal keeps it, so it equals no C frame.
# Equal text is equal bytes only where each escape is two digits and no digit
# follows it: C's \x takes every hex digit there is, Go's takes two. So a line
# of either side that is not one literal of \xHH throughout is reported whole.
c_frames=$(sed -n 's/^#define TFWV_FRAME_[A-Z0-9_]* "\(.*\)"$/\1/p' "$C" | sort)
g_frames=$(sed -n 's/^\tFrame[A-Za-z0-9]* *= *"/"/p' "$G" | sed 's/^"\(.*\)"$/\1/' | sort)
c_odd=$(sed -nE '/^#define[[:blank:]]+TFWV_FRAME_/{
  /^#define TFWV_FRAME_[A-Z0-9_]* "(\\x[0-9A-Fa-f]{2})+"$/!p
}' "$C")
g_odd=$(sed -nE '/^\tFrame[A-Za-z0-9_]*[[:blank:]]*=/{
  /^\tFrame[A-Za-z0-9]* *= *"(\\x[0-9A-Fa-f]{2})+"$/!p
}' "$G")

if [ -z "$c_frames" ]; then echo "no wire frame vectors found in $C"; fail=1; fi
for side in "$C:$c_odd" "$G:$g_odd"; do
  if [ -n "${side#*:}" ]; then
    echo "wire frame(s) in ${side%%:*} that are not \\xHH throughout:"; echo "${side#*:}"; fail=1
  fi
done
cf_only=$(comm -23 <(echo "$c_frames") <(echo "$g_frames"))
gf_only=$(comm -13 <(echo "$c_frames") <(echo "$g_frames"))
if [ -n "$cf_only" ]; then
  echo "wire frame(s) in $C with no counterpart in $G:"; echo "$cf_only"; fail=1
fi
if [ -n "$gf_only" ]; then
  echo "wire frame(s) in $G with no counterpart in $C:"; echo "$gf_only"; fail=1
fi

if [ "$fail" = 0 ]; then
  echo "wire vectors agree: $(echo "$c_vals" | wc -l) CRC values and" \
       "$(echo "$c_frames" | wc -l) wire frames, both languages"
fi

# The byte strings that carry a name both languages have, compared by NAME and
# VALUE together: two vectors of a family must not be able to swap places and
# still agree. TFWV_CAPS_PIN13_REPLY meets CapsPin13Reply as capspin13reply. A
# name's value is all that follows it on its line, so what is not one literal of
# \xHH throughout, or one number for a status, is refused by name on either side
# and never dropped, and so are two names of one side that meet the other side
# as the same name. Only a length and an offset are left out: the C tests alone
# need them.
c_family() {
  sed -nE "s/^#define[[:blank:]]+(TFWV_$1_[A-Za-z0-9_]*)[[:blank:]]*/\1 /p" "$C" |
    sed -E '/^[A-Z0-9_]+_(LEN|HASH_AT) /d'
}
g_family() {
  sed -nE "s/^\t($1[A-Za-z0-9_]*)[[:blank:]]*(=[[:blank:]]*)?/\1 /p" "$G" |
    sed -E '/^[A-Za-z0-9]+Len /d'
}
# Literals that passed the check as "name bytes", the bytes in lowercase hex.
decode() { sed -E 's/^TFWV_//; s/u$//; s/["_]|\\x//g' | tr 'A-Z' 'a-z' | sort; }
# The names that decode makes the same as an earlier one, each with that one.
# The key has to fold a name as decode does, and to take every name it takes.
clashes() {
  awk '{ key = tolower($1); gsub(/_/, "", key)
         if (key in first) print first[key] " and " $1; else first[key] = $1 }'
}

compare() { # compare <what> <C family> <Go family>
  local c g c_odd g_odd c_same g_same side hex='"(\\x[0-9A-Fa-f]{2})+"'
  local string_status='/^[A-Za-z0-9_]+status "/I{p;d}'
  c=$(c_family "$2"); g=$(g_family "$3")
  if [ -z "$c" ]; then echo "no $1 vectors found in $C"; fail=1; return; fi

  c_odd=$(sed -nE "$string_status; /^([A-Z0-9_]+ $hex|[A-Z0-9_]+_STATUS [0-9]+u)\$/!p" <<< "$c")
  g_odd=$(sed -nE "$string_status; /^([A-Za-z0-9]+ $hex|[A-Za-z0-9]+Status [0-9]+)\$/!p" <<< "$g")
  for side in "$C:$c_odd" "$G:$g_odd"; do
    if [ -n "${side#*:}" ]; then
      echo "$1 vector(s) in ${side%%:*} that are not \\xHH throughout, or one number for a status:"
      sed 's/^/  /' <<< "${side#*:}"; fail=1
    fi
  done
  c_same=$(clashes <<< "$c"); g_same=$(clashes <<< "$g")
  for side in "$C:$c_same" "$G:$g_same"; do
    if [ -n "${side#*:}" ]; then
      echo "$1 vectors in ${side%%:*} whose names differ only in case or underscores:"
      sed 's/^/  /' <<< "${side#*:}"; fail=1
    fi
  done
  if [ -n "$c_odd$g_odd$c_same$g_same" ]; then return; fi

  c=$(decode <<< "$c"); g=$(decode <<< "$g")
  if [ "$c" != "$g" ]; then
    echo "$1 vectors differ:"; fail=1
    comm -23 <(echo "$c") <(echo "$g") | sed "s,^,  $C: ,"
    comm -13 <(echo "$c") <(echo "$g") | sed "s,^,  $G: ,"
  else
    echo "$1 vectors agree: $(echo "$c" | wc -l) values, both languages"
  fi
}

compare "SYS_INFO reply" SYSINFO SysInfo
compare "CAPS reply" CAPS Caps
compare "APP_INFO reply" APPINFO AppInfo
compare "APP_CMD" APPCMD AppCmd
compare "application evidence" APPEV AppEv
compare "image trailer" TRAILER Trailer

# The quoted fragments of a macro, one a line, the same joined, and the value of
# a numeric one, which only blanks and one comment may follow (a // one that ends
# in a backslash would take the next line with it). All are empty for a macro
# that is not there, and the number for one that is more than a literal. A string
# that does not close on its line is given from its quote on: no reader below
# takes a quote, so a string continued on the next line is refused.
c_frags() {
  awk -v name="$1" '$1 == "#define" && $2 == name { on = 1 }
    on { line = $0
         while (match(line, /"([^"\\]|\\.)*"/)) {
           printf "%s\n", substr(line, RSTART + 1, RLENGTH - 2)
           line = substr(line, RSTART + RLENGTH) }
         if (i = index(line, "\"")) printf "%s\n", substr(line, i)
         if ($0 !~ /\\$/) exit }' "$C"
}
c_text() { c_frags "$1" | tr -d '\n'; }
c_num() {
  local comment='/\*([^*]|\*+[^*/])*\*+/|//(.*[^\\[:blank:]])?'
  sed -nE "s,^#define $1[[:blank:]]+(0x[0-9A-Fa-f]+|[0-9]+)u[[:blank:]]*($comment)?[[:blank:]]*\$,\1,p" "$C"
}
# A macro's \xHH text as bare lowercase hex, that hex as \xHH text again, and
# the SHA-256 of the bytes such text spells. An escape ends with its fragment in
# C, so each fragment is \xHH throughout or the macro is named as not being so,
# which equals no hex.
c_hex() {
  local frags re=$'^(\\\\x[0-9A-Fa-f]{2}|\n)*$'
  frags=$(c_frags "$1")
  if [[ $frags =~ $re ]]; then
    printf '%s' "$frags" | sed 's/\\x//g' | tr -d '\n' | tr 'A-F' 'a-f'
  else
    printf 'not \\xHH throughout: %s' "${frags//$'\n'/ }"
  fi
}
# A macro's plain text and \xHH escapes, joined for printf %b. It fails unless
# bash and C read each fragment alike: no other escape, and no third hex digit.
c_input() {
  local frags re='^([^\\"]|\\x[0-9A-Fa-f]{2})*$' long='\\x[0-9A-Fa-f]{3}'
  frags=$(c_frags "$1")
  printf '%s' "${frags//$'\n'/}"
  [[ $frags =~ $re && ! $frags =~ $long ]]
}
esc() { printf '%s' "$1" | sed 's/../\\x&/g'; }
sha() { printf '%b' "$1" | sha256sum | cut -d' ' -f1; }

# SHA-256, HMAC and the CSR's CertificationRequestInfo have no Go mirror: the
# C literal is the one copy, so each is recomputed here, outside the firmware.
# FIPS 180-4 examples; the empty string is the one input with no macro.
bad=0
for v in ABC EMPTY 448; do
  want=$(c_text "TFWV_SHA256_$v"); in=
  if [ "$v" != EMPTY ]; then
    if ! in=$(c_input "TFWV_SHA256_${v}_INPUT"); then
      echo "TFWV_SHA256_${v}_INPUT in $C is not plain text and \\xHH: $in"; bad=1
    fi
    if [ -z "$in" ]; then echo "no TFWV_SHA256_${v}_INPUT found in $C"; bad=1; fi
  fi
  if [ "$(sha "$in")" != "$want" ]; then
    echo "TFWV_SHA256_$v in $C is not the SHA-256 of its input: '$want'"; bad=1
  fi
done
if [ "$bad" = 0 ]; then echo "SHA-256 vectors hold: 3 digests recomputed"; else fail=1; fi

# RFC 4231 test case 1: H(K ^ opad || H(K ^ ipad || data)), K under one block.
key=$(c_num TFWV_HMAC_TC1_KEY_BYTE); len=$(c_num TFWV_HMAC_TC1_KEY_LEN)
want=$(c_text TFWV_HMAC_TC1); bad=0
if ! data=$(c_input TFWV_HMAC_TC1_DATA); then
  echo "TFWV_HMAC_TC1_DATA in $C is not plain text and \\xHH: $data"; bad=1
fi
pad() { # pad <byte>: the 64-byte key block XORed with it, as \xHH text
  local i
  for ((i = 0; i < 64; i++)); do printf '\\x%02x' $(((i < len ? key : 0) ^ $1)); done
}
if [ -z "$key" ] || [ -z "$len" ] || [ -z "$data" ] || [ -z "$want" ]; then
  echo "no HMAC vector found in $C"; fail=1
elif [ "$(sha "$(pad 0x5c)$(esc "$(sha "$(pad 0x36)$data")")")" != "$want" ]; then
  echo "TFWV_HMAC_TC1 in $C is not the HMAC-SHA-256 of its key and data: '$want'"; fail=1
elif [ "$bad" = 0 ]; then
  echo "HMAC-SHA-256 vector holds: 1 tag recomputed"
else
  fail=1
fi

bad=0
for v in CSR CSR_V2; do
  cri=$(c_hex "TFWV_${v}_CRI"); len=$(c_num "TFWV_${v}_CRI_LEN")
  if [ -z "$cri" ]; then
    echo "no TFWV_${v}_CRI found in $C"; bad=1
  elif [[ $cri == not* ]]; then
    echo "TFWV_${v}_CRI in $C is $cri"; bad=1
  elif [ "$((${#cri} / 2))" != "$len" ]; then
    echo "TFWV_${v}_CRI in $C is $((${#cri} / 2)) bytes, its length says '$len'"; bad=1
  elif [ "$(sha "$(esc "$cri")")" != "$(c_hex "TFWV_${v}_CRI_DIGEST")" ]; then
    echo "TFWV_${v}_CRI_DIGEST in $C is not the SHA-256 of TFWV_${v}_CRI"; bad=1
  fi
done
if [ "$bad" = 0 ]; then echo "CSR vectors hold: 2 digests recomputed"; else fail=1; fi

# The OTA_ACTIVATE Sig_structure, #137 -- \xHH text in C, bare hex in the Go
# test. HASH_AT is where its measurement, 00..1f, starts.
c_act=$(c_hex TFWV_OTA_ACTIVATE_SIG_STRUCTURE)
at=$(c_num TFWV_OTA_ACTIVATE_SIG_STRUCTURE_HASH_AT)
g_act=$(sed -n 's/^const otaActivateSigStructure = "\(.*\)"$/\1/p' "$A")
before=${c_act%%"$(printf '%02x' {0..31})"*}
if [ -z "$c_act" ]; then
  echo "no OTA_ACTIVATE vector found in $C"; fail=1
elif [ "$c_act" != "$g_act" ]; then
  echo "OTA_ACTIVATE vectors differ:"; echo "  $C: $c_act"; echo "  $A: $g_act"; fail=1
elif [ "$((${#before} / 2))" != "$at" ]; then
  echo "the OTA_ACTIVATE measurement in $C is at $((${#before} / 2)), HASH_AT says '$at'"; fail=1
else
  echo "OTA_ACTIVATE vectors agree: 1 value, both languages"
fi

exit $fail
