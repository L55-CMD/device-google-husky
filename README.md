# Ubuntu Touch for Google Pixel 8 Pro (husky)

An Ubuntu Touch port for the Google Pixel 8 Pro (Tensor G3, zuma), based on
Halium 16 / Android 16 with an Ubuntu 24.04 rootfs.

**[→ Install it](install/INSTALL.txt)** ·
[Latest release](https://github.com/L55-CMD/ubuntu-touch-pixel-8-pro/releases/tag/v1.0) ·
[Issues](https://github.com/L55-CMD/ubuntu-touch-pixel-8-pro/issues)

> [!WARNING]
> This is a community port by enthusiasts, not an official UBports release.
> Installing it **erases your Android installation** (optionally including
> userdata) and requires an **unlocked bootloader**, which permanently
> weakens device security and may affect warranty/payment-app attestation.
> Do not install on your daily driver unless you accept that.

## Quick install

1. Install the **Android 16 base** first — LineageOS 23.2 for husky (or stock
   Android 16 with matching firmware/vendor). The port relies on that vendor
   base.
2. Download **`husky-flash-kit-v1.0.zip`** from the
   [v1.0 release](https://github.com/L55-CMD/ubuntu-touch-pixel-8-pro/releases/tag/v1.0),
   extract it.
3. Boot the phone into Android, connect USB, then run:
   - **Windows**: double-click `flash-all.bat`
   - **Linux/macOS**: `bash flash-all.sh`
4. Answer the `Erase userdata?` prompt (**YES** = fresh install).

The installer downloads ~6.5 GB (resumable), verifies checksums, flashes all
five boot images plus `super`, pushes the Android container image from
recovery, and reboots into Ubuntu Touch. First boot takes 2–5 minutes.

Full details, manual flashing steps, and updating instructions:
[`install/INSTALL.txt`](install/INSTALL.txt).

## What works

Verified on the current release (v1.0, kernel r8 baseline `known-good-r8-20261120`):

| Area | Status |
|---|---|
| Boot to Lomiri, touch, edge gestures | ✅ Working |
| Wi-Fi (incl. suspend/resume with a validated workaround) | ✅ Working |
| Mobile data, SMS, MMS, calls with **bidirectional audio** | ✅ Working |
| Bluetooth (A2DP, auto-reconnect) | ✅ Working |
| Camera (photo/video, front/back, flash, torch) | ✅ Working |
| GPS / location (pipeline complete) | ✅ Working |
| NFC (tag detect/classify) | ✅ Working |
| Haptics / vibration | ✅ Working |
| Auto-brightness (TMD3719 ALS → sensorfwd → repowerd) | ✅ Working |
| Audio playback + microphone (media and calls) | ✅ Working |
| Hotspot, airplane mode | ✅ Working |
| Suspend/resume with quiesce + auto-heal hooks, clean shutdown | ✅ Working |
| Offline charging screen | ✅ Working |
| **VoLTE** | ❌ Not working (IMS stack gap) |
| **Fingerprint unlock** | ❌ Android HAL works; Ubuntu Touch needs an AIDL V3 biometryd client |
| **Miracast / wireless display** | ❌ Connect stalls at receiver side; fixes pending upstream ([aethercast MR !48](https://gitlab.com/ubports/development/core/aethercast/-/merge_requests/48)) |
| Wireless charging, USB-C DisplayPort | ❔ Untested (hardware needed) |
| SIM PIN unlock, dual-SIM | ❔ Untested |

## Known issues

- **First boot after flashing can rarely show a black screen** (defect #17):
  the system is up behind it — force a restart (`Power + Volume Up`, or
  `adb reboot` from recovery-adjacent states) and it boots normally from
  then on.
- Occasional spontaneous reboots under investigation (defect #8 — no
  reproduction in recent testing).
- Wi-Fi resume after suspend relies on a quiesce/auto-heal workaround
  (defect #12 — the underlying firmware issue is not root-caused).

Report bugs in [Issues](../../issues) and include the release tag
(`MANIFEST.txt` in the download records the exact revisions).

## Downloads

Every push to `main` publishes two rolling builds (five boot images, split
`super.img`, Android container image, checksums, manifest):

- **`latest-main-normal`** — recommended. No rescue SSH, no debug tooling.
- **`latest-main-debug`** — for bring-up: temporary RNDIS rescue access
  (key-only SSH), tracing. Do not use as a daily driver.

Pinned releases: see the [releases page](../../releases).

## Manual flashing

From a release download (assets verified with `sha256sum -c SHA256SUMS`):

```bash
cat super.img.part-* > super.img
unzip boot-images.zip -d boot-images

fastboot flash boot boot-images/boot.img
fastboot flash dtbo boot-images/dtbo.img
fastboot flash init_boot boot-images/init_boot.img
fastboot flash vendor_boot boot-images/vendor_boot.img
fastboot flash vendor_kernel_boot boot-images/vendor_kernel_boot.img
fastboot flash super super.img
fastboot erase userdata        # fresh installs only
fastboot reboot

# Fresh installs only: push the Android container image from recovery
fastboot reboot recovery       # then, once adb is up:
adb push android-rootfs.img /userdata/
adb reboot
```

**Never flash a partial image set.** `vendor_kernel_boot` carries the full
kernel module tree the initrd loads; mixing images from different builds
breaks boot (see `BRINGUP.md`).

## Building from source

CI (GitHub Actions, `.github/workflows/build-final.yml`) builds both
variants on every push. The kernel is built separately by
[L55-CMD/lineage-kernel-manifest-husky](https://github.com/L55-CMD/lineage-kernel-manifest-husky)
using [L55-CMD/kernel-patches-husky](https://github.com/L55-CMD/kernel-patches-husky);
the device workflow resolves the kernel release matching the branch name.
Local preflight:

```bash
./scripts/validate-overlay.sh
bash -n scripts/*.sh build.sh
tests/run-tests.sh
```

## Repository layout

- `deviceinfo`, `bootconfig` — device definition for the Halium build tools
- `overlay/`, `overlay-debug/` — Ubuntu Touch rootfs overlays (normal/debug)
- `ramdisk-overlay/`, `ramdisk-recovery-overlay/`, `vendor-ramdisk-overlay/` — initrd/vendor ramdisk overlays
- `gnss-bridge/` — AIDL GNSS → gpsd bridge
- `install/` — end-user installer scripts and guide
- `scripts/`, `tests/` — CI helpers and preflight tests
- `BRINGUP.md` — build/release/flashing pipeline reference
- `BRINGUP-LOG.md` — the full bring-up history (experiment log, defect tracker)
- `docs/` — session handovers

## Credits

- [UBports](https://ubports.com) and the Halium project
- [LineageOS](https://lineageos.org) husky trees (vendor/userspace reference)
- Pixel 9a/tegu bring-up this port was derived from
- Kernel: AOSP android14-6.1 GKI + Halium patches
