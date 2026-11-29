#!/bin/bash
# Copies YOUR phone's graphics libraries to device_libs/ (READ-ONLY: adb pull
# only reads from the phone). The build links against these exact files and
# bakes their hashes into the boot animation, so the result only runs on the
# ROM build they came from.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p device_libs
adb get-state >/dev/null 2>&1 || { echo "No phone found by adb. Connect it with USB debugging on."; exit 1; }
SDK=$(adb shell getprop ro.build.version.sdk | tr -d '\r')
ABI=$(adb shell getprop ro.product.cpu.abi | tr -d '\r')
[ "$SDK" = "33" ] || echo "WARNING: this phone is API $SDK; hackerboot currently supports Android 13 (API 33) only. The build will refuse to link if the private APIs differ."
[ "$ABI" = "arm64-v8a" ] || { echo "This phone is $ABI; only arm64-v8a is supported."; exit 1; }
for l in libgui.so libutils.so libbinder.so; do
  adb pull "/system/lib64/$l" "device_libs/$l" >/dev/null
  echo "pulled /system/lib64/$l ($(wc -c < "device_libs/$l" | tr -d ' ') bytes)"
done
BUILT_FOR=$(adb shell getprop ro.crdroid.build.version | tr -d '\r')
if [ -z "$BUILT_FOR" ]; then
  BUILT_FOR="$(adb shell getprop ro.product.device | tr -d '\r') $(adb shell getprop ro.build.display.id | tr -d '\r') ($(adb shell getprop ro.build.version.incremental | tr -d '\r'))"
fi
echo "$BUILT_FOR" > device_libs/rom_version.txt
echo "building for: $BUILT_FOR"
