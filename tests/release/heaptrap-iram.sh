#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# The heap trap's failed-allocation hook must run with the flash cache off
# (rule 44): it is called from inside heap_caps_* in whichever task or ISR
# failed. This checks the linked ELF, not the source, because placement is
# decided by the linker script and a stray string literal is invisible in C++:
#   1. the callback heapTrapBegin() registers is the onAllocFailed checked
#      here (its address is loaded there, beside the registration call), and
#      there is exactly one;
#   2. onAllocFailed, heapFailPush, heapFailRingFull, heapTrapHowForStack,
#      heapTrapCopyName and putPlaceholder (each if not inlined) are in
#      internal IRAM;
#   3. every direct call they make lands in IRAM or ROM -- and so does every
#      call those callees make, transitively, MAX_DEPTH levels down;
#   4. no literal any of OUR functions loads points into flash rodata
#      (0x3C000000-0x3DFFFFFF), and every data literal is internal DRAM
#      (0x3FC88000-0x3FCFFFFF: the ring and its lock, never PSRAM);
#   5. the only flash CODE addresses loaded are heap_caps_get_free_size, in
#      onAllocFailed alone, which calls it only from a task with the cache
#      on (its spi_flash_cache_enabled() test).
# Not caught: an address computed at run time, or a callee reached only
# through a function pointer held in data.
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
MAX_DEPTH=3

