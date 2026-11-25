#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
#
# Rule 46 on the LINKED image (security review L-2). net/wifi_rxbound reads
# the Wi-Fi driver's own state at offsets decoded from the prebuilt
# esp32s3-libs 3.3.10 objects, and its static_assert pins the core's version
# string, not the library binary: a re-published libs package, or a swapped
# lib directory, would pass it with a field moved. This checks the symbols the
# offsets hang off, as the linker placed them:
#   g_wifi_menuconfig  AR_WIFI_MENUCONFIG_BYTES  (the config copy)
#   g_eb_list_desc     AR_WIFI_EB_DESC_BYTES     (the pool descriptors)
#   g_lmac_cnt         AR_WIFI_LMAC_CNT_BYTES    (the refusal counters)
#   TxRxCxt            AR_WIFI_TXRX_BYTES        (the context pTxRx names)
# each defined once, as data, with exactly that size, 4-aligned and wholly in
# internal DRAM (SOC_DRAM_LOW..SOC_DRAM_HIGH, 0x3FC88000..0x3FD00000); and
# pTxRx an absolute (ROM-linker) symbol, 4-aligned, in that DRAM. The sizes
# are read from config.h, so the constants and this gate cannot drift apart.
# A size match does not prove every offset inside is unchanged; the boot
# verdict (layout, dyn) covers the descriptor, and a core or libs change still
# means decoding again (rule 46). Tested by tests/release/test_wifi_driver_layout.sh.
# Usage: tests/release/wifi-driver-layout.sh <AirRadar.ino.elf> <toolchain bin> [config.h]
set -uo pipefail
elf="${1:?usage: $0 <AirRadar.ino.elf> <toolchain bin> [config.h]}"
bin="${2:?usage: $0 <AirRadar.ino.elf> <toolchain bin> [config.h]}"
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cfg="${3:-$here/../../firmware/AirRadar/src/config.h}"
nm="$bin/xtensa-esp32s3-elf-nm"
[ -r "$elf" ] || { echo "FAIL wifi-driver-layout: cannot read $elf"; exit 1; }
[ -x "$nm" ] || { echo "FAIL wifi-driver-layout: $(basename "$nm") not found"; exit 1; }
[ -r "$cfg" ] || { echo "FAIL wifi-driver-layout: cannot read $cfg"; exit 1; }
want() {   # <macro>: its value in config.h, decimal
  awk -v m="$1" '$1 == "#define" && $2 == m { print $3; exit }' "$cfg"
}
syms=$("$nm" -S "$elf" 2>/dev/null) || { echo "FAIL wifi-driver-layout: nm could not read $elf"; exit 1; }
fails=0
bad() { echo "FAIL wifi-driver-layout: $1"; fails=$((fails + 1)); }
DLO=$((0x3FC88000)); DHI=$((0x3FD00000))
check_data() {   # <symbol> <config macro>
  local sym=$1 macro=$2 size n rows addr got typ
  size=$(want "$macro")
  case "$size" in ''|*[!0-9]*) bad "$macro is not a number in config.h"; return ;; esac
  rows=$(printf '%s\n' "$syms" | awk -v s="$sym" 'NF == 4 && $4 == s')
  n=$(printf '%s' "$rows" | grep -c . || true)
  if [ "$n" -ne 1 ]; then bad "$sym defined $n times with a size (want 1)"; return; fi
  read -r addr got typ _ <<<"$rows"
  case "$typ" in [bBdD]) ;; *) bad "$sym is type $typ, not data"; return ;; esac
  addr=$((16#$addr)); got=$((16#$got))
  [ "$got" -eq "$size" ] || bad "$sym is $got B, config.h $macro says $size"
  [ $((addr % 4)) -eq 0 ] || bad "$sym is not 4-aligned"
  { [ "$addr" -ge "$DLO" ] && [ $((addr + got)) -le "$DHI" ]; } || bad "$sym is not wholly in internal DRAM"
}
check_data g_wifi_menuconfig AR_WIFI_MENUCONFIG_BYTES
check_data g_eb_list_desc    AR_WIFI_EB_DESC_BYTES
check_data g_lmac_cnt        AR_WIFI_LMAC_CNT_BYTES
check_data TxRxCxt           AR_WIFI_TXRX_BYTES
rows=$(printf '%s\n' "$syms" | awk '$NF == "pTxRx"')
n=$(printf '%s' "$rows" | grep -c . || true)
if [ "$n" -ne 1 ]; then
  bad "pTxRx defined $n times (want 1)"
else
  set -- $rows
  if [ $# -ne 3 ] || [ "$2" != A ]; then
    bad "pTxRx is not an absolute (ROM) symbol"
  else
    a=$((16#$1))
    [ $((a % 4)) -eq 0 ] && [ "$a" -ge "$DLO" ] && [ $((a + 4)) -le "$DHI" ] ||
      bad "pTxRx is not a 4-aligned word in internal DRAM"
  fi
fi
[ "$fails" -eq 0 ] || exit 1
echo "ok   wifi-driver-layout: the RX pool's driver symbols are the sizes rule 46 decoded"
