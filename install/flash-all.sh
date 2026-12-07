#!/usr/bin/env bash
# Ubuntu Touch for Pixel 8 Pro (husky) — one-shot installer (Linux/macOS)
# Downloads the v1.0 release assets, verifies checksums, flashes everything,
# then pushes the Android container image from recovery.
#
# Prerequisites:
#   - Pixel 8 Pro with unlocked bootloader, booted into the Android 16 base
#     (LineageOS 23 or stock), USB cable connected
#   - fastboot + adb installed and in PATH (Android platform-tools)
#   - ~7 GB free disk space
#
# Usage:  bash flash-all.sh            (interactive)
#         SKIP_DOWNLOAD=1 bash flash-all.sh   (assets already in this folder)

set -euo pipefail
cd "$(dirname "$0")"

RELEASE_BASE="${RELEASE_BASE:-https://github.com/L55-CMD/ubuntu-touch-pixel-8-pro/releases/download/v1.0}"
ASSETS=(boot-images.zip super.img.part-aa super.img.part-ab super.img.part-ac android-rootfs.img SHA256SUMS MANIFEST.txt)

command -v fastboot >/dev/null || { echo "ERROR: fastboot not found in PATH. Install Android platform-tools."; exit 1; }
command -v adb >/dev/null || { echo "ERROR: adb not found in PATH. Install Android platform-tools."; exit 1; }

echo "=== Ubuntu Touch v1.0 for Pixel 8 Pro — installer ==="
echo ""

if [ "${SKIP_DOWNLOAD:-0}" != "1" ]; then
  echo "[1/6] Downloading release assets..."
  for f in "${ASSETS[@]}"; do
    if [ -f "$f" ]; then echo "  have $f"; continue; fi
    echo "  fetching $f ..."
    curl -fSL -C - --retry 3 -o "$f" "$RELEASE_BASE/$f"
  done
else
  echo "[1/6] Skipping download (SKIP_DOWNLOAD=1)"
fi

echo "[2/6] Verifying checksums..."
sha256sum -c SHA256SUMS

echo "[3/6] Assembling super.img..."
cat super.img.part-aa super.img.part-ab super.img.part-ac > super.img
ls -lh super.img

echo "[4/6] Rebooting the phone into fastboot..."
adb reboot bootloader || { echo "Could not reach device over adb."; echo "Power+Volume Down to enter fastboot manually, then re-run with SKIP_DOWNLOAD=1"; exit 1; }
for i in $(seq 1 30); do fastboot devices | grep -q . && break; sleep 2; done
fastboot devices | grep -q . || { echo "ERROR: device not visible in fastboot."; exit 1; }

read -r -p "Erase userdata? Fresh installs: YES. Updating an existing UT install: NO. [y/N] " ERASE
[ "${ERASE:-N}" = "y" ] && FASTBOOT_ERASE=1 || FASTBOOT_ERASE=0

echo "[5/6] Flashing boot images + super (this takes a few minutes)..."
unzip -o -q boot-images.zip -d boot-images
fastboot flash boot boot-images/boot.img
fastboot flash dtbo boot-images/dtbo.img
fastboot flash init_boot boot-images/init_boot.img
fastboot flash vendor_boot boot-images/vendor_boot.img
fastboot flash vendor_kernel_boot boot-images/vendor_kernel_boot.img
fastboot flash super super.img
[ "$FASTBOOT_ERASE" = "1" ] && fastboot erase userdata

echo "[6/6] Pushing the Android container image (recovery)..."
fastboot reboot recovery
echo "  Waiting for recovery + adb (up to 120 s)..."
adb wait-for-recovery
sleep 8   # let recovery settle and enable adb
adb push android-rootfs.img /userdata/
adb reboot

echo ""
echo "=== Done. The phone will boot into Ubuntu Touch. ==="
echo "First boot takes 2-5 minutes. If the screen stays black for longer,"
echo "see 'Known issues' in the README (defect #17 workaround)."