fails=0
bad() { echo "FAIL $1"; fails=$((fails + 1)); }
syms=$("$NM" -S -C "$elf")
symsraw=$("$NM" -S "$elf")
in_iram() { local a=$((16#$1)); [ $a -ge $((16#40370000)) ] && [ $a -lt $((16#403E0000)) ]; }
in_rom()  { local a=$((16#$1)); [ $a -ge $((16#40000000)) ] && [ $a -lt $((16#40060000)) ]; }

# "<addr> <size>" of the function named <prefix>( (demangled), every match.
find_fn() {
  printf '%s\n' "$syms" | awk -v f="$1" '{n=$4; for(i=5;i<=NF;i++) n=n" "$i}
    (index(n, f"(") == 1 || n == f) && ($3 == "T" || $3 == "t") && NF >= 4 && $2 ~ /^[0-9a-f]+$/ {print $1, $2}'
}
# "<size>" of the function that starts at <addr>, or nothing.
size_at() {
  printf '%s\n' "$symsraw" | awk -v a="$1" '$1 == a && ($3 ~ /^[TtWw]$/) && NF >= 4 {print $2; exit}' || true
}
# Is <addr> the start of any symbol? (A real call targets a function start.)
sym_start() { printf '%s\n' "$symsraw" | awk -v a="$1" '$1 == a {f=1} END {exit !f}'; }
disasm() { "$OD" -d -C "$elf" --start-address="0x$1" --stop-address="$(printf '0x%x' $((16#$1 + 16#$2)))"; }
calls_of() { awk '$3 ~ /^call(0|4|8|12)$/ {print $4}'; }
# "VALUE <sym>" for each l32r literal; the symbol may be absent.
literals_of() { sed -n 's/.*l32r.*(\([0-9a-f]\{8\}\)\( <[^>]*>\)\{0,1\}).*/\1\2/p'; }

check_literals() {   # <fn label> <allow flash code: 1|0> <<< disassembly
  local fn=$1 allow=$2 val sym v
  while read -r val sym; do
    [ -z "$val" ] && continue
    v=$((16#$val))
    if [ $v -ge $((16#3C000000)) ] && [ $v -lt $((16#3E000000)) ]; then
      bad "$fn loads 0x$val ${sym:-}: flash rodata (a string literal?)"
    elif [ $v -ge $((16#3F000000)) ] && [ $v -lt $((16#40000000)) ] &&
         { [ $v -lt $((16#3FC88000)) ] || [ $v -ge $((16#3FD00000)) ]; }; then
      bad "$fn loads data 0x$val ${sym:-} outside internal DRAM"
    elif [ $v -ge $((16#42000000)) ] && [ $v -lt $((16#44000000)) ]; then
      case "$allow:${sym:-}" in
        1:"<heap_caps_get_free_size>") ;;
        *) bad "$fn loads flash code 0x$val ${sym:-}" ;;
      esac
    fi
  done
}

visited=" "
walk() {   # <addr> <size> <label> <depth> <allow>
  local addr=$1 size=$2 label=$3 depth=$4 allow=$5 dis tgt tsize n=0
  # A callee is walked once; an entry (depth 0) always, even if an earlier
  # entry reached it as a callee, because only entries get the literal check.
  [ "$depth" -gt 0 ] && case "$visited" in *" $addr "*) return 0 ;; esac
  visited="$visited$addr "
  dis=$(disasm "$addr" "$size")
  # Literals are checked in OUR functions (depth 0, every one of them is an
  # entry below). IDF's IRAM callees load __func__ assert strings from
  # rodata on their abort path; that is IDF's convention, not judged here.
  [ "$depth" -eq 0 ] && check_literals "$label" "$allow" < <(printf '%s\n' "$dis" | literals_of)
  while read -r tgt; do
    [ -z "$tgt" ] && continue
    n=$((n + 1))
    if in_rom "$tgt"; then continue; fi
    if ! in_iram "$tgt"; then
      # In OUR code any such call fails. In an IDF callee, objdump decodes
      # literal pools as instructions too, so only a call to a real function
      # start counts; a "call" into the middle of nowhere is a decode artefact.
      if [ "$depth" -eq 0 ] || sym_start "$tgt"; then bad "$label calls 0x$tgt, outside IRAM and ROM"; fi
      continue
    fi
    [ "$depth" -ge "$MAX_DEPTH" ] && continue
    tsize=$(size_at "$tgt")
    [ -n "$tsize" ] && walk "$tgt" "$tsize" "$label > 0x$tgt" $((depth + 1)) 0
  done < <(printf '%s\n' "$dis" | calls_of)
  [ "$depth" -eq 0 ] && echo "ok   $label: $n direct call(s), callees walked $MAX_DEPTH deep"
  return 0
}

check() {   # <name> <required: 1|0> <flash-code literals allowed: 1|0>
  local fn=$1 required=$2 allow=$3 hits addr size f0=$fails
  hits=$(find_fn "$fn")
  if [ -z "$hits" ]; then
    if [ "$required" = 1 ]; then bad "$fn is not in the ELF (is the heap trap linked?)"
    else echo "ok   $fn inlined into its callers (checked there)"; fi
    return 0
  fi
  if [ "$(printf '%s\n' "$hits" | wc -l | tr -d ' ')" -ne 1 ]; then
    bad "$fn: more than one definition, cannot tell which is registered"; return 0
  fi
  read -r addr size <<<"$hits"
  if ! in_iram "$addr"; then bad "$fn is at 0x$addr, not IRAM"; return 0; fi
  walk "$addr" "$size" "$fn" 0 "$allow"
  [ $fails -eq $f0 ] && echo "ok   $fn in IRAM at 0x$addr ($((16#$size)) B)"
  return 0
}

# 1. the registered callback is this onAllocFailed
hook=$(find_fn onAllocFailed)
begin=$(find_fn heapTrapBegin)
if [ -z "$hook" ] || [ -z "$begin" ]; then
  bad "onAllocFailed or heapTrapBegin missing (is the heap trap linked?)"
else
  read -r haddr _ <<<"$(printf '%s\n' "$hook" | head -1)"
  read -r baddr bsize <<<"$(printf '%s\n' "$begin" | head -1)"
  bdis=$(disasm "$baddr" "$bsize")
  if ! printf '%s\n' "$bdis" | literals_of | awk '{print $1}' | grep -qx "$haddr"; then
    bad "heapTrapBegin does not load onAllocFailed's address 0x$haddr"
  elif ! printf '%s\n' "$bdis" | grep -q 'heap_caps_register_failed_alloc_callback'; then
    bad "heapTrapBegin does not call heap_caps_register_failed_alloc_callback"
  else
    echo "ok   heapTrapBegin registers onAllocFailed at 0x$haddr"
  fi
fi

check onAllocFailed 1 1
check heapFailPush 1 0
check heapFailRingFull 0 0
check heapTrapHowForStack 0 0
check heapTrapCopyName 1 0
check putPlaceholder 0 0
if [ $fails -gt 0 ]; then
  echo "FAIL the heap trap's alloc-failed path is not cache-safe ($fails problem(s))"
  exit 1
fi
echo "ok   heap trap hook is IRAM-resident and loads nothing from flash rodata"
