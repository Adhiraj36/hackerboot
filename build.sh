#!/bin/bash
# Builds everything on macOS or Linux:
#   out/bin/preview                  desktop preview tool (same engine)
#   out/android/bootanimation        the Android program (arm64, Android 13)
#   out/hackerboot-<version>.zip     the KernelSU / Magisk module
# Needs: a C++ compiler + zlib, python3, zip, the Android NDK (set ANDROID_NDK_HOME;
# macOS: brew install --cask android-ndk), and device_libs/ (run tools/pull_libs.sh).
set -euo pipefail
cd "$(dirname "$0")"

VERSION=v1.1
case "$(uname -s)" in
  Darwin) HOST_TAG=darwin-x86_64; DEFAULT_NDK=/opt/homebrew/share/android-ndk ;;  # universal binaries
  Linux)  HOST_TAG=linux-x86_64;  DEFAULT_NDK="$HOME/Android/Sdk/ndk-bundle" ;;
  *) echo "unsupported host OS"; exit 1 ;;
esac
NDK="${ANDROID_NDK_HOME:-$DEFAULT_NDK}"
TC="$NDK/toolchains/llvm/prebuilt/$HOST_TAG/bin"
HOST_CXX="${CXX:-c++}"
sha256() { if command -v shasum >/dev/null; then shasum -a 256 "$@"; else sha256sum "$@"; fi; }
API=33
CXXFLAGS_COMMON=(-std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-implicit-fallthrough
                 -fno-exceptions -fno-rtti)
ENGINE=(src/engine/font_raster.cpp src/engine/terminal.cpp src/engine/textgen.cpp
        src/engine/hand.cpp src/engine/show.cpp)

say() { printf '\n== %s\n' "$*"; }

say "1/5 font"
python3 -I tools/gen_font.py third_party/spleen/spleen-12x24.bdf src/engine/font_data.inc

say "2/5 desktop preview"
mkdir -p out/bin
"$HOST_CXX" "${CXXFLAGS_COMMON[@]}" "${ENGINE[@]}" src/preview/preview.cpp -lz -o out/bin/preview
echo "built out/bin/preview"

say "3/5 Android program"
for l in libgui.so libutils.so libbinder.so; do
  [ -f "device_libs/$l" ] || { echo "device_libs/$l missing - run tools/pull_libs.sh with the phone connected"; exit 1; }
done
[ -x "$TC/clang++" ] || { echo "Android NDK not found at $NDK"; exit 1; }
mkdir -p out/gen out/linklibs out/android
python3 -I tools/gen_guard.py device_libs out/gen/lib_guard.inc
cp device_libs/libgui.so device_libs/libutils.so device_libs/libbinder.so out/linklibs/
# -nostdlib++: no C++ runtime is linked (the code uses none).
# Linking against the phone's own libgui/libutils/libbinder makes the linker
# verify that every private symbol we call exists on this exact ROM.
"$TC/clang++" --target=aarch64-linux-android$API "${CXXFLAGS_COMMON[@]}" -Wno-deprecated-declarations \
  -fPIE -pie -fno-threadsafe-statics -nostdlib++ -Iout/gen \
  "${ENGINE[@]}" src/android/gl_renderer.cpp src/android/main.cpp \
  -Lout/linklibs -lgui -lutils -lbinder -lEGL -lGLESv2 -llog -lm \
  -Wl,--no-undefined -Wl,--allow-shlib-undefined -Wl,-z,relro -Wl,-z,now -Wl,--build-id=sha1 \
  -o out/android/bootanimation.unstripped
"$TC/llvm-strip" --strip-unneeded -o out/android/bootanimation out/android/bootanimation.unstripped
echo "built out/android/bootanimation ($(wc -c < out/android/bootanimation | tr -d ' ') bytes)"

say "4/5 verify the Android program"
HDR=$("$TC/llvm-readelf" -h out/android/bootanimation)
case "$HDR" in *AArch64*) echo "arch: AArch64 (arm64)";; *) echo "not an arm64 binary"; exit 1;; esac
NEEDED=$("$TC/llvm-readelf" -d out/android/bootanimation | awk '/NEEDED/ {gsub(/[\[\]]/,"",$5); print $5}' | sort | tr '\n' ' ')
echo "needs: $NEEDED"
case " $NEEDED " in *libc++*) echo "unexpected C++ runtime dependency"; exit 1;; esac
# Every private symbol must be exported by the phone's libraries. The linker
# already checked this (--no-undefined); this is an independent second check.
# (Symbol version suffixes such as @LIBBINDER are stripped before comparing.)
"$TC/llvm-nm" -D --defined-only device_libs/libgui.so device_libs/libutils.so device_libs/libbinder.so \
  | awk 'NF==3 {sub(/@.*/, "", $3); print $3}' | sort -u > out/gen/phone_exports.txt
"$TC/llvm-nm" -D --undefined-only out/android/bootanimation \
  | awk '{sub(/@.*/, "", $2); print $2}' | grep '^_ZN7android' | sort -u > out/gen/needed_private.txt
MISSING_LIST=$(comm -23 out/gen/needed_private.txt out/gen/phone_exports.txt)
if [ -n "$MISSING_LIST" ]; then echo "MISSING on phone:"; echo "$MISSING_LIST"; exit 1; fi
echo "all $(wc -l < out/gen/needed_private.txt | tr -d ' ') private symbols are exported by the phone's libraries"

say "5/5 module zip (KernelSU / Magisk)"
rm -rf out/module "out/hackerboot-$VERSION.zip"
mkdir -p out/module/system/bin
cp module/customize.sh module/action.sh module/sepolicy.rule out/module/
cp -R module/META-INF out/module/
BUILT_FOR=$(head -1 device_libs/rom_version.txt 2>/dev/null | tr -d '\r' || true)
[ -n "$BUILT_FOR" ] || BUILT_FOR="unknown ROM"
sed "s|@BUILT_FOR@|$BUILT_FOR|" module/module.prop > out/module/module.prop
grep -q '@BUILT_FOR@' out/module/module.prop && { echo "module.prop placeholder not filled"; exit 1; }
echo "module.prop: built for $BUILT_FOR"
cp out/android/bootanimation out/module/system/bin/bootanimation
chmod 0755 out/module/system/bin/bootanimation out/module/action.sh out/module/META-INF/com/google/android/update-binary
chmod 0644 out/module/module.prop out/module/customize.sh out/module/sepolicy.rule out/module/META-INF/com/google/android/updater-script
# Root managers run these scripts with busybox: make sure they use LF line endings
if grep -l $'\r' out/module/*.sh out/module/module.prop out/module/sepolicy.rule out/module/META-INF/com/google/android/*; then
  echo "CRLF line endings found"; exit 1
fi
for s in out/module/customize.sh out/module/action.sh out/module/META-INF/com/google/android/update-binary; do
  sh -n "$s" || { echo "syntax error in $s"; exit 1; }
done
# exactly one policy statement, the expected one (KernelSU skips '#' lines)
RULES=$(grep -v '^#' out/module/sepolicy.rule | grep -v '^[[:space:]]*$')
[ "$RULES" = "allow init bootanim process2 nosuid_transition" ] || { echo "unexpected sepolicy.rule content"; exit 1; }
echo "sepolicy.rule: $RULES"
(cd out/module && zip -q -X -r "../hackerboot-$VERSION.zip" META-INF module.prop customize.sh action.sh sepolicy.rule system)
unzip -l "out/hackerboot-$VERSION.zip"
sha256 "out/hackerboot-$VERSION.zip"
echo "program: $(sha256 out/android/bootanimation | cut -c1-64)"
