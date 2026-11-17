#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# The heap trap's failed-allocation hook must run with the flash cache off
# (rule 44): it is called from inside heap_caps_* in whichever task or ISR
# failed. This checks the linked ELF, not the source, because placement is
# decided by the linker script and a stray string literal is invisible in C++:
#   1. onAllocFailed, heapFailPush and heapTrapCopyName (and putPlaceholder,
#      if it was not inlined) are in internal IRAM;
#   2. every direct call they make lands in IRAM or ROM;
#   3. no literal they load points into flash rodata (0x3C000000-0x3DFFFFFF),
#      where a string literal would live; and the only flash CODE addresses
#      they load are heap_caps_get_free_size and heap_caps_get_largest_free_
#      block, in onAllocFailed alone, which calls them only from a task with
#      the cache on (its spi_flash_cache_enabled() test).
# Not caught: an address computed at run time, or an inlined callee's own
# literal pool placed elsewhere; neither occurs in this code today.
# Usage: tests/release/heaptrap-iram.sh <AirRadar.ino.elf> [path/to/toolchain/bin]
set -euo pipefail
elf="${1:?usage: $0 <AirRadar.ino.elf> [toolchain bin]}"
if [ $# -ge 2 ]; then xbin=$2
else
  nms=("$HOME"/Library/Arduino15/packages/esp32/tools/esp-x32/*/bin/xtensa-esp32s3-elf-nm)
  xbin=$(dirname "${nms[0]}")
fi
NM="$xbin/xtensa-esp32s3-elf-nm"
OD="$xbin/xtensa-esp32s3-elf-objdump"
[ -x "$NM" ] && [ -x "$OD" ] || { echo "heaptrap-iram: no xtensa toolchain at '$xbin'" >&2; exit 2; }

fails=0
bad() { echo "FAIL $1"; fails=$((fails + 1)); }
syms=$("$NM" -S -C "$elf")
in_iram() { local a=$((16#$1)); [ $a -ge $((16#40370000)) ] && [ $a -lt $((16#403E0000)) ]; }
in_rom()  { local a=$((16#$1)); [ $a -ge $((16#40000000)) ] && [ $a -lt $((16#40060000)) ]; }

check() {   # <demangled name prefix> <required: 1|0> <flash-code literals allowed: 1|0>
  local fn=$1 required=$2 allow=$3 line addr size
  line=$(printf '%s\n' "$syms" | awk -v f="$fn" '{n=$4; for(i=5;i<=NF;i++) n=n" "$i}
         index(n, f"(") == 1 && ($3 == "T" || $3 == "t") && !hit {print $1, $2; hit=1}')
  if [ -z "$line" ]; then
    [ "$required" = 1 ] && bad "$fn is not in the ELF (is the heap trap linked?)"
    [ "$required" = 1 ] || echo "ok   $fn inlined into its callers (checked there)"
    return
  fi
  read -r addr size <<<"$line"
  if ! in_iram "$addr"; then bad "$fn is at 0x$addr, not IRAM"; return; fi
  local stop dis n=0 f0=$fails
  stop=$(printf '0x%x' $((16#$addr + 16#$size)))
  dis=$("$OD" -d -C "$elf" --start-address="0x$addr" --stop-address="$stop")
  # 2. direct calls
  while read -r tgt; do
    [ -z "$tgt" ] && continue
    n=$((n + 1))
    in_iram "$tgt" || in_rom "$tgt" || bad "$fn calls 0x$tgt, outside IRAM and ROM"
  done < <(printf '%s\n' "$dis" | awk '$3 ~ /^call(0|4|8|12)$/ {print $4}')
  # 3. loaded literals: "l32r aN, <pool> (VALUE <sym>)"
  while read -r val sym; do
    [ -z "$val" ] && continue
    local v=$((16#$val))
    if [ $v -ge $((16#3C000000)) ] && [ $v -lt $((16#3E000000)) ]; then
      bad "$fn loads 0x$val $sym: flash rodata (a string literal?)"
    elif [ $v -ge $((16#42000000)) ] && [ $v -lt $((16#44000000)) ]; then
      case "$allow:$sym" in
        1:"<heap_caps_get_free_size>"|1:"<heap_caps_get_largest_free_block>") ;;
        *) bad "$fn loads flash code 0x$val $sym" ;;
      esac
    fi
  done < <(printf '%s\n' "$dis" | sed -n 's/.*l32r.*(\([0-9a-f]\{8\}\) \(<[^>]*>\)\{0,1\}.*/\1 \2/p')
  if [ $fails -eq $f0 ]; then echo "ok   $fn in IRAM at 0x$addr ($((16#$size)) B, $n direct call(s) checked)"; fi
}

check onAllocFailed 1 1
check heapFailPush 1 0
check heapTrapCopyName 1 0
check putPlaceholder 0 0
if [ $fails -gt 0 ]; then
  echo "FAIL the heap trap's alloc-failed path is not cache-safe ($fails problem(s))"
  exit 1
fi
echo "ok   heap trap hook is IRAM-resident and loads nothing from flash rodata"
