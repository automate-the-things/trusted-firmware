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

# String-literal vectors -- SYS_INFO's reply payloads, #5. These are not hex
# numbers, so they get their own block, but \x escapes are spelled identically
# in a C string literal and a Go one, which means the quoted text can be
# compared directly rather than decoded.
c_str=$(sed -n 's/^#define TFWV_SYSINFO_\([A-Z_]*\)_REPLY *"\(.*\)"$/\1 \2/p' "$C" | sort)
g_str=$(sed -n 's/^\tSysInfo\([A-Za-z]*\) *= *"\(.*\)"$/\1 \2/p' "$G" | sort)

if [ -z "$c_str" ]; then echo "no SYS_INFO reply vectors found in $C"; fail=1; fi
c_str_only=$(comm -23 <(echo "$c_str" | awk '{print $2}' | sort -u) <(echo "$g_str" | awk '{print $2}' | sort -u))
g_str_only=$(comm -13 <(echo "$c_str" | awk '{print $2}' | sort -u) <(echo "$g_str" | awk '{print $2}' | sort -u))

if [ -n "$c_str_only" ]; then
  echo "string vector(s) in $C with no counterpart in $G:"; echo "$c_str_only"; fail=1
fi
if [ -n "$g_str_only" ]; then
  echo "string vector(s) in $G with no counterpart in $C:"; echo "$g_str_only"; fail=1
fi
if [ -n "$c_str" ] && [ -z "$c_str_only" ] && [ -z "$g_str_only" ]; then
  echo "SYS_INFO reply vectors agree: $(echo "$c_str" | wc -l) values, both languages"
fi

# CAPS reply vectors -- the protocol version bytes and the six-byte pin page,
# #12 -- string literals compared the same way, by NAME and VALUE together: the
# version pair and a pin page must not be able to swap places and still agree.
c_caps=$(sed -n 's/^#define TFWV_CAPS_\([A-Z0-9_]*\)_REPLY *"\(.*\)"$/\1 \2/p' "$C" | tr 'A-Z' 'a-z' | sort)
g_caps=$(sed -n 's/^\tCaps\([A-Za-z0-9]*\)Reply *= *"\(.*\)"$/\1 \2/p' "$G" | tr 'A-Z' 'a-z' | sort)

if [ -z "$c_caps" ]; then
  echo "no CAPS reply vectors found in $C"; fail=1
elif [ "$c_caps" != "$g_caps" ]; then
  echo "CAPS reply vectors differ:"; echo "  $C:"; echo "$c_caps" | sed 's/^/    /'
  echo "  $G:"; echo "$g_caps" | sed 's/^/    /'; fail=1
else
  echo "CAPS reply vectors agree: $(echo "$c_caps" | wc -l) values, both languages"
fi

# APP_INFO reply vectors, #51 -- the runner and the descriptor, compared by NAME
# and VALUE together as CAPS is: the example, the overrun and the refused
# descriptor must not be able to swap places and still agree.
c_app=$(sed -n 's/^#define TFWV_APPINFO_\([A-Z0-9_]*\)_REPLY *"\(.*\)"$/\1 \2/p' "$C" | tr 'A-Z' 'a-z' | sort)
g_app=$(sed -n 's/^\tAppInfo\([A-Za-z0-9]*\)Reply *= *"\(.*\)"$/\1 \2/p' "$G" | tr 'A-Z' 'a-z' | sort)

if [ -z "$c_app" ]; then
  echo "no APP_INFO reply vectors found in $C"; fail=1
elif [ "$c_app" != "$g_app" ]; then
  echo "APP_INFO reply vectors differ:"; echo "  $C:"; echo "$c_app" | sed 's/^/    /'
  echo "  $G:"; echo "$g_app" | sed 's/^/    /'; fail=1
else
  echo "APP_INFO reply vectors agree: $(echo "$c_app" | wc -l) values, both languages"
fi

# APP_CMD vectors, #635 -- requests, replies and statuses, compared by NAME and
# VALUE together as APP_INFO is: TFWV_APPCMD_<NAME>_<KIND> against
# AppCmd<Name><Kind>, a status's C `u` suffix dropped. A trailing-byte request
# must not be able to swap places with the blink count and still agree.
c_cmd=$(sed -n -e 's/^#define TFWV_APPCMD_\([A-Z0-9]*\)_\([A-Z]*\) *"\(.*\)"$/\1\2 \3/p' \
               -e 's/^#define TFWV_APPCMD_\([A-Z0-9]*\)_STATUS *\([0-9]*\)u$/\1status \2/p' "$C" |
        tr 'A-Z' 'a-z' | sort)
g_cmd=$(sed -n -e 's/^\tAppCmd\([A-Za-z0-9]*\) *= *"\(.*\)"$/\1 \2/p' \
               -e 's/^\tAppCmd\([A-Za-z0-9]*Status\) *= *\([0-9]*\)$/\1 \2/p' "$G" |
        tr 'A-Z' 'a-z' | sort)

if [ -z "$c_cmd" ]; then
  echo "no APP_CMD vectors found in $C"; fail=1
elif [ "$c_cmd" != "$g_cmd" ]; then
  echo "APP_CMD vectors differ:"; echo "  $C:"; echo "$c_cmd" | sed 's/^/    /'
  echo "  $G:"; echo "$g_cmd" | sed 's/^/    /'; fail=1
else
  echo "APP_CMD vectors agree: $(echo "$c_cmd" | wc -l) values, both languages"
fi

# Application evidence, #51 -- the claims set with the application's 32 bytes
# in 273 and the one without, and the bytes themselves. Compared by name and
# value; the C name's underscores go, so WITH_UCCS meets WithUccs.
c_ev=$(sed -n 's/^#define TFWV_APPEV_\([A-Z0-9_]*\) *"\(.*\)"$/\1 \2/p' "$C" | tr 'A-Z' 'a-z' | tr -d '_' | sort)
g_ev=$(sed -n 's/^\tAppEv\([A-Za-z0-9]*\) *= *"\(.*\)"$/\1 \2/p' "$G" | tr 'A-Z' 'a-z' | sort)

if [ -z "$c_ev" ]; then
  echo "no application evidence vectors found in $C"; fail=1
elif [ "$c_ev" != "$g_ev" ]; then
  echo "application evidence vectors differ:"; echo "  $C:"; echo "$c_ev" | sed 's/^/    /'
  echo "  $G:"; echo "$g_ev" | sed 's/^/    /'; fail=1
else
  echo "application evidence vectors agree: $(echo "$c_ev" | wc -l) values, both languages"
fi

# Image trailer v1 signed spans, #76 -- compared by NAME and VALUE together: a
# board's span and the mismatched or unbound one must not be able to swap
# places and still agree.
c_tr=$(sed -n 's/^#define TFWV_TRAILER_\([A-Z0-9_]*\)_SPAN *"\(.*\)"$/\1 \2/p' "$C" | tr 'A-Z' 'a-z' | sort)
g_tr=$(sed -n 's/^\tTrailer\([A-Za-z0-9]*\)Span *= *"\(.*\)"$/\1 \2/p' "$G" | tr 'A-Z' 'a-z' | sort)

if [ -z "$c_tr" ]; then
  echo "no image trailer vectors found in $C"; fail=1
elif [ "$c_tr" != "$g_tr" ]; then
  echo "image trailer vectors differ:"; echo "  $C:"; echo "$c_tr" | sed 's/^/    /'
  echo "  $G:"; echo "$g_tr" | sed 's/^/    /'; fail=1
else
  echo "image trailer vectors agree: $(echo "$c_tr" | wc -l) values, both languages"
fi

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
