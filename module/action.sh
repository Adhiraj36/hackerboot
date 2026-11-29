#!/system/bin/sh
# hackerboot - the "Action" button in KernelSU Next.
# Plays the animation once over the current screen (~12 s), then returns.
# It changes nothing on the phone. Works after the module is active (after a reboot).
MODDIR=${0%/*}
echo "hackerboot: playing preview (about 12 seconds)..."
"$MODDIR/system/bin/bootanimation" --test --ready-at=6
echo "hackerboot: done (exit code $?)"
