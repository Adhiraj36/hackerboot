# hackerboot - install-time checks (sourced once by the KernelSU installer).
#
# This script runs only while installing the module. It never runs at boot.
# The module itself contains no boot scripts and no services: just one file,
# system/bin/bootanimation, which KernelSU mounts over the stock one.

ui_print "- hackerboot: checking this phone"

[ "$ARCH" = "arm64" ] || abort "! arm64 only (this phone reports: $ARCH). Nothing installed."
[ "$API" = "33" ] || abort "! Built for Android 13 (API 33); this phone is API $API. Nothing installed."
[ -f /system/bin/bootanimation ] || abort "! /system/bin/bootanimation not found. Nothing installed."

BIN="$MODPATH/system/bin/bootanimation"
[ -f "$BIN" ] || abort "! Module file missing from the zip. Nothing installed."

# The SELinux rule that lets init start the program from KernelSU's (nosuid)
# module storage. KernelSU silently skips rules it cannot parse at boot, so
# check it strictly now.
RULE="$MODPATH/sepolicy.rule"
grep -q '^allow init bootanim process2 nosuid_transition$' "$RULE" 2>/dev/null \
  || abort "! sepolicy.rule missing or altered. Nothing installed."
KSUD=/data/adb/ksud
[ -x "$KSUD" ] || KSUD="$(command -v ksud)"
if [ -n "$KSUD" ] && [ -x "$KSUD" ]; then
  "$KSUD" sepolicy check "$RULE" >/dev/null 2>&1 || abort "! KernelSU rejected sepolicy.rule. Nothing installed."
  ui_print "- sepolicy.rule accepted by KernelSU"
else
  ui_print "- note: ksud not found, skipped the rule syntax check"
fi

# init only starts the boot animation from a file labelled bootanim_exec.
set_perm "$BIN" 0 2000 0755 u:object_r:bootanim_exec:s0 || abort "! Could not set permissions / SELinux label."
/system/bin/ls -Z "$BIN" | grep -q 'u:object_r:bootanim_exec:s0' \
  || abort "! SELinux label did not stick ($(/system/bin/ls -Z "$BIN")). Nothing installed."
ui_print "- label: u:object_r:bootanim_exec:s0, mode 0755"

# Prove the program loads on THIS phone and that libgui/libutils/libbinder are
# byte-for-byte the files it was built against. Draws nothing; reads 3 files.
OUT="$("$BIN" --check 2>&1)"
RC=$?
echo "$OUT" | while IFS= read -r line; do ui_print "  $line"; done
[ $RC -eq 0 ] || abort "! Library check failed (code $RC). This build does not match your ROM. Nothing installed."

ui_print "- All checks passed."
ui_print "- Reboot to see the new boot animation."
ui_print "- Undo: KernelSU / Magisk -> Modules -> turn hackerboot off (or uninstall) -> reboot."
