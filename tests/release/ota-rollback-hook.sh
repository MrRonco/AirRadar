#!/usr/bin/env bash
# The firmware must define verifyRollbackLater() itself (review S7a). If only
# the core's weak default (returns false) is linked, initArduino() marks every
# new OTA image valid before setup() and bootloader rollback can never fire.
# Usage: tests/release/ota-rollback-hook.sh <AirRadar.ino.elf> [path/to/nm]
set -euo pipefail
elf="${1:?usage: $0 <AirRadar.ino.elf> [nm]}"
nm="${2:-$(ls "$HOME"/Library/Arduino15/packages/esp32/tools/esp-x32/*/bin/xtensa-esp32s3-elf-nm 2>/dev/null | head -1)}"
sym=$("$nm" "$elf" | awk '$3 == "verifyRollbackLater" {print $2}')
if [ "$sym" != "T" ]; then
  echo "FAIL verifyRollbackLater is '${sym:-absent}', not a strong definition (T)"
  exit 1
fi
echo "ok   verifyRollbackLater overridden: rollback confirmation is the firmware's"
