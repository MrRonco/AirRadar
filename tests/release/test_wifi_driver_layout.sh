#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# wifi-driver-layout.sh against synthetic symbol tables (rules 18 and 27: a
# checker never seen to fail proves nothing). A stub nm prints a fixture
# table; the base one is the RC10-plus-bound release ELF's own five lines.
#   tests/release/test_wifi_driver_layout.sh
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
CHECK="$HERE/wifi-driver-layout.sh"
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
mkdir -p "$W/bin"
printf '#!/bin/sh\ncat "%s/nm.txt"\n' "$W" > "$W/bin/xtensa-esp32s3-elf-nm"
chmod +x "$W/bin/xtensa-esp32s3-elf-nm"
: > "$W/fw.elf"
BASE='3fcaaf08 00000068 B g_wifi_menuconfig
3fc9983c 000000dc D g_eb_list_desc
3fcac710 000000c0 B g_lmac_cnt
3fc9947c 000003c0 D TxRxCxt
3fcef954 A pTxRx
3fcef908 A g_wifi_menuconfig_ptr
421043dc 00000067 T force_txrx_off'
fails=0
expect() {   # <ok|FAIL> <name> <symbol table>
  local want=$1 name=$2 out rc
  printf '%s\n' "$3" > "$W/nm.txt"
  out=$("$CHECK" "$W/fw.elf" "$W/bin" 2>&1); rc=$?
  if { [ "$want" = ok ] && [ $rc -eq 0 ]; } || { [ "$want" = FAIL ] && [ $rc -ne 0 ]; }; then
    echo "ok   $name: $want"
  else
    echo "FAIL $name: wanted $want, got rc $rc: $out"; fails=$((fails + 1))
  fi
}
sub() { printf '%s\n' "$BASE" | sed "$1"; }
expect ok   release        "$BASE"
expect FAIL menucfg-size   "$(sub 's/^3fcaaf08 00000068/3fcaaf08 0000006c/')"
expect FAIL desc-size      "$(sub 's/^3fc9983c 000000dc/3fc9983c 000000c8/')"
expect FAIL cnt-size       "$(sub 's/^3fcac710 000000c0/3fcac710 000000b4/')"
expect FAIL txrx-size      "$(sub 's/^3fc9947c 000003c0/3fc9947c 000003b8/')"
expect FAIL desc-unaligned "$(sub 's/^3fc9983c/3fc9983e/')"
expect FAIL cnt-in-psram   "$(sub 's/^3fcac710/3c0ac710/')"
expect FAIL cnt-past-dram  "$(sub 's/^3fcac710/3fcfff80/')"
expect FAIL desc-is-code   "$(sub 's/ D g_eb_list_desc/ T g_eb_list_desc/')"
expect FAIL menucfg-gone   "$(sub '/g_wifi_menuconfig$/d')"
expect FAIL menucfg-twice  "$BASE
3fcab000 00000068 b g_wifi_menuconfig"
expect FAIL ptxrx-gone     "$(sub '/ pTxRx$/d')"
expect FAIL ptxrx-not-rom  "$(sub 's/^3fcef954 A pTxRx/3fcef954 00000004 B pTxRx/')"
expect FAIL ptxrx-outside  "$(sub 's/^3fcef954 A pTxRx/40001000 A pTxRx/')"
expect FAIL ptxrx-odd      "$(sub 's/^3fcef954 A pTxRx/3fcef956 A pTxRx/')"
expect ok   lowercase-data "$(sub 's/ B g_lmac_cnt/ b g_lmac_cnt/')"
# The sizes come from config.h: a config.h that says otherwise fails.
sed 's/^#define AR_WIFI_LMAC_CNT_BYTES .*/#define AR_WIFI_LMAC_CNT_BYTES 200/' \
  "$HERE/../../firmware/AirRadar/src/config.h" > "$W/config.h"
printf '%s\n' "$BASE" > "$W/nm.txt"
"$CHECK" "$W/fw.elf" "$W/bin" "$W/config.h" >/dev/null 2>&1 &&
  { echo "FAIL config-drift passed"; fails=$((fails + 1)); } || echo "ok   config-drift: FAIL"
grep -q '^#define AR_WIFI_LMAC_CNT_BYTES ' "$HERE/../../firmware/AirRadar/src/config.h" ||
  { echo "FAIL config.h no longer defines AR_WIFI_LMAC_CNT_BYTES"; fails=$((fails + 1)); }
"$CHECK" "$W/missing.elf" "$W/bin" >/dev/null 2>&1 &&
  { echo "FAIL missing file passed"; fails=$((fails + 1)); } || echo "ok   missing file: FAIL"
"$CHECK" "$W/fw.elf" "$W/nobin" >/dev/null 2>&1 &&
  { echo "FAIL missing nm passed"; fails=$((fails + 1)); } || echo "ok   missing nm: FAIL"
[ $fails -eq 0 ] && echo "ok   wifi-driver-layout.sh: all cases" || { echo "FAIL $fails case(s)"; exit 1; }
