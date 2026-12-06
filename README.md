# Ubuntu Touch for Google Pixel 8 Pro (husky)

This repository contains an in-progress Ubuntu Touch port for the Pixel 8 Pro (Tensor G3, zuma), derived from the Pixel 9a/tegu bring-up. The port uses a Halium 16/Android 16 base with an Ubuntu 24.04-based Ubuntu Touch rootfs.

## Current verified state

| Area | Status |
|---|---|
| Boot to Lomiri | Working |
| Boot/reboot stability | Working (many deliberate reboots and session restarts during bring-up) |
| Touch | Working, including edge gestures and app drawer |
| Terminal app / Morph browser | Working (used for on-device setup and downloads) |
| Android container | Working |
| Graphics/composer | Mali and composer3 initialize; panel handover works; `--enable-num-framebuffers-quirk=true` required for tear-free interaction |
| Mobile data | Working |
| System clock/NTP | Working |
| Wi-Fi | Working; suspend/resume data-plane failure (defect #12, bcmdhd4398) covered by validated pre-suspend quiesce + post-resume auto-heal hooks (2026-11-23/24); root cause remains firmware-side |
| GPS/location | **Pipeline complete, fix test pending** (defect #13, 2026-12-05): AIDL IGnss→gpsd bridge (`gnss-bridge/`) + gpsd + `gpsd::Provider` self-start across reboots; NMEA flowing, indoor no-fix as expected; needs outdoor fix test + image build |
| SSH access | Working on debug images via bring-up key (RNDIS `10.15.19.82`, also Wi-Fi); normal images are key-only and must not expose rescue mode |
| Calls | **Working** — bidirectional call audio user-verified 2026-12-05 (defect #2 closed) |
| SMS | **Working** (user-verified 2026-11-22); first-boot history-DB failure closed as CLOSED-WORKAROUND via the self-healing db-guard drop-in (defect #9, 2026-12-05) |
| MMS | **Working** — receive/display (2026-11-20) and send (2026-11-22) user-verified |
| Carrier/signal reporting | Working (operator name, MCC/MNC, CellId, LTE registration all report via ofono) |
| VoLTE | **Not working** (IMS unregistered, `IpMultimediaSystem.Register` fails; likely needs Google IMS/GMS or vendor IMS stack — research item) |
| SIM PIN unlock | Untested (SIM has no PIN set) |
| Dual-SIM | Untested (single SIM present; slot2 correctly reports absent) |
| Airplane mode | **Working** (defect #10 fixed 2026-11-25: urfkill rfkill-wait drop-in; indicator flight-mode toggle user-verified) |
| Mobile hotspot | **Working** (2026-11-25: indicator hotspot API brings up wlan1 AP in ~5 s); residual upstream bug: Wi-Fi does not auto-reconnect after hotspot-off (lomiri-indicator-network, not husky-specific) |
| Bluetooth | **Working** (A2DP pair/trust/playback/auto-reconnect user-verified; BT-on suspend host-wake fixed via bcmbtlinux quiesce hook 2026-11-24); BT call audio untested |
| NFC | **Working** (defect #11 closed 2026-12-05): modern nfcd 1.2.8 + libnci* 1.2.x + AIDL binder plugin in overlay; adapter binds the AIDL HAL, polls, and repeatedly detected/classified Type 4A (bank-card class) tags |
| Audio playback/microphone | Working (media playback, call audio bidirectional 2026-12-05) |
| Camera app | **Working** — front/back, photo, video, flash, torch user-verified (2026-11-22); permissions fixed (user-verified 2026-12-05, defect #3 closed) |
| UI clock widget | Working (defect #4 closed 2026-11-22, no longer reproduces) |
| Sensors / vibration | Proximity-in-call works; **auto-brightness WORKING** (2026-12-05: config-husky.xml lux curve shipped; TMD3719 ALS → sensorfwd AIDL backend → repowerd SensorfwLightSensor validated live); **haptics WORKING** (user-verified 2026-12-06: cs40l26 vendor vibrator HAL → FF input device → qtfeedback plugins) |
| Camera/video acceleration | Working on integrated baseline (defect #6 closed 2026-11-20; MFC bound via samsung_iommu_v9 + pKVM ramdisk segment) |
| Suspend/resume / shutdown | Working with quiesce/auto-heal hooks (overnight idle-suspend user-verified 2026-11-22); clean poweroff passes; PM_AUTOSLEEP parked by decision; intermittent cold-boot Lomiri crash-loop remains open (defect #8, 0/6 reproduction) |
| Offline charging | Working (charging screen when powered off, user-verified 2026-11-22) |
| Fingerprint | **Android side WORKING** (2026-12-06: Goodix AIDL V3 HAL from the biometrics APEX now starts — root cause was unset `ro.fstype.data` in the container blocking trusty storage init; fix in device-hacks; enrolled prints survive in trusty_persist). **UT side blocked**: biometryd SEGVs (missing `libbiometry_fp_api.so`) and only speaks HIDL-2.1-era API — needs an AIDL V3 client; no Lomiri fingerprint-unlock support upstream |
| Wireless charging | Untested (no Qi charger available) |
| USB-C DisplayPort | Untested (usbdp_gbinder service ships and runs; needs display hardware) |

The bottom-region scanout artifact is **GONE on the current integrated baseline** (2026-11-19/20, user-verified; mechanism UNKNOWN). The Lomiri flag matrix / force60 / wqhd investigation queue is MOOT — do not rerun unless the artifact regresses.

## Release layout

CI publishes two rolling variants for every branch:

- `latest-<branch>-normal` — no bring-up instrumentation or forced rescue mode
- `latest-<branch>-debug` — labelled debug image with temporary RNDIS rescue access and tracing

Both variants include boot images, split `super.img`, Android rootfs, `SHA256SUMS`, and a `MANIFEST.txt` recording the coordinated device/kernel revisions and pinned dependency versions. See `BRINGUP.md` for flashing and verification.

## First shell on a fresh debug flash

Debug images force usb-moded rescue mode, whose sshd on port 8022 accepts publickey only, and `/userdata` may not carry an `authorized_keys` for the bring-up key. On a fresh flash, open the Terminal app on the device and paste (one line):

```
sudo sh -c 'mkdir -p /home/phablet/.ssh && echo "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIAnvrzASLnD1GionxTigb/9oRZU92SCLEKuElJlwsabs husky-bringup" > /home/phablet/.ssh/authorized_keys && chown -R 32011:32011 /home/phablet/.ssh && chmod 700 /home/phablet/.ssh && chmod 600 /home/phablet/.ssh/authorized_keys && echo KEY-INSTALLED'
```

Expected output: `KEY-INSTALLED`. Afterwards SSH works from the bring-up host on `10.15.19.82:8022` with the `husky-rndis-key` private key (no password). The `chown 32011:32011` matters: the `phablet` user is UID/GID 32011, and sshd ignores `authorized_keys` with wrong ownership.

## Known-good baseline

The r8 kernel baseline is coordinated across:

- `lineage-kernel-manifest-husky` at `c71fde597bcf06374d26972c70f19c5e7f719d63`
- `kernel-patches-husky` at `6d9a42798c9577508ee7dd227bb8976d05cac48e`

Tag `known-good-r8-20261110` preserves the tested device/kernel combination. A newer r12 kernel is not the baseline until its separate freeze is bisected.

## Important fixes in this tree

- `kvm-arm.mode=protected` restores stock S2MPU behavior.
- A DWC3 probe-defer fix allows OTG initialization instead of leaving the UDC unattached.
- Lomiri waits for Android composer3 registration.
- Container mount, APEX, AppArmor, `libgbinder`, `vndservicemanager`, and executable-mode packaging issues are fixed.
- Debug framebuffer random-write tests are manual-only and absent from normal images.

## Security defaults

Normal images do not force USB rescue/developer mode or automatically enable SSH. SSH is key-only. Debug images are intended for isolated bring-up and must not be promoted as production defaults.

## Documentation

- `BRINGUP.md` — current build, release, checksum, and flashing workflow
- `BRINGUP-LOG.md` — authoritative current state and ordered test queue
- `BRINGUP-LOG-ARCHIVE.md` — summarized superseded diagnoses
- `docs/HANDOVER.md` — session handover: status snapshot, device access playbook, active investigations, roadmap progress
- `RESUME-NOTES.md` — current resume entry point
- `dependencies.lock` — pinned third-party inputs and checksums
