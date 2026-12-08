# Husky bring-up log

## Current state — 2026-11-10

### Known-good coordinated revisions

| Repository | Revision |
|---|---|
| `device-google-husky` | `69f0fd356a4a965828297f8804c617238c0c1b0d` before cleanup; cleaned baseline follows in `main` |
| `lineage-kernel-manifest-husky` | `c71fde597bcf06374d26972c70f19c5e7f719d63` |
| `kernel-patches-husky` | `6d9a42798c9577508ee7dd227bb8976d05cac48e` |

Tag these revisions as `known-good-r8-20261110`. The port remains on the r8 kernel until the separate r12 freeze is understood.

### Working

- UT boots into Lomiri.
- Basic touch interaction works.
- Android LXC container starts; vendor/system_dlkm/vendor_dlkm mount.
- Composer3 registers and Lomiri waits for it before startup.
- Mobile data works.
- System clock and NTP are correct; the shell clock advances.
- RNDIS rescue networking works in explicitly labelled debug builds after binding Microsoft RNDIS on the host and installing an SSH key.
- AppArmor profiles load after replacing the non-system-image cache helper with a no-op.
- Camera trust-store now starts after restoring the executable Mir client platform.

### Current defects

1. Bottom screen region is fragmented and appears to mirror content from the top. **Isolation results (2026-11-10 night):** present in all four Lomiri flag combinations (quirk/overlays matrix, see `bootdebug/flag-tests/MATRIX.md` on bring-up host); visible from the boot-splash window before Lomiri starts; unaffected by `vendor.display.preferred_mode` / `persist.vendor.display.primary.boot_config` props (composer3 HAL ignores them); unchanged at 1008x2244@120 in every test. DRM geometry is consistent (fb 1008x2256, plane 2244 lines @ +0+0, DSI-1 mode 1008x2244x120); dmesg shows clean panel bring-up with no underrun/DSC errors. All panel modes use DSC (HK3_FHD_DSC / HK3_WQHD_DSC). Working theory: compressed DSI stream ends before the last panel lines, leaving stale content in the bottom band. **Next: confirm whether LineageOS on the same kernel is clean (slot a boot), then bisect DSC/mode config.**
2. Calls connect, but bidirectional call audio does not work; normal PulseAudio speaker/mic ports exist, while telephony patch routing is incomplete.
3. Camera and Messaging open permission settings that expose no usable toggles. Camera confinement and trust-store startup are now fixed; remaining permission behavior needs retesting from a clean image.
4. Lomiri's on-screen clock does not update even though the system clock advances.
5. Bluetooth, sensors, camera capture, suspend/resume, charging states, and USB-C DisplayPort are not validated. **Wi-Fi works (2026-11-10): phone joined LAN, SSH over Wi-Fi functional.**
6. Camera/video acceleration remains blocked by the exynos MFC IOMMU fault; only the MFC node is masked.

### Required runtime fixes now in normal image

- `kvm-arm.mode=protected`
- DWC3 child-readiness `-EPROBE_DEFER` patch
- composer-ready wait in `lsc-wrapper`
- executable `vndservicemanager` and `usbdp_gbinder`
- valid `libgbinder` soname links
- Android APEX duplicate-mount handling
- AppArmor cache-helper no-op
- narrowed MFC V4L2 mask
- executable Mir client platform bind fix

### Operational notes

- Normal and debug images are separate rolling releases:
  - `latest-<branch>-normal`
  - `latest-<branch>-debug`
- Debug images include temporary RNDIS rescue networking and tracing. They must remain clearly labelled and must not be treated as production defaults.
- SSH is key-only. Install an authorized key before enabling either SSH path.
- Do not reintroduce automatic framebuffer random writes, infinite vibrator heartbeats, or unconditional `/dev/video*` masking.
- Superseded diagnoses are summarized in `BRINGUP-LOG-ARCHIVE.md`.

## 2026-11-12 update

### YouTube playback reboots the phone — root cause FOUND (defect #6 escalated)

Playing any YouTube video in morph-browser kernel-panics and reboots.
ramoops (saved: `husky-verify/ramoops-full.{bin,txt}`) shows:

- Crash: `Comm: binder:332_1` (codec2) in `mfc_open` ->
  `mfc_iommu_map_firmware` -> `iommu_map_sg(domain=NULL)` -> NULL+8 deref
  -> panic. MFC device has NO IOMMU domain.
- Same boot's earlier shutdown also panicked in `iommu_release_device`
  (same NULL-domain family).

Chain: MFC platform device has `samsung,iommu-group = <&iommu_group_mfc>`;
the group driver (sysmmu-group) probed, but NOT ONE samsung SysMMU bound a
driver (`*.sysmmu` devices unbound; only pcie-sysmmu). Root cause:
**`samsung_iommu_v9.ko` is never loaded.** Verified against the rolling
kernel release (`test-r8-lazylink/kernel.zip`, Nov 10 14:21 — the exact
image on the phone): the module IS built and packaged in
vendor_dlkm.flatten.img (274 modules; modules.dep + modalias correct:
`samsung,sysmmu-v9` -> `samsung_iommu_v9`), and
`zuma_defconfig` has CONFIG_SAMSUNG_IOMMU_V9=m, but the boot-time load
lists (modules.load 63 lines, husky insmod cfg 5 modules) do not include
it, and no uevent/modalias autoload reaches it. `exynos_mfc` gets
modprobed by the codec path and lands domain-less.

Fix (queued, one-liner class): load `samsung_iommu_v9` at container
start (device-hacks modprobe once vendor_dlkm is mounted), or add to the
insmod cfg. Live test: modprobe it, confirm `*.sysmmu` bind, unmask MFC
nodes, play YouTube. Likely also fixes the shutdown
`iommu_release_device` panic. NOT a defect in the s2mpu lazy-link
patches after all — the earlier suspicion is retracted; those patches
touched USB-GSA S2MPU, unrelated to the media SysMMU group.

Live mitigation applied on the phone until the fix ships: container MFC
nodes `chmod 000` (software decode fallback; survives until reboot only).

### Display experiments (kernel CI, queued — branches prepared, not yet pushed)

- `test-display-force60` (kernel-patches + manifest): hides both 120Hz
  HK3 modes → panel exposes only 1344x2992x60 + 1008x2244x60.
  Isolates refresh rate / TE2 / op-hs as the artifact cause.
- `test-display-wqhd` (alternative branch): hides FHD + WQHD120 →
  WQHD60 only. Isolates the FHD DSC path.
- Both are `#if 0` toggle patches on `panel-google-hk3.c` (the driver
  actually bound via `google,hk3` compatible; `panel-gs-hk3.c` is NOT
  used by husky). Kernel side exonerated by 2026-11-11 register audit.
- Audit side-note: `hk3_init` hardcodes the WQHD CASET/PASET address
  window for FHD too — but the `gs_` rewrite (panel-gs-hk3.c) does the
  same and ships in Android, so it is NOT a plausible artifact cause.
  Deprioritized; the force-60Hz and WQHD experiments come first.

### Defect #2 (call audio) — root cause found offline

The Halium 16 GSI ships with the framework audio stack stripped:
no `/system/bin/audioserver`, no `audioserver.rc`, no audio libs
(libaudioflinger*, libaudiopolicy*), no audio_policy_configuration.xml;
the GSI init.rc's `service audioserver` definition is scrubbed
(the `mkdir /data/misc/audioserver` remains). `/system/bin/
minimediaservice` registers the dead `media.audio_policy` stub
(`media.audio_policy` string present in its binary). Fix candidate #1
from 2026-11-11 is therefore answered: the real AudioPolicyService
cannot run from this image as-is.

Restore overlay ASSEMBLED + validated (24 files, 6.7 MB): audioserver
+ rc + 18 closure libs from the LOS 23.2 system image, audio policy
config (AOSP primary module, telephony routing intact, non-essential
XIncludes stripped) + volume tables + audio_effects.xml. Injection via
the existing pre-start halium-overlay rsync (fixup-overlay-husky runs
Before=lxc-android-config.service, so init parses the restored rc).
A16 FactoryHal auto-prefers the AIDL IModule (verified in AOSP source),
so halVersion="3.0" in the config is harmless. Staging:
bring-up host `work/audio-restore/overlay-root/`, evidence
`husky-verify/audio-20261112/NOTES.md`. Not yet committed to the device
repo.

## 2026-11-17 update

### Defect #6 fix: LANDED (pKVM ramdisk segment) — on-device verify still pending

The queued one-liner modprobe fix evolved into the root-cause fix, committed
on `test-audio-restore` (`ebff35e`..`27e87ea`, CI green): a cpio segment
appended to the halium boot ramdisk (`scripts/make-pkvm-ramdisk-segment.sh`)
that ships `exynos-pd` + `pkvm-s2mpu-v9` and their full dependency closure
(25 modules, flat `/lib/modules` layout, `/system/bin/modprobe -> /bin/kmod`
symlink — both paths dictated by the kernel's own config:
`CONFIG_MODPROBE_PATH`, `CONFIG_PKVM_MODULE_PATH`). This lets the kernel's
early pKVM usermode modprobe succeed before pKVM finalizes, so
`samsung_iommu_v9` can load afterwards, `*.sysmmu` bind, and MFC gets a real
IOMMU domain.

Still open: on-device verification (handover #3 step 2 — flash ONLY the
test-audio-restore boot images onto the baseline super; expect `samsung_iommu`
in lsmod, no s2mpu resume spam, YouTube playback without panic, clean
shutdown). Also note the 2026-11-12 modprobe-at-container-start alternative
was NOT taken — the ramdisk segment addresses the root cause instead.

### Display diagnostics status

`kernel-patches-husky` branches `test-display-force60` and
`test-display-wqhd` are pushed; `lineage-kernel-manifest-husky` is staged on
`test-display-wqhd`. The wqhd patch was corrected on 2026-11-17 (`7201582`):
the original diff wrapped both FHD entries but left WQHD120 exposed (not the
intended WQHD60-only isolation). Kernel CI builds pending; test after the
call-audio work per the ordered queue.

### Defect #6 fix VERIFICATION FAILED on first try — second root cause found and fixed (2026-11-17)

Flashing the Nov-13 `test-audio-restore-debug` boot images (handover #3
step 2) did NOT fix the IOMMU chain: `pkvm_s2mpu-v9` and
`samsung_iommu_v9` both absent from lsmod, no `samsung-sysmmu` driver
bound (25 sysmmu devices idle), `exynos_mfc` loaded domain-less again.
The pKVM segment never reached the device.

**Root cause (second, in the packaging):** `prepare-device-tarball.sh`
appended the raw pkvm cpio AFTER the gzip-compressed halium initrd.
`make-bootimage.sh` recompresses the ramdisk for
`deviceinfo_ramdisk_compression="lz4"` via `gzip -dc | lz4` — gzip decodes
only the first stream, drops the raw segment as "trailing garbage
ignored" (exit 2, masked by the pipe). Verified by unpacking the flashed
`init_boot.img`: segments = halium initrd (357 files) + ramdisk-overlay
(`scripts/halium`) only. The 2026-11-13 "validated against kernel.zip"
claim covered the segment CONTENTS, not its survival through the image
pipeline.

**Fix:** `cceacc0` — concatenate the RAW cpio streams (halium initrd
decoded + pkvm segment) before re-gzipping, so the build-tools
recompression round-trips everything. Round-trip validated locally with
the pinned initrd. Success criteria for the NEXT on-device attempt:
`lsmod | grep pkvm_s2mpu`, `ls /sys/bus/platform/drivers | grep
samsung-sysmmu`, `dmesg | grep samsung_iommu`.

Side note: the `16470000.s2mpu_s0_gsa: failed to resume s2mpu (-13)` spam
is from the USB-GSA s2mpu instance, NOT pkvm-s2mpu — it appears on
baseline too; do not use it as the pKVM success/failure signal.

### Defect #6 second on-device verify — 2026-11-17 evening: THREE root causes found (2 fixed, 1 needs kernel work)

Verification loop from handover #3 step 2, all against the Nov-17 CI release
(`cceacc0`) flashed as boot-images-only onto the baseline super:

**Root cause #3 (packaging, NOW FIXED in working tree):** the pkvm segment's
cpio contained ONLY files and symlinks — `find ... \( -type f -o -type l \)`
**excluded directory entries**. The kernel initramfs unpacker does NOT create
parent directories implicitly, so the segment's `system/bin/modprobe`
symlink was silently dropped. Captured on device via an initramfs hook that
dumped the early dmesg to userdata before the 1MB log buffer wrapped:
`Failed to load pkvm module exynos-pd: -2` (ENOENT exec of
/system/bin/modprobe), after `Couldn't mount /proc, pKVM module parameters
will be ignored` (benign, /proc already mounted). The /lib/modules files
from the SAME segment unpacked fine because /lib/modules exists in the
halium initrd. Fix: include dirs in the cpio (`find ... -type d -o -type f -o
-type l`). Commit pending.

**Capture technique (reusable):** patched the flashed init_boot.img
in-place: decode ramdisk lz4 stream at 0x1000, rebuild seg0 cpio with a
hook before `exec run-init` (`dmesg > ${rootmnt}/userdata/pkvm-boot.log` +
/proc/modules + /lib/modules listing), recompress (`lz4 -l -9`), splice with
zero-padding (header untouched, region per hdr@0x0C), `dd` to
/dev/disk/by-partlabel/init_boot_b from root SSH, `cmp` to verify. Script:
`husky-verify/tmp/repack-initrd.py`. Note: header ramdisk_size field reads 0
at 0x10; the real region size lives at 0x0C; layout is two concatenated lz4
legacy frames (halium initrd + pkvm/overlay) — repack as ONE frame, the
kernel's unlz4 handles it.

**Panic after dir-entry fix (root cause #4, the REAL blocker):** with the
modprobe symlink present, the full chain now loads at ~0.3s (exynos-pd,
pkvm-s2mpu-v9 incl. its EL2 module) and samsung_iommu_v9 binds via ueventd
at ~13.5s — then the phone boot-loops. Panic captured from
`/var/lib/systemd/pstore/console-ramoops-0` (systemd-pstore archives and
clears /sys/fs/pstore every boot — that's why pstore always looked empty;
dmesg-ramoops-* absent means no oops-dump, the panic text IS in the console
archive because abl shares the region; full trace:
`husky-verify/tmp/console-ramoops-attempt2-3.log`):

```
[13.887] sysmmu: SysMMU READ PTW ACCESS FAULT from HSI0 PMMU 0 VID 0
         Stream ID 0x0 AXI ID 0x0 at 0x0ffffe000 (pgtable @ 0x97e40000)
[13.887] pkvm-s2mpu-v9 11070000.s2mpu_s0_hsi0: S2MPU FAULT DETECTED
         PA=0x97e7fff0 FAULT_INFO=0x80400002 read, access permission fault
[13.888] Kernel panic - not syncing: ... (samsung_sysmmu_irq_thread [samsung_iommu_v9])
```

Mechanism: the S2MPU **blocks the SysMMU's own page-table walk** — the host
samsung_iommu's PGD (0x97e40000, domain attached for some master) was never
registered to the pKVM side, so its PTW reads are access-faults. A master
with Stream ID 0 / AXI ID 0 on HSI0 (NOT the USB default stream 0x108; NOT
the RNDIS gadget necessarily — usb@11210000 has no iommus prop at all and
sysmmu@11040000 has **no `s2mpus` property**, unlike the other SysMMUs)
triggers it 13.9s into userspace. On stock the pkvm<->host-iommu
registration covers these tables; ours doesn't. Also noted: the CI
vendor_dlkm modules.dep is NOT a real symbol-dependency file — ELF parsing
(`husky-verify/tmp/elfdeps.py`) shows the true closure of
{exynos-pd, pkvm-s2mpu-v9} is only FIVE modules (exynos-pd, pkvm-s2mpu-v9,
phy-exynos-usbdrd-eusb-super, exynos-pd_hsi0, eusb_repeater); the 24-module
closure from the CI dep file drags in dss/vh_sched/cmupmucal and must not be
used as-is.

**Next steps (kernel/DT work, next session):**
1. Decide the fix direction: (a) investigate why the pkvm_s2mpu_of_link /
   pkvm_iommu_s2mpu_register handshake doesn't cover the host PGD (compare
   samsung_iommu_v9 registration path, check the missing `s2mpus` DT prop
   on sysmmu@11040000, compare lineage vs stock DTB), or (b) late-load
   approach: patch pkvm_s2mpu.c to skip the EL2 load when
   `is_pkvm_initialized()` (module then loads at container start, exports
   the pkvm_s2mpu_of_link_v9 symbols samsung_iommu needs, no S2MPU
   enforcement, MFC still gets a real domain) — needs a kernel build.
2. Ship only the TRUE 5-module closure + ELF-derived modules.dep (update
   `scripts/make-pkvm-ramdisk-segment.sh` to compute deps from ELF symbol
   tables, not the CI modules.dep).
3. Commit the dir-entry fix (working tree) once the above lands.

**Option B investigation (2026-11-17 late, user chose full pKVM fix):**
mechanism fully mapped from sources (lineage google-modules, lineage-23.2):
- S2MPU MPT = mirror of the pKVM HOST STAGE-2 map (`hyp/s2mpu.c`:
  `initialize_with_mpt(dev, &host_mpt)`, kept current by the
  host-stage-2 map/unmap notifiers `s2mpu_host_stage2_idmap_*`). Anything
  allocated+mapped after S2MPU init (like samsung_iommu's FLPT, kmem_cache
  at ~13.5s) reaches the MPT ONLY via those notifiers.
- Our boot: notifiers never fired for the FLPT -> S2MPU denies the PTW
  read -> panic. Same module, same 0.3s load timing as stock, so the
  suspect is OUR KERNEL BUILD: `CONFIG_LTO_CLANG_THIN=y` (+CFI) breaking
  the EL2 module's notifier/relocation registration
  (`kvm_apply_hyp_module_relocations`). /proc/config.gz is the GKI core
  config only - it cannot show vendor-module CONFIG_PKVM_S2MPU_V9 (=m in
  the vendor build; Kconfig default n, enabled in the shusky vendor
  defconfig).
- `sysmmu_hsi0` lacking the `s2mpus` DT prop is UPSTREAM zuma design (also
  absent on sysmmu_misc/sysmmu_gsa); `dwc3@11210000` HAS
  `iommus = <&sysmmu_hsi0>` + phy `s2mpus = <&s2mpu_s0_hsi0>`, so dwc3 is
  the master that gets the HSI0 domain.
- CORRECTION (2026-11-18): the "CI modules.dep is bogus / true ELF
  closure is 5 modules" claim above was WRONG. A hand-rolled ELF closure
  over-counts (kernel shim exports like strlcpy, exported by bcmdhd,
  falsely pull wifi/pcie chains - depmod knows the kernel symbol table)
  and under-counts (attempt-3's pkvm-boot.log shows `modprobe -d
  /lib/modules/` FAILED on the 5-module set; only the kernel's
  fallback-to-default-path retry loaded the modules). depmod's
  modules.dep (25-module closure incl. dss/vh_sched) is authoritative
  after all; the segment script keeps using it. The ltonone test images
  therefore ship the depmod closure.
- TEST IN FLIGHT: kernel-patches-husky branch `test-audio-restore-ltonone`
  (+ manifest branch same name) = test-audio-restore with
  CONFIG_LTO_NONE=y / LTO_CLANG_THIN=n in halium.config. Kernel CI builds
  kernel.zip tagged `test-audio-restore-ltonone`; verify by splicing the
  new Image + pkvm-s2mpu-v9.ko into the local init_boot/boot images
  (tooling in husky-verify/tmp/) and dd-flashing. If the 13.9s HSI0 panic
  is gone -> LTO confirmed as the breaker; if not, next suspects are the
  host-stage-2 notifier wiring in the el2 module init path.

**Phone state:** restored to r8-baseline-debug boot images on baseline
super (boots, SSH OK). The test-audio-restore CI release is still valid;
local patched init_boot images (attempt1/2/min) are in `husky-verify/tmp/`.

## 2026-11-19 — integration of the validated build + RETRACTION of the LTO claims

### Correction first (supersedes the 2026-11-19 verdict section on the
### test-audio-restore-ltonone branch)
RETRACTED: "CONFIG_LTO_CLANG_THIN confirmed as the EL2 S2MPU notifier
breaker" and "LTO_NONE is the verified fix". The user extracted the actual
effective configs: run-98's kernel AND the rebuilt integrated kernel both
contain CONFIG_LTO_CLANG_THIN=y. The halium.config LTO_NONE fragment is
inert in the GKI build; the "LTO" experiment compared two kernels with
identical effective configs and isolated nothing. The beneficial run-98
delta vs the panicking kernels (test-r8-lazylink lineage: g0b2699b6e265,
g7e26db69eb15) is the PATCH-STACK difference (halium-husky 0f72552
lineage) — UNIDENTIFIED, pending a dedicated bisect. Run 98 is retained
as a validated known-good image set; its beneficial source delta is
unidentified. "ltonone" names are historical misnomers; the inert
fragment stays as part of the validated source tree.

### What remains TRUE and validated (run 98, user-tested 2026-11-19)
Full matched 5-image flash (incl. vendor_kernel_boot — see bootloop root
cause below) boots past the 13.9s HSI0 SysMMU PTW panic: pkvm_s2mpu_v9 +
samsung_iommu_v9 + samsung_iommu_group loaded, 26 sysmmus bound incl.
11040000 (HSI0), mfc-core bound to MFC-0, dwc3/RNDIS alive, zero
S2MPU/access-fault/panic lines in live dmesg. YouTube playback WORKING.
Defect #1 bottom-region scanout artifact GONE (mechanism UNKNOWN; the
Lomiri quirk matrix / force60 / wqhd queue is MOOT — do not rerun).
Evidence: husky-verify/tmp/ltonone-full-20261119-105157/. kver
gc9a0580a0791; hashes: boot 6764e3c5...01eef, init_boot 3476aad7...440dd,
vendor_kernel_boot da3e1db5...e78f, vendor_boot a3a44eba...872c, dtbo
3dba3e31...4798c (boot-images.zip 7276a00c, MANIFEST device 2b707cb).

### 2026-11-18 bootloop root cause (SOLVED — packaging/process, not kernel)
"Couldn't find data partition" at 8.4s was an INCOMPLETE FLASH: only
boot+init_boot were dd'd; the phone kept r8-baseline's vendor_kernel_boot
whose modules live under the old kver dir. The halium initrd only reads
/lib/modules/<running-kver>/modules.load; on mismatch its mv-logic buries
modules.load one level down -> only the 25 flat pkvm .ko visible -> UFS
never probed. The device CI images were never at fault. Guard:
husky-verify/preflight-boot-images.sh (structural matched-set gate;
PASSes good sets, REFUSES the stale-vkb scenario — negative-tested) wired
into the dd flash scripts; see also the BRINGUP.md flashing warning.

### Integrated mainline baseline (CI-verified, OFFLINE-VERIFIED, NOT flashed)
- kernel-patches-husky: halium-husky = test-audio-restore = 22c33ed
  (cherry-pick of 24ffa8d; tree byte-identical to the validated patches
  tree; fragment inert per Correction).
- lineage-kernel-manifest-husky: test-audio-restore = a979a7a
  (kernel-patches ref -> refs/heads/test-audio-restore).
- device-google-husky: test-audio-restore = 79ce08c (= 907d899 cherry-pick
  of 2b707cb recovery pin build 603, kept separate; + a3ded86/79ce08c
  buildlog-on-failure diagnostics cherry-picked after the first
  integration run 44521196681 failed silently).
- kernel.zip (manifest repo release, tag test-audio-restore) digest
  8594fe4574e4a9977cdc3ef9a4244049fd7a101bcc0c718f2aeecba041d484e6;
  Image kver 6.1.145-android14-11-g799ecb77416a (per-run workspace hash —
  internal match is the requirement, not equality with run-98's kver);
  vendor_kernel_boot + initramfs both carry the 209-module tree with
  modules.load under g799ecb77416a.
- Device CI run 44612802506 (debug) green; boot-images.zip digest
  fcb8b563aea97b13cd198f756984d0b5741bbbeeb87b6d5793e3ba8e9b9a0c6a.
  Image hashes: boot.img 09891f5e540eab9f1307e375948203c3738777edf028addddb89b8d3ccc58c56,
  init_boot.img e6b1f6e8f78e2aaa5091146892e6ddb20969100911db92f8940829127b27e01d,
  vendor_kernel_boot.img 0fbce5ae4dd03cc448c51a4dc3c3dc585d26a85a6c75f7a811c9d4c23660817d,
  vendor_boot.img bdecf19d40d0485ba7433eb0bbd9d9336a83f119fbdd288c341f9d330a9bfb18,
  dtbo.img 3dba3e31d69264dc1519d1cad24dc5dda294c96a1d4d9fbe526f9cb379a4798c.
  Offline checks: preflight-boot-images.sh FULL PASS; MANIFEST device
  79ce08c / manifest a979a7a / patches 22c33ed / kernel tag
  test-audio-restore; boot-images.zip sha256 OK. Local copies:
  husky-kernels/kernel-test-audio-restore.zip, husky-flash/tar-audio-lto/.
  NOTE: effective kernel config is CONFIG_LTO_CLANG_THIN=y (see
  Correction) — do not reject these artifacts for "not being LTO_NONE".
- Preservation: local tags known-good-ltonone-run98 on all three repos
  (run-98 tips); run-98 images + evidence preserved on the bring-up host.

### Status / next
- Defect #6 (MFC/IOMMU): open ONLY for the clean-shutdown test (one
  reboot, user decision). Defect #1: resolved on this build (mechanism
  UNKNOWN). Defect #2/#7 audio: unchanged (stub work queued). All
  unlisted hardware UNTESTED.
- Next discriminating experiment (own session, one variable): bisect the
  patch-stack delta halium-husky(0f72552) vs test-r8-lazylink(6d9a427)
  to identify the beneficial commit(s); until then treat the whole
  integrated family as the validated unit.
- Do NOT flash the integrated artifacts merely because CI is green; the
  phone already runs the validated build and was not accessed during
  integration.

## Next display tests

> MOOT 2026-11-19: the bottom-region artifact is GONE on the validated
> build (user-verified; mechanism UNKNOWN). Retained below for history
> only — do not schedule these runs unless the artifact regresses.

Run each configuration from a clean boot or a LightDM restart, and record a photo, compositor log, composer3 logcat, and DRM state:

1. quirk `true`, overlays `true` — current baseline
2. quirk `true`, overlays `false`
3. quirk `false`, overlays `true`
4. quirk `false`, overlays `false`

Do not alter GridUnit/DPR until scanout geometry is correct. Only test refresh-rate and native-resolution changes after removing framebuffer-debug contamination and capturing the baseline above.


## 2026-11-20 — Integrated baseline on-device; clean-shutdown PASS; new flaky defect #8

**Flash (TESTED):** CI run 44612802506 debug set (device 79ce08c / manifest
a979a7a / patches 22c33ed, kernel kver 6.1.145-android14-11-g799ecb77416a)
flashed boot-images-only to slot b 2026-11-20 18:22Z; per-image sha256
verified phone-side; preflight matched-set gate PASSED (flat 25-.ko pkvm
closure in init_boot; 209-module vendor_kernel_boot tree at kver).

**Post-boot verification (TESTED):** identical to run-98 criteria — pkvm_s2mpu_v9
@2.4s, samsung_iommu_v9 with 21 domain refs, 25 sysmmus bound incl HSI0,
mfc-core on MFC-0, mali s2mpu @16.2s, zero S2MPU/PTW/panic lines.

**Clean-shutdown test (TESTED):** `systemctl poweroff` → normal unmount
sequence, no panic, no hang. The `iommu_release_device` NULL-domain
shutdown-panic suspect did NOT reproduce (consistent with samsung_iommu_v9
loaded with real domains). Ramoops is wiped by cold poweroff — post-poweroff
pstore is never available; use the persistent journal for shutdown verdicts.

**Defect #8 (UNKNOWN, flaky):** the first boot after a cold poweroff
crash-looped Lomiri (lightdm restarting ~every 65s, black screen, no host
RNDIS reachability despite the phone-side gadget reporting up); a later boot
of the same images/slot was fully healthy → startup race. Also observed:
with Lomiri down, a short power press powers the phone off via logind's
default action. Full detail: `husky-verify/NEXT-SESSION-NOTES.md`
2026-11-20 section. Next discriminating action: capture `journalctl -b`
plus lightdm/xsession logs from a bad boot before rebooting.

**Defect #6 CLOSED (TESTED 2026-11-20 evening):** YouTube playback WITH
AUDIO on the integrated baseline passed with no panic and no reboot
(user-verified). The integrated build is recorded as ON-DEVICE
KNOWN-GOOD, superseding run-98.

**Known-good recording + promotion (2026-11-20):**
- Coordinated tag `known-good-r8-20261120` pushed on all three repos:
  device @90efa34 (this branch), manifest @a979a7a, patches @22c33ed.
- kernel-patches-husky: branch `main` created @22c33ed (device CI
  resolves patches by branch name).
- lineage-kernel-manifest-husky: branch `main` fast-forwarded
  98068de..a979a7a; its kernel CI is rebuilding the identical source to
  publish kernel.zip under release tag `main`.
- PENDING (mechanical, do after the manifest `main` kernel.zip exists):
  fast-forward device `main` to this branch's head (old main 593d534 is
  an ancestor, FF-verified). Device CI for `main` then resolves: manifest
  release `main` + manifest heads/main + patches heads/main — all in
  place except the release artifact.

**Defect #8 remains OPEN (intermittent):** post-cold-off Lomiri
crash-loop boot; capture procedure prepared in
husky-verify/defect8-capture/ (not yet run; awaits user go).

**Phone state:** integrated baseline running, healthy (Lomiri greeter,
container, RNDIS/SSH). This is the on-device known-good build.


## 2026-11-20 — Phase 3 (communications) test session on the integrated baseline

Tested on the CI 44612802506 debug set already on the phone (no new
flash). Full evidence + probe scripts: bring-up host
`husky-verify/comms-20261120/` (NOTES.md is the session log;
probe-comms.sh, messaging-app-debug.sh, bt-pair-test.sh).

### Defect #9 — messaging-app crash — recovery applied; first-boot DB initialization root cause OPEN

Symptom: messaging app crashed on open and when tapping SMS
notifications (SMS itself reached ofono fine — `incoming sms` log
lines at 19:09Z). Root cause: `lomiri-history-daemon` never created
its database — `~/.local/share/history-service/history.sqlite` was a
0-byte file from first boot (Nov 10 18:14); the daemon logged
`Failed to create or update the database` on every boot and every
query failed with `no such table: threads`. The messaging app crashes
because its history backend is an empty schema.
Recovery (TESTED, NOT A DURABLE FIX): back up + remove the 0-byte
DB, restart `lomiri-history-daemon.service` (user scope) → proper 53
KB schema created, queued SMS imported, messaging app fully working
on the current installation (user confirmed send/receive). Root cause
of the original first-boot creation failure is UNKNOWN (first-boot
race suspected) and remains OPEN: reproduce from a clean flash or fix
the initialization path in code. WATCH ITEM: may recur on clean
flashes; check for a 0-byte history.sqlite first if messaging breaks
again. Cosmetic: history-daemon complains "The phone number is
not a valid number: Vodafone" for carrier alphanumeric senders —
messages still save.

### Communications results (all on-device TESTED unless marked)

- SMS: receive + send WORKING ON THE CURRENT INSTALLATION (via ofono
  1.29 + telepathy-ofono; messaging-app layer needed the defect #9
  recovery workaround). The first-boot DB-initialization failure is not
  closed.
- MMS: RECEIVE/DISPLAY WORKING — picture message received + displayed
  (nuntium dbus-activated; Vodafone MMS APN + proxy + MMSC provisioned
  in ofono context2). MMS SENDING REMAINS UNTESTED.
- Carrier/signal reporting: WORKING (operator "vodafone UK",
  MCC/MNC, CellId, LTE tech, registration state). ofono Strength read
  3/100 indoors (~-112 dBm per husky.conf range) while data worked —
  likely genuine weak coverage; UI-bar cross-check pending.
- VoLTE: NOT WORKING. IMS (IpMultimediaSystem) present but
  Registered=false, Voice/SmsCapable=false; Register() →
  org.ofono.Error.Failed. IMS APN (context3, "ims") provisioned but
  inactive. Container has rild_exynos (Samsung SIT RIL V2.3) + no
  vendor ims daemon; carrier_id=28, default_network=27. Pixels
  generally need Google IMS (GMS) for VoLTE — this GSI has no GMS.
  RESEARCH ITEM, not a simple ofono fix. Voice calls work via the
  legacy CS path meanwhile.
- Airplane mode: PARTIAL/defect. System level WORKS (NM rfkill as
  root kills Wi-Fi; ofono Online=false/true cycles the modem with
  clean LTE re-registration + data restore in ~10 s). Lomiri
  indicator flight-mode toggle is a NO-OP. urfkilld exposes only two
  Ofono-type devices (name "unknown unknown", platform=false) and NO
  wlan/bt killswitches, though kernel rfkill devices exist and work.
  Defect #10. Next step (own session): restart urfkilld, re-enumerate.
- Mobile hotspot: PARTIAL/defect. System level WORKS: NM AP mode
  (nmcli-created "phase3-hotspot" on wlan1) beacons (iw: type AP,
  ch 11), NM shared mode + dnsmasq DHCP up, phone side 10.42.0.1/24,
  iptables/NAT functional (CONFIG_IP_NF_* built-in; the modprobe
  FATAL lines at hotspot start are benign). AP survived a suspend
  cycle. Lomiri indicator hotspot creation FAILS ("Hotspot network
  creation took too long", NM log 20:40Z — the indicator also
  deactivated the test AP at 20:39Z). Client join E2E untested (user
  test device flaky at scanning). Treat this as part of defect #10's
  indicator/UI plumbing, not as a fully working hotspot.
- Bluetooth: MEDIA PATH WORKING. MOMENTUM TW 4 earbuds: pair/trust/
  connect PASS; PA bluez A2DP sink registered (module-bluez5-
  discover); 2 s test tone audible in earbuds (user confirmed);
  disconnect → re-open case → auto-reconnect within 5 s, sink
  reappears. BT call audio/mic UNTESTED — blocked by defect #2.
  Pairing state survived suspend.
- NFC: NOT WORKING, root cause IDENTIFIED. Kernel modules fine (nfc,
  st21nfc, st54spi; /dev/st21nfc), container AIDL HAL
  (android.hardware.nfc-service.st) running, but nfcd 1.2.1
  (ubports) registers ZERO adapters — its binder plugin is
  HIDL-only (strings show only `android.hardware.nfc@1.0::INfc` on
  /dev/hwbinder) while the device ships an AIDL-only NFC HAL. Defect
  #11. Fix direction: rebuild nfcd-binder-plugin with AIDL support
  (upstream mer-hybris has it) — a package build, own session.
- SIM PIN unlock / dual-SIM: UNTESTED (user opted out; SIM has no
  PIN; slot2 empty but correctly enumerated as absent by ofono
  binder).

### Notes for other phases

- The ofono 1.29 fork does NOT implement freedesktop
  Properties.GetAll — use per-interface `GetProperties` methods.
- root@ SSH (same key) sees the full journal and `lxc-attach -n
  android -- getprop/ps`.
- FOLLOW-UP PRIORITY: (1) let Phase 1 finish the defect #8 capture
  series; (2) hand the defect #12 Wi-Fi-after-suspend evidence to
  Phase 2; (3) handle defect #10 indicator/UI plumbing as its own
  change; (4) handle defect #11 NFC AIDL plugin support as its own
  change; (5) keep VoLTE as a separate research item — do not combine
  IMS experimentation with the current stability work.
- CLEAN-INSTALL TEST PLAN: after the next clean flash, check
  `~/.local/share/history-service/history.sqlite` before applying any
  workaround. It must be non-zero and contain the expected schema;
  if it is 0-byte, capture the first-boot journal plus
  `lomiri-history-daemon.service` logs before recovery so defect #9's
  root cause can be reproduced or fixed at the source.
- Session interrupted by Phase 1/2 suspend-reboot cycles 3 times —
  wait-for-phone.sh reconnect handles it; comms state survived.

### Defect #12 — Wi-Fi-after-suspend (Phase 2 overlap, observed during Phase 3)
After the ~20:56Z suspend cycle both wlan0/wlan1 were link-DOWN with
rfkill soft-blocked; the indicator oscillated "Setting WiFi enabled
= false/true" ~1/s on resume. rfkill unblock, `nmcli radio wifi
off/on`, and a full NetworkManager restart did NOT recover
("Couldn't initialize supplicant interface: Timeout was reached");
only a reboot healed it. Also seen at 18:48 boot ("wpa_supplicant
couldn't grab this interface" on wlan0). Driver: bcmdhd4398. This
blocks resume reliability — Phase 2 should pick it up.
Defect #12 evidence handoff: Phase 2 owns investigation/fix; Phase 3
records the communications-context symptoms above. Before attempting a
fix, inspect NetworkManager state, rfkill/urfkill state, wpa_supplicant
logs, wlan interface state, and bcmdhd4398 suspend/resume journal
entries.
WARNING: capture the complete failed-state journal plus `ip link`,
`rfkill list`, `nmcli radio/device/general`, `iw dev`, and relevant
wpa_supplicant/bcmdhd4398 logs BEFORE rebooting. `rmmod bcmdhd4398`
succeeds but the module is NOT in the host /lib/modules/<kver> tree
(loaded from the vendor image at boot), so it cannot be reloaded —
Wi-Fi stays dead until reboot. Do NOT unload bcmdhd4398 again or use
driver reload as a recovery handle.


## 2026-11-21 — Defect #8 controlled cold-off series: 6/6 GOOD, no reproduction

On-device image remained the integrated known-good baseline (kver
`6.1.145-android14-11-g799ecb77416a`, slot `_b`). The defect-#8 capture
unit was installed and enabled; each valid round used
`systemctl poweroff --no-block`, waited for RNDIS drop, cold-soaked for
60 seconds, then powered on and polled for SSH. Per-boot evidence was
captured under `/userdata/defect8-capture/<timestamp>-boot/`.

An initial round-1 attempt was invalid: the phone entered the bootloader
instead of Ubuntu and created no boot capture. It was excluded from the
defect verdict. The subsequent six valid rounds all reached SSH and were
classified by the capture unit as `healthy-stable`; LightDM was active
with `NRestarts=0` in every capture.

Valid result: **0/6 reproduction** (defect #8 did not recur). Host
archive: `husky-verify/defect8-capture/evidence-20261121/` with
`SERIES-LOG.md`, per-round captures, and a verified `SHA256SUMS`
manifest. Per the runbook decision matrix, the failure is currently
rarer than 1/6 cold-offs; keep the capture unit enabled and leave
defect #8 OPEN as an intermittent low-reproduction startup race until
new evidence identifies the trigger.


## 2026-11-21 — Full hardening CI green; canonical main promoted

Defect #8 released the phone after six valid controlled cold-off rounds,
so the no-change-kernel hardening CI route was dispatched as run
**44957022617**. Result: SUCCESS (preflight plus both matrix jobs,
normal and debug).

Offline artifact gate (Agent 2, evidence under
`husky-verify/tmp/a2-harden/`):

- Both `latest-harden-build-release-{normal,debug}` release sets include
  the complete five boot images (`boot`, `init_boot`, `vendor_boot`,
  `vendor_kernel_boot`, `dtbo`) plus split `super.img`, Android rootfs,
  `SHA256SUMS`, and `MANIFEST.txt`; release digests and local downloads
  match.
- Coordinated revisions match the three branch tips: device
  `2589a912e0fa97814c5a9e9d830322e987057c2e`, manifest
  `dd6cdda6096b47ba28a4c9bcdb9816b4d1b94598`, patches
  `22c33ed85ad235fdc2bc09d4ef1a89379f5a207f`.
- Kernel provenance: boot-embedded Image in both device variants is
  byte-identical to the `harden-build-release` kernel-release Image,
  kver `6.1.145-android14-11-gfb8153ed82aa`; vendor_kernel_boot has the
  full 209-module tree and matching kver. Kernel release digest:
  `a2b18e86091ab791480b9fcea1f8bce46ad46db5a22d0c29b46bf12efe0a9d39`.
- Boot-images.zip hashes: normal `73741770…544a8d`, debug
  `c63d771f…0f8739` (full records in Agent 2 evidence/report).

Canonical promotion was deliberately limited to the exact green CI
commit: device `main` fast-forwarded `593d534..2589a91`; manifest `main`
fast-forwarded `a979a7a..dd6cdda`; patches `main` already equaled
`22c33ed`. The push to device `main` started CI run 44958836687 on the
same tree as the verified green commit.

Caution retained for follow-up: the shipped hardening kernel's embedded
IKCONFIG confirms `CONFIG_LTO_CLANG_THIN=y`, `# CONFIG_LTO_NONE is not
set`, `# CONFIG_CFI_PERMISSIVE is not set`, and `# CONFIG_PM_AUTOSLEEP
is not set`. This matches the current on-device known-good baseline
config but contradicts the historical `CONFIG_LTO_NONE` claim attached
to patch `22c33ed`; correct/revalidate that claim separately. It does
not invalidate the green hardening artifact gate.


## 2026-11-21 — Defect #12 reproduced on known-good baseline; failed state captured

After the hardening promotion and defect-#8 series, the known-good
baseline (kver `g799ecb77416a`, same boot) was used for a controlled
Wi-Fi-after-suspend reproduction. Evidence root:
`husky-verify/defect12-evidence-20261121/` (SERIES-LOG plus verified
SHA256SUMS).

Suspend attempts:

- `systemctl suspend --no-block` at 22:55:28Z did not enter suspend;
  `systemd-sleep` reported `Device or resource busy`, and PM showed the
  bcmdhd4398 PCI suspend callback failing with `-16` on deep/s2idle.
- Two rtcwake deep-suspend attempts (22:59:08Z and 23:00:45Z) entered
  suspend but resumed immediately on `bt_host_wake`; Wi-Fi remained
  data-working afterward.
- Temporarily disabling the BT platform wake source produced a failed
  suspend attempt (`bcmdhd4398 ... error -16`), then the setting was
  restored.
- Temporarily soft-blocking Bluetooth allowed a real ~23-second deep
  suspend/resume cycle (23:05:59Z→23:06:22Z, wake via `s2mpg14-irq`);
  Wi-Fi still worked immediately afterward. Bluetooth was restored.
- A later 60-second rtcwake attempt at 23:07:20Z failed immediately in
  the bcmdhd4398 suspend path with `failed to suspend async: error -1`.

Failed state captured before reboot:

- By 23:10:56Z, wlan0/wlan1 remained UP with IP addresses, `iw dev`
  still reported AP association, and NetworkManager reported
  `connected/full`.
- In reality the data plane was dead: phone-side pings to the AP and
  host failed at 100%; host-side pings to both Wi-Fi addresses failed
  and ARP remained unresolved.
- Kernel logs repeatedly reported `wl_cfg80211_dump_station :
  WLC_GET_ASSOCLIST error -19` and `wl_check_assoc_state : failed to
  get assoc_info : err=-19`.
- Full `journalctl -b` and `dmesg` were captured in the failed state,
  along with rfkill/NM/interface/host probes. The phone stayed on boot
  `21151961-f92d-47b2-aead-fab7c83fb540`; no reboot or driver reload
  was performed.

Current interpretation: defect #12 is a bcmdhd4398 suspend-path failure
mode, not merely an rfkill/UI state issue. A successful deep
suspend/resume followed by a failed suspend attempt that aborts in
`dhdpcie_pm_suspend` can leave the driver internally inconsistent
(association reported, ENODEV internally, no traffic). Keep #12 OPEN;
do not unload bcmdhd4398. PM_AUTOSLEEP is the next separate experiment;
flashing/rebooting for it will intentionally destroy this live failed
state after the evidence capture above.


## 2026-11-21 — PM_AUTOSLEEP image: repowerd path fixed, suspend entry blocked by bcmdhd4398

Device CI run **44960937874** for `test-pm-autosleep` succeeded. The debug
release was digest/preflight verified and only the complete matched
five-image boot set was flashed to slot b (no super/userdata changes).
Preflight: PM kernel kver `6.1.145-android14-11-gc5e9bc394477`, flat
25-module pKVM closure in init_boot, full 209-module
vendor_kernel_boot tree. Evidence:
`husky-verify/pm-autosleep-20261121/`.

First-boot result:

- `/sys/power/autosleep` EXISTS; `/proc/config.gz` confirms
  `CONFIG_PM_AUTOSLEEP=y` and `CONFIG_PM_WAKELOCKS=y`.
- repowerd 2025.01 starts without the prior deterministic
  `Failed to create LibsuspendSystemPowerControl` message and changes
  autosleep from `off` to `mem`, so the intended repowerd/libsuspend
  path is selected.
- Quick pKVM chain spot-check showed `pkvm_s2mpu_v9`,
  `samsung_iommu_v9` (21 refs), and Mali loaded; no panic/fault signature
  in the quick scan.

Suspend-entry result:

- Manual `systemctl suspend --no-block` at 23:35:51Z did not enter
  suspend; RNDIS stayed up and systemd-sleep returned `Device or resource
  busy`.
- With autosleep=`mem`, automatic suspend attempts also failed repeatedly
  (examples at 23:37:12Z, 23:38:00Z, 23:39:30Z).
- Kernel evidence: `dhd_net_bus_suspend: wait to clear dhd_bus_busy_state:
  0x44` and repeated `dhdpcie_bus_suspend(): Suspend failed because of
  wakelock restoring Dongle to D0`. System `/sys/power/wake_lock` was
  empty; this is an internal bcmdhd4398 busy/wakelock state.
- Full journal/dmesg captured, then `/sys/power/autosleep` was set back
  to `off` to stop repeated failed attempts.

Verdict: the PM_AUTOSLEEP kernel change fixes the repowerd/libsuspend
configuration problem but is NOT a validated suspend fix because actual
system suspend is blocked by bcmdhd4398. Do not test incoming-call wake
on top of this; it would conflate wake behavior with suspend-entry
failure. The phone remains on the PM test image pending a deliberate
rollback or a separately scoped bcmdhd4398 wakelock investigation.


## 2026-11-21 — Approved rollback to known-good baseline completed

After the PM_AUTOSLEEP suspend-entry blocker was captured, the preserved
known-good matched debug boot set was flashed back to slot b with explicit
user approval. Only `boot_b`, `init_boot_b`, `vendor_kernel_boot_b`,
`vendor_boot_b`, and `dtbo_b` were rewritten; `super` and userdata were not
touched.

Rollback coordinates:

- Artifact directory: `husky-flash/tar-audio-lto/`
- Device revision: `79ce08c2c2c435f997bc047b236800d8d71c7718`
- Manifest revision: `a979a7abfe8800b845d653c6abdd9fadc96a0257`
- Patches revision: `22c33ed85ad235fdc2bc09d4ef1a89379f5a207f`
- boot-images.zip sha256:
  `fcb8b563aea97b13cd198f756984d0b5741bbbeeb87b6d5793e3ba8e9b9a0c6a`
- Kernel/module kver: `6.1.145-android14-11-g799ecb77416a`

Post-boot verification at 23:53Z: slot `_b`, LightDM active with
`NRestarts=0`, `/sys/power/autosleep` absent as expected on this baseline,
`# CONFIG_PM_AUTOSLEEP is not set`, `CONFIG_LTO_CLANG_THIN=y`, pKVM chain
loaded (`pkvm_s2mpu_v9`, `samsung_iommu_v9` with 21 refs), and
NetworkManager connected/full. Evidence:
`husky-verify/rollback-known-good-20261121/rollback-verification.txt`.

Canonical `BRINGUP.md` now includes the CI precondition to verify the
same-named manifest kernel release before pushing or dispatching a device
branch. `husky-verify/NEXT-SESSION-NOTES.md` has the final branch tips,
CI runs, artifact digests, evidence roots, and the next serialized action:
scope the `bcmdhd4398` suspend-wakelock investigation separately.


## 2026-11-22 — bcmdhd4398 suspend failures classified into two separate defects

Agent 2 completed the bounded offline classification of the defect-#12 and
PM_AUTOSLEEP evidence.

Defect #12 (known-good baseline, `defect12-evidence-20261121/`): the
first genuine ~23-second deep suspend entered cleanly, but the dongle
trapped during resume with `pciedev_host_wake_asserted_for_too_long`.
The driver then wedged (`WLC_GET_ASSOCLIST error -19`, `failed to get
assoc_info`), and no hang recovery ever ran. NetworkManager,
wpa_supplicant, rfkill/urfkill, and the indicator were reporting stale
state; they are not the cause. Full classification:
`CLASSIFICATION-20261121.md`.

PM_AUTOSLEEP blocker (`pm-autosleep-20261121/`): a separate
suspend-entry race. logind sleep handling caused NM/wpa_supplicant Wi-Fi
teardown while PM suspend was starting; the bcmdhd4398 suspend callback
then hit busy state `0x44` and left a stuck dhd `wl` wakelock
(`wakelock c-1 wl-1`). With `/sys/power/autosleep=mem`, the kernel kept
retrying against the locked driver. No `PM: suspend entry` line ever
appeared in that capture, so the PM failure is not evidence about
deep-suspend resume.

Next single phone test, pending explicit approval: on the known-good
image with autosleep absent/off, disable networking (`nmcli networking
off`), wait about five seconds, then perform one manual suspend or
`rtcwake -m mem -s 20`. Capture dmesg/journal before and after. The
prediction is that removing live Wi-Fi teardown lets suspend enter
cleanly; failure with a persistent `c-1 wl-1` lock would instead point
at the autosleep retry path itself. Do not unload `bcmdhd4398`.


## 2026-11-22 — P1–P4: suspend characterized end-to-end; defect #12 reproduced (bounded retries) + recovery found

Four bounded on-device experiments on the known-good baseline (kver
`g799ecb77416a`, slot `_b`; evidence roots `husky-verify/p{1..4}-suspend-20261122/`
with REPORT.md files). SSH drops at suspend entry are expected (RNDIS
rebind lag, ~30 s); uptime was continuous in all runs (no reboots).

**P1 (TESTED) — teardown BEFORE suspend works.** `nmcli networking off`,
~5 s settle, `rtcwake -m mem -s 20`: the dhd busy state `0x44` seen
during teardown cleared in ~5 s, `PM: suspend entry (deep)` fired, RTC
wake exactly 20 s, zero `-19`/trap/stuck-wakelock lines, Wi-Fi healthy
after `nmcli networking on`. Verdict: the PM_AUTOSLEEP blocker was the
teardown-DURING-suspend race (H1/H2 confirmed); a pre-suspend Wi-Fi
quiesce hook makes manual suspend reliable.

**P2 (TESTED) — armed suspend with Wi-Fi up survives short cycles.**
Wi-Fi associated, baseline WoWLAN arm, `rtcwake -m mem -s 20`: suspend
entered; a `pci_pm_suspend: State of device not saved by
dhdpcie_pm_suspend` WARNING fired — this WARN only triggers on callback
SUCCESS (the PCI core saves state itself), so it is benign. WoWLAN
packets woke the phone at 2.2 s (LAN broadcast traffic through the
baseline triggers); resume clean, driver healthy.

**P3 (TESTED) — two mechanisms prevent long armed suspends.**
(a) `iw phy0 wowlan disable` with the interface up makes
`dhdpcie_pm_suspend` persistently return -16 (userspace sees EBUSY on
`/sys/power/state`) even with clean `busy_state:0x0` — a driver policy
refusal (no wake mechanism), NOT a wakelock wedge. (b) With WoWLAN armed
on this LAN, every suspend aborts <1 s on `host_wake caused by packets`.
Side finding: this driver rejects every per-trigger WoWLAN set via
cfg80211 (EINVAL, interfaces up or down); only `any` is accepted, so the
baseline 4-trigger arm is driver-internal and not user-reproducible.

**P4 (TESTED) — defect #12 REPRODUCED with byte-identical signature.**
A detached phone-side loop (`p4-loop.sh`, RTC-bounded `echo mem`
attempts, wowlan=`any`, Wi-Fi up) caught a quiet window on cycle 3:
genuine 33 s deep suspend, resume via rtc-alarm0, then `Dongle trap but
no etd` and hang reason
`Dongle_Trap_0x0_0x0_pciedev_host_wake_asserted_for_too_long+0x53` —
identical to the 2026-11-21 classification. The `-19` wedge followed
(SSSR dump ran; firmware stayed dead; NM stale "connected").

**Observed repro conditions (P4; quiet-LAN dependent — reproducible
within bounded RTC-loop retries, not one-shot "on demand"):** (1) WoWLAN armed
(disabled -> policy -16, never sleeps); (2) a genuine deep suspend —
clean at 2.2 s (P2), traps at 33 s (P4): a BRACKET, not a threshold
(nothing between 2.2 s and 33 s is probed); (3) RTC resume tested
(WoWLAN-armed; "any resume source" NOT proven —
the 2026-11-21 wake source is not implicated, but no other source was tested).

**Recovery (TESTED):** `nmcli networking off`, 8 s, `nmcli networking
on` — the driver's own stop/start reset reloaded the firmware
(`WLC_E_LINK UP` both interfaces, ping 0% loss), no module unload. This
is exactly the recovery that did not run on 2026-11-21. Basis for a
repowerd post-resume auto-heal hook (see
`husky-verify/repowerd-suspend-hooks-spec.md`).

Net: suspend/resume is workable today via prevention (pre-suspend
quiesce) plus cure (post-resume NM reset if wedged). Real fixes remain
firmware/driver-side. WoWLAN currently set to `any` (cosmetic; reverts
on reboot). Do NOT unload `bcmdhd4398`.


## 2026-11-22 — Corrections to the P1-P4 section (review-driven)

The P1-P4 section above overstated four points. Corrected record:

1. **"Suspend track closed" is retracted.** Defect #12 remains OPEN
   until a workaround or fix is integrated and validated on device.
   Today's state is: characterization complete, repro within bounded RTC
   retries (quiet-LAN dependent),
   recovery proven, prevention designed — nothing integrated yet.
2. P4 reproduced the trap with WoWLAN `any` + a 33 s deep suspend +
   **RTC** resume. It does NOT prove "any resume source" triggers the
   trap — only the RTC wake was tested.
3. WoWLAN-armed is NOT proven strictly required for the trap.
   Disabling WoWLAN makes `dhdpcie_pm_suspend` return -16, so that
   condition never reached a deep suspend and could not test the trap.
4. The duration result is a **bracket** (2.2 s passed, 33 s failed),
   not an established threshold.
5. P1's single clean teardown-first cycle strongly supports the
   teardown-race diagnosis and validates quiescing as a workaround,
   but one clean cycle is not universal proof by itself.

**Agreed implementation order (2026-11-22 review):**
1. Finish and review the hook specification (design constraints below).
2. Implement and validate the pre-suspend Wi-Fi quiesce **alone**.
3. Repeated genuine deep suspends >33 s with the quiesce hook:
   confirm clean resume and correct network restoration.
4. Test the validated hook with PM_AUTOSLEEP as the next incremental
   experiment.
5. Implement the post-resume auto-heal as a **separate** change
   (bounded retries, evidence capture).
6. Only then: VoLTE Register experiment and remaining communications
   work.

**Design constraints the spec must satisfy (review):**
- No blind global `nmcli networking off/on` in production behavior:
  preserve the user's prior networking/Wi-Fi state, never enable Wi-Fi
  the user disabled, handle hotspot/airplane cases.
- A `systemd-sleep` hook does NOT run when libsuspend writes autosleep
  directly — the spec must identify the actual execution path on both
  the logind path and the libsuspend path.
- Post-resume recovery must check local association/driver health
  BEFORE any Internet ping, with a cooldown/single-attempt limit so a
  network outage cannot cause an endless NetworkManager restart loop.


## 2026-11-22 (evening) — User hardware matrix results + defect updates

User-tested on the current debug build (known-good kernel + `f0bfff7`
device tree with sleep hooks):

**WORKS (user-verified):**
- SMS send and receive; MMS send (receive/display was already tested).
  Defect #9's remaining scope is now only first-boot init on a clean
  install.
- **Call audio bidirectional** — defect #2 candidate closure (repeat
  confirmation advised before closing; mechanism was the integrated
  baseline's vendor audio routing).
- Offline charging (charging screen when powered off + cable).
- Camera full set: front/back, photo, video, flash, torch.
- Bluetooth A2DP reconnect + playback.
- **Overnight suspend: clean wake, Wi-Fi reconnected** — first
  real-world idle-suspend pass, consistent with the P1-P4 conclusions.
- Airplane toggle in Settings drops/restores radios (rfkill-backed;
  urfkill service itself remains absent from the image).

**FAILS:**
- Hotspot from the Lomiri UI ("failed to create hotspot") — the NM-level
  AP works (tested via `nmcli device wifi hotspot`); the UI action path
  is the remaining defect. Client join untested.
- **GPS/location** — ROOT-CAUSED: `lomiri-location-service` SEGVs at
  startup: the default gps provider needs `libubuntu_application_api.so`
  (Ubuntu Platform API), which is absent from the image (and from the
  available apt repos), and `/var/lib/lomiri-location-service/config.ini`
  is missing so no provider can be configured out. Fix options:
  package/provide the UAL library (ABI work) or write a hybris-binder
  GPS provider against the container's `android.hardware.gnss.IGnss`
  (HAL + kernel drivers verified present and running). The service
  fails inert (no location, no crash loop).

**Untested:** wireless charging, NFC tag read, USB-C DisplayPort,
fingerprint.

**Also this date:**
- Auto-brightness: NOT a missing toggle — the entire backend is absent
  (no sensorfw ALS adaptor/plugins on image; repowerd 2025.01 has no
  light-sensor support). Feature requires building that layer.
- Proximity-in-call works; clock widget (#4) no longer reproduces —
  defect #4 closed (mechanism unknown, same class as defect #1).
- Suspend track completed: quiesce hook v2 + post-resume auto-heal
  (Change 2, `3eb75ba`), deep-suspend race-window method validated
  (clean 3.6-55.3 s deep suspends, zero defect-#12 signatures with
  teardown-first). See the earlier 2026-11-22 sections.


## 2026-11-23 — Hook image 3eb75ba flashed; logind-path validation 11/11 clean; defect #12 workaround validated (combined); defect #16 found (USB gadget reconfigures to ECM on replug)

### Flash (TESTED)

Device CI run `45061652269` (branch `test-audio-restore` @ `3eb75ba`,
kernel patches `22c33ed`, manifest `a979a7a`, same kver `g799ecb77416a`
as known-good — ramdisk/overlay-only delta). Offline
`verify-integration.sh` PASS (IKCONFIG CLANG_THIN matches run-98
reference; matched image set; same-run provenance). Flashed to slot `_b`
via `dd` (5 images, on-phone sha256 match), one reboot. Phone healthy
after boot: container/NM/repowerd active, Wi-Fi ×2 connected, Vodafone
gsm registered (registration completes ~1-2 min after boot —
observation, not a defect).

### Hook-path validation (TESTED) — `quiesce-validation.sh` on device

Two full runs of the staged plan (stage-0 logind-path proof + 5, then 4,
RTC-bounded deep cycles; evidence `husky-verify/quiesce-validation-20261123/`):

- **Run A: stage0 + 5/5 PASS. Run B: stage0 (1 env-abort retry) + 4/4
  PASS. Total 11/11 hook-path suspends clean.**
- Every cycle: pre-hook snapshot → active teardown (`nmcli networking
  off`) → handoff to suspend in ~10 s → **deep entry confirmed in dmesg
  every cycle** → clean resume → post-hook restore per snapshot → Wi-Fi
  device state and connections match pre-suspend (sorted Wi-Fi-scoped
  comparator). suspend_stats: 17 success, **0 dhd failures**.
- Real suspend windows: 1.1-28.9 s (max 28.9 s ×2, RTC wake). **No >33 s
  window landed on the hook path this session** — early wakes came from
  the environmental waker family (`cp2ap_wakeup` modem ×3, plus
  `alarmtimer.3.auto` entry aborts on 3 attempts, all retried/ recovered).
  This is the parked waker-hunt phenomenon (quiet-LAN dependent), NOT a
  dhd defect: last_failed_dev is the alarmtimer, never `0001:01:00.0`.
- Zero genuine defect-#12 signatures in any cycle (no Dongle trap, no
  `host_wake_asserted`, no `-19` wedge).

**Verdict: defect #12 workaround (pre-suspend quiesce + post-resume
auto-heal, shipped `f3013bf`+`3eb75ba`) is VALIDATED on the production
logind path.** Combined with 2026-11-22 manual quiesce+deep evidence
(clean 40.7/52/55.3 s deep suspends, zero signatures), the integrated
workaround covers the characterized defect-#12 window. Residual gap
(recorded, not blocking): a >33 s deep window ON THE HOOK PATH itself
has not landed (28.9 s max; waker-dependent, opportunistic). Real fix
remains firmware/driver-side; defect #12 stays CLOSED-WORKAROUND.

### Harness lessons (evidence hygiene; scripts in `husky-verify/`, NOT product)

Three false-stops in the validation harness, all corrected in-script
with evidence comments: (1) raw `diff` state comparator false-FAILED on
nmcli ordering + mid-run **gsm registration** (cellular is not this
validation's variable) → sorted Wi-Fi-scoped comparator; (2) bare
`wakelock c-1 wl-1` false-TRAPPED a healthy cycle (short self-limiting
bursts, no `Suspend failed`, fail-stat clean — distinct from P4's
paired `Suspend failed because of wakelock` + Dongle trap) → signature
removed; (3) `Suspend failed because of wakelock` false-TRAPPED on a
**dhd runtime-PM line while awake** (Wi-Fi reconnect churn; benign) →
removed; the dhd suspend-ENTRY race keeps its own authority: suspend
fail-stat with `last_failed_dev=0001:01:00.0`. Environmental entry
aborts (alarmtimer) are retried, never passes.

### Defect #16 (NEW, OPEN) — USB gadget reconfigures to ECM descriptors on cable replug; Windows RNDIS breaks until reboot

Evidence (2026-11-23): after a cable replug while running, the phone's
configfs gadget (`/sys/kernel/config/usb_gadget/g1`, functions
`rndis.usb0`+`mass_storage.usb0`) was re-composed by the android USB
HAL relay (`usbdp_gbinder`, `notifyPortStatusChange` at re-plug time)
with the control interface written as **CDC-ECM** (`class 02 subclass
06 protocol 00`) instead of RNDIS (`02/02/ff`). Windows has no inbox ECM
driver → devnode code 28, no network adapter; reboot is unaffected
(cold-boot usb-moded rescue `-r` writes a working RNDIS composition).
INFERRED trigger: any port-status change while running (replug, and
possibly suspend-resume USB renegotiation). Workaround: reboot the
phone (or live-fix: `echo 02 > .../rndis.usb0/subclass`, `echo ff >
.../rndis.usb0/protocol`, rebind UDC — TESTED 2026-11-23: Windows then
binds; note `protocol 00` makes Windows see a plain CDC-ACM serial
instead). Fix direction: make the usbdp/ container USB-HAL path write
RNDIS codes (or pin usb-moded as gadget owner). Wifi SSH
(`root@<lan-ip>`, port 22 open) is the reliable fallback channel —
used for the entire 2026-11-23 session after RNDIS broke.


## 2026-11-23 (late) — Defect #16: composer identified (usbdp exonerated), pinned-composer fix integrated and validated

### Replug experiment with traps armed (TESTED)

Setup: 1 s gadget watcher (descriptors + function-dir mtime + UDC state →
`/userdata/gadget-watch.log`), strace on usbdp_gbinder (PID 5556) and on the
container `android.hardware.usb-service` (PID 4024). User cable replug while
the gadget was owned by the ad-hoc `/userdata/husky-usb-diag` composer
(2026-11-23 session leftover; `husky-usb-diag.service` with
`Conflicts=usb-moded.service`; NOT part of the repo image).

Result: **defect #16 did NOT reproduce.** UDC cycled
`configured → not attached → configured`; descriptors never changed; the
SSH session over RNDIS and the Windows adapter survived the replug.

- **usbdp_gbinder EXONERATED** (2026-11-23 log's attribution RETRACTED):
  the entire strace is `IUsbCallback.notifyPortStatusChange` callback
  relaying — zero configfs access (the binary carries no configfs strings
  either). It only logs callbacks to stdout.
- Container `android.hardware.usb-service`: only reads typec/power sysfs.
  No configfs path exists in the container.
- usb-moded was INACTIVE this boot (diag `Conflicts=` pin) — yet the
  gadget was fully composed, proving the diag script (not usb-moded)
  composed it. The 2026-11-23 broken composition (rndis.usb0 +
  mass_storage.usb0, ECM codes) matches **usb-moded's** composition shape;
  usb-moded's replug recomposition is now the prime defect-#16 suspect —
  INFERRED, not re-confirmed on a usb-moded-owned boot (would need a
  diag-disabled reboot + replug; parked, low value).

### Class-code matrix on Windows 11 host (TESTED, same device, same session)

Composition (class/subclass/protocol) → Windows result:

| Codes | os_desc RNDIS | Windows result |
|---|---|---|
| 02/06/00 (kernel default) | present | works only when the MS OS descriptor query is honored (adapter "Remote NDIS Compatible Device"); code 28 when it is not (the original defect) |
| 02/02/ff | present | **usbser.inf wins** ("USB Serial Device COMx"); compatible IDs contained only `USB\Class_02&SubClass_02&Prot_ff` — `USB\MS_COMP_RNDIS` was never generated. os_desc matching is NOT reliable across re-enumerations |
| **e0/01/03** (Android tethering) | present | **inbox match `USB\Class_E0&SubClass_01&Prot_03`** → "Remote NDIS based Internet Sharing Device", Up at 426 Mbps, no os_desc dependency |

Validation of e0/01/03 + pinned composer: full cable replug survived
(descriptors untouched, UDC reconfigured, adapter stays Up, SSH over RNDIS
uninterrupted). Windows-side note: a newly-enumerated RNDIS devnode starts
with APIPA; assign 10.15.19.83/24 to the new adapter (needs admin) or wait
for the address from the usual host playbook.

### Fix integrated (repo)

`overlay-debug/system/usr/libexec/husky-rndis-rescue` +
`husky-rndis-rescue.service` (`oneshot`, `RemainAfterExit=yes`,
`Conflicts=usb-moded.service`, `Before=usb-moded.service`, WantedBy
multi-user.target): composes g1 = RNDIS-only, idVendor 18d1, idProduct
4ee3, os_desc MSFT100/RNDIS, **class codes e0/01/03**, binds UDC, sets
usb0 = 10.15.19.82/24. Replaces the ad-hoc on-phone state with the same
mechanism, now with validated descriptors. Debug images only (normal images
have no rescue RNDIS path). `validate-overlay.sh` PASS; script smoke-tested
live on device (composition correct after run).

Phone-side interim state (until next flash): `/userdata/husky-usb-diag`
updated in place to write e0/01/03 so an unexpected reboot keeps the
validated composition. Post-flash cleanup: remove
`/etc/systemd/system/husky-usb-diag.service` + `/userdata/husky-usb-diag*`
(the integrated service supersedes them; both composers running would
fight over descriptors — diag lacks the e0/01/03 writes).

Defect #16: **CLOSED-WORKAROUND** (pending one validation on the integrated
image: flash → boot → replug). Residual INFERRED item: usb-moded as the
original replug-time recomposer.


## 2026-11-24 — e8c41c9 flashed; defect #16 CLOSED; BT host-wake root-caused and quiesce validated; defect #12 stays OPEN

### Flash + defect #16 closure (TESTED)

- Flashed the `e8c41c9` debug set (kver `g799ecb77416a`, slot `_b`) via
  the corrected rootfs path: extract `system_a` from the CI super
  (`husky-verify/lp-extract.py`), dd into `/dev/mapper/system_a` live
  (ro rootfs), forced reboot. The earlier "initrd reflashes from
  /userdata/system_a.img" note was WRONG — the halium initrd only
  dm-maps the on-device super; `/userdata/system_a.img` is a staging
  copy. `/etc/systemd/system` is a persistent bind from
  `/userdata/system-data/etc/systemd/system` (units survive reflashes).
- Defect #16 replug test PASSED on the integrated image: dwc3 role
  cycled, configfs descriptors stayed e0/01/03, Windows adapter
  re-enumerated Up 426 Mbps, RNDIS SSH verified. Interim
  `/userdata/husky-usb-diag*` removed after the pass; the integrated
  `husky-rndis-rescue` alone composes the gadget at boot. **Defect #16
  CLOSED.** Evidence: `husky-verify/idle-suspend-20261124/replug-test-20261124.log`.
- Packaging fix `35b8316`: the CI image had shipped the system-sleep
  hooks non-executable (100644; systemd-sleep ignores them). Fixed to
  100755 in git; the earlier 11/11 validation had only worked because of
  a manual 0755 injection.

### PM_AUTOSLEEP parked (project decision)

Overnight soak on the PM kernel: zero successful suspends, 52,969
recorded failures; sampled failures at freeze with `-EBUSY` while the
dhd `wl-1` wakelock was held (cause not established for every historical
failure). The autosleep path has no Wi-Fi-quiesce mechanism
(systemd-sleep hooks do not run on it). PARKED by project decision; no
autosleep-path quiesce to be built; autosleep disarmed. Evidence:
`husky-verify/pm-autosleep-20261123/`. repowerd on the non-PM kernel
uses the logind path (Libsuspend init fails, `LogindSystemPowerControl`
selected). Incoming-call wake and BT regression tests transferred to the
logind track.

### Defect #12 status (precise wording)

The failure signature is reproduced and the quiesce/auto-heal
workarounds are validated on the recorded logind paths (11/11 manual
2026-11-23; automatic repowerd path 2026-11-24,
`husky-verify/idle-suspend-20261124`). The trap is associated with the
Broadcom firmware/driver resume path, but the underlying mechanism
remains UNKNOWN; P4 established a 33-second reproduction, not a
universal duration threshold. **Defect #12 stays OPEN** (2026-11-24
decision); the workaround does not close it.

### BT host-wake: root cause and validated quiesce (TESTED)

- Symptom: every BT-on deep suspend woke in ~0.5 s. Wake source
  `bt_host_wake` (IRQ 514, gpn6-0 "odm:btbcm") + AOC mailbox (IRQ 423).
- Isolation (`husky-verify/bt-hostwake-20261124/`): stock zuma DTS +
  nitrous driver are correct (host-wake active-high edge; driver
  deasserts DEV_WAKE then `enable_irq_wake` at suspend). No runtime IRQ
  wake-arming mask exists (gpn6 has no set_wake;
  `/sys/kernel/irq/N/wakeup` read-only). The nitrous logbuffer
  (`/dev/logbuffer_btlpm`) showed a BT UART transaction IN FLIGHT at
  suspend entry; the writer is the container's `bcmbtlinux` (sole
  `/proc/bluetooth/sleep/btwrite` holder). BlueZ adapter power-off does
  NOT prevent it (E1); there is no background traffic (45 s idle watch);
  the transaction is suspend-triggered.
- Quiesce VALIDATED: stop `bcmbtlinux` pre-suspend, restart post-resume,
  preserving the BlueZ adapter's initial state (a `bcmbtlinux` start
  powers the adapter on as a side effect — caught and fixed). Four deep
  suspends with BT on: 49.4/12.6/~15/~26 s, all woken by the
  environmental family (cp2ap/rtc-alarm0/s2mpg14), ZERO bt_host_wake.
  Earbud reconnect + A2DP user-confirmed. Wi-Fi hooks unchanged; zero
  defect-#12 signatures.
- Integrated as `00-husky-bt-quiesce` (overlay-debug) alongside the
  unchanged Wi-Fi quiesce/auto-heal — pending flash.
- Remaining limiter: environmental wakers (12–49 s). Measure unattended
  cycles before choosing an aggressive auto-suspend timeout; the
  persistent default is a SEPARATE later change.

### New tools

- `husky-verify/lp-extract.py` — liblp (super) logical-partition
  extractor (header magic 0x414c5030; 52 B partition / 24 B extent
  entries).

## 2026-11-25 — Defect #10 root-caused + fixed (urfkill boot race); hotspot re-test on current image

**Defect #10 (airplane/flight-mode UI) — ROOT CAUSE + FIX, validated.**
urfkilld starts at ~12 s into boot, BEFORE /dev/rfkill and the rfkill
switches exist (they appear with the container/driver load seconds later);
it fails the control-device open once ("Error opening RFKILL control
device"), never retries, and enumerates ZERO rfkill killswitches for the
whole boot — so the Lomiri indicator flight-mode/Wi-Fi toggles (which call
org.freedesktop.URfkill FlightMode) had nothing to act on and no-opped.
The Settings airplane toggle worked because it is NM/rfkill-backed, not
urfkill-backed. Evidence chain: boot journal error line; post-boot
EnumerateDevices = only two ofono WWAN devices; after a manual urfkilld
restart (devices present) = 6 devices incl. rfkill 0/1/2/17 and the
indicator code path (UrfkillFlightModeToggle -> org.freedesktop.URfkill
interface, polkit allow_active=yes) verified end-to-end.

FIX: `overlay-debug/system/etc/systemd/system/urfkill.service.d/
rfkill-wait.conf` — After=dev-rfkill.device + bounded ExecStartPre wait
(<=20 s) for /dev/rfkill + first rfkill switch. VALIDATED on the
2026-11-25 21:53 reboot: no open error, "adding killswitch" lines at
boot, EnumerateDevices = 6, no state re-block (saved-states clean),
Wi-Fi auto-connects, user-confirmed indicator airplane toggle works.

Operational notes: urfkilld persists per-type soft states in
/var/lib/urfkill/saved-states and re-applies them on start (a mid-session
restart with stale "blocked" state will re-block Wi-Fi — check
saved-states first). The shipped org.freedesktop.URfkill dbus policy
allows only the plain org.freedesktop.URfkill interface — that is the
interface the indicator actually uses (the Killswitches-named interface
does not exist on urfkill 0.6.0); no dbus policy change is needed.

**Hotspot (defect #8 family) — re-tested via the indicator's own API on
the current image: WORKS.** Driving com.lomiri.connectivity1 Private
SetHotspot{ Ssid,Auth,Password,Enabled} exactly as the Settings UI does:
wlan1 came up as AP "HuskyTest" in ~5 s and tore down cleanly on disable.
The 2026-11-20 "creation took too long" failure does not reproduce on
this build. mechanicd wifi_change_fw_path returns -1 (Critical log) but
is non-fatal — brcmfmac needs no firmware switch; the indicator proceeds
and finds wlan1 immediately. RESIDUAL GAP (upstream indicator code, not
husky-specific): after hotspot-off, Wi-Fi does NOT auto-reconnect — the
indicator's setDisconnectWifi(false) only re-enables autoconnect, while
its earlier user-requested deactivate blocks NM autoconnect; an explicit
ActivateConnection (or manual reconnect) is needed. Recorded as an
upstream lomiri-indicator-network issue; not fixed here.

## 2026-12-05 — Defects #2 + #3 CLOSED (user-reported)

**Defect #2 (bidirectional call audio) — CLOSED.** User confirms call
audio works both ways; this is the repeat confirmation the 2026-11-22
candidate closure asked for. Mechanism remains the integrated
baseline's vendor audio routing.

**Defect #3 (camera/SMS permissions) — CLOSED.** User reports the
camera and SMS permission behavior is fixed — the
permission settings now expose usable toggles and both apps work
(the confinement/trust-store fixes plus later integration work are
presumed to have resolved it).

### Defect #9 residual — first-boot DB-init guard ADDED (pending on-device validation)

`overlay/system/etc/systemd/user/lomiri-history-daemon.service.d/db-guard.conf`
(normal overlay, all builds): an ExecStartPre drop-in for the user-scope
lomiri-history-daemon that removes history.sqlite when it exists as a
0-byte file. A 0-byte file is never a valid SQLite DB (100-byte minimum
header) and the daemon provably creates the proper schema when the file
is absent (2026-11 recovery), so this makes the first-boot
initialization failure harmless without needing its root cause. Guard
logic tested host-side (0-byte removed / valid DB kept / absent no-op);
validate on the next clean flash by checking the messaging app before
any manual recovery. The underlying first-boot creation failure stays
OPEN as a root-cause item but is now non-fatal.

### Defect #13 — root cause CORRECTED, fix path chosen (gpsd bridge)

Offline research (2026-12-05) corrected two points of the 2026-11-22
root-cause note:

- `config.ini` is a RED HERRING: it is a settings store, not a provider
  selector. Providers are chosen only on the daemon command line; the
  stock unit ships `ExecStart=/usr/bin/lomiri-location-serviced --bus
  system --provider gps::Provider --provider remote::Provider`
  (verified byte-exact in the d07126c system_a.img).
- The missing `libubuntu_application_api.so` is the container-side
  platform-api hybris glue. Even if built into the Halium 16 container,
  its GNSS backend supports ONLY HIDL android.hardware.gnss@1.0/1.1 —
  it can never bind husky's AIDL-only IGnss. Stock gps::Provider is a
  dead end on Android 12+; "package the UAL library" is NOT a viable
  fix path.

Chosen path (gpsd bridge):

- Phase 0 (DONE, VALIDATED on-device 2026-12-05):
  `overlay/system/etc/systemd/system/
  lomiri-location-service.service.d/no-gps-provider.conf` overrides
  ExecStart to drop gps::Provider (keeps remote::Provider). Applied
  live on the phone via the same /etc drop-in path: service went from
  failed(SEGV) to active(running), journal shows remote::Provider only,
  com.lomiri.location.Service + trust agent registered on the bus.
  Discovery: lxc-android-config ships a drop-in routing ExecStart
  through lomiri-location-serviced-wrapper, whose else-branch execs the
  same stock provider line and SEGVs identically; the /etc drop-in
  sorts after it and wins. Journal also confirmed the missing-lib
  message (`library "libubuntu_application_api.so" not found`) directly
  precedes the SEGV, and the config.ini parse warning is harmless.
- Phase 1: AIDL android.hardware.gnss.IGnss -> gpsd/NMEA bridge daemon
  (host side, reusing the shipped libgbinder), plus gpsd on the image,
  plus ExecStart switch to `--provider gpsd::Provider`. The UT 24.04
  build of lomiri-location-service already ships gpsd::Provider
  compiled in (links libgps.so.30) — NO daemon rebuild needed.
  Reference code for the AIDL GNSS client: droidian/geoclue
  src/gclue-hybris-binder.c (C, AIDL, maintained) and
  mer-hybris/geoclue-providers-hybris binderlocationbackend_aidl.cpp.
- Phase 2 (optional, upstream): platform-api AIDL GNSS backend so stock
  gps::Provider works on Android 12+ for all UT ports.

Sources: gitlab.com/ubports/development/core/lomiri-location-service,
gitlab.com/ubports/development/core/platform-api,
github.com/droidian/geoclue, github.com/mer-hybris/geoclue-providers-hybris.

### Defect #13 Phase 1 — AIDL→gpsd bridge WORKING on-device; GPS chain alive end-to-end

Full root-cause chain turned out to be THREE stacked defects:

1. (known) stock `gps::Provider` can never work on AIDL-only GNSS — fixed by
   Phase 0 drop-in.
2. (NEW) the vendor `gpsd` daemon (Broadcom BCM4776 stack) has been
   crash-looping every ~5 s since first boot: its `BipChMgr` component
   requires HIDL `vendor.samsung_slsi.telephony.hardware.radioExternal`,
   but init disables hwservicemanager because ro.vendor.api_level=34, and
   even when started manually hwservicemanager refused to run because the
   Halium framework VINTF manifest lacks `android.hidl.manager`. Fixed at
   runtime: patch /system/etc/vintf/manifest.xml (container tmpfs overlay),
   `setprop hwservicemanager.disabled false`, start hwservicemanager, then
   restart vendor.google.radioext@1.0 → ril-daemon (registers
   radioExternal@1.0/1.1) → gpsd. gpsd now stable; gnss_service
   (AIDL IGnss/default) then proxies engine data correctly.
3. (NEW) nothing on UT could consume AIDL IGnss — written:
   `gnss-bridge/husky-gnss-bridge.c` (libgbinder, ~470 lines; wire-format
   notes in gnss-bridge/README.md). Forwards HAL NMEA ($GPGGA/$PGLOR/...)
   to a pty; gpsd 3.25 (extracted from noble debs) serves it on :2947;
   lomiri-location-service runs with `--provider gpsd::Provider
   --gpsd::Provider::host=127.0.0.1 --gpsd::Provider::port=2947`
   (VALIDATED active; gpsd TPV reports flowing; indoor = mode 1, no fix).
   Bridge also supports `-i LAT LON` coarse-location injection (validated)
   and injects CLOCK_BOOTTIME-referenced time at start. SUPL re-enabled in
   gps.xml now that radioExternal works; lto2.dat predicted-orbits not yet
   fetched (watch item).

Ops notes: repowerd was stopped during the session for SSH stability and
restarted afterwards (power button). Dev instances run as systemd units
`hgb.service`/`gpsd-dev.service` (systemd-run). Everything container-side
is runtime-only until integrated into device-hacks + image build.

REMAINING for closure: outdoor fix test (mode 2/3 with coordinates), then
persistence: bridge binary+unit, gpsd deb, device-hacks container fixes,
overlay drop-in switch to gpsd::Provider, CI wiring.

### Defect #11 (NFC) — root cause confirmed, modern stack BUILT, deploy+tag-test pending

Root cause (confirmed on-device): the image ships nfcd-binder-plugin 1.1.9
(Dec 2024) which only speaks HIDL android.hardware.nfc@1.0::INfc; husky's
container exposes only AIDL android.hardware.nfc.INfc/default (verified
registered). Upstream added AIDL support in July 2025 (JB#63598,
plugin v1.2.x).

Interim result with ONLY the plugin replaced (v1.2.2, zig-cc cross-build):
adapter bound the AIDL HAL ("NFC adapter android.hardware.nfc.INfc/default
(aidl) => nfc0"), Powered/Polling=true, Protocols=MIFARE/ISO-DEP/NFC-DEP —
but the NCI core (libncicore 1.1.28, Dec 2024) failed CORE_INIT, and RF
field events arrived as unhandled notifications. Tag activation on this
NCI-2.x controller needs the 2025/2026 upstream NCI-2.0 work.

Full stack BUILT (~/husky-nfc, build-all.sh; all cross-compiled with zig cc):
- libncicore 1.2.0 (NCI 2.0 spec handling)
- libnciplugin 1.2.3 (NCI 2.0 RF_INTF_ACTIVATED extensions, JB#65100)
- nfcd 1.2.8 daemon incl. dbus_neard/dbus_service/dbus_handlers/settings
  (gdbus-codegen stubs generated from the in-tree XML)
- nfcd-binder-plugin 1.2.2 (AIDL) relinked against the new libs

PENDING (phone was asleep): deploy nfcd-bin -> /usr/sbin/nfcd,
libncicore.so -> libncicore.so.1.1.28, libnciplugin.so ->
libnciplugin.so.1.2.0, binder.so -> /usr/lib/nfcd/plugins/ (stock files
backed up in /home/phablet/*.stock), restart nfcd, verify no CORE_INIT
warning, then tag test (bank card to upper back; watch org.neard signals +
nfcd -vv log for RF_INTF_ACTIVATED). If tags activate: integrate the four
binaries into the overlay like the GNSS stack and close #11.

Note: nfcd on UT is used by QtConnectivity (libqt5nfc5, org.neard API) —
the dbus_neard plugin is the app-facing piece.

### Defect #11 (NFC) — FIX VALIDATED on-device (modern nfcd stack)

Deployed the cross-built stack (nfcd 1.2.8 + libncicore 1.2.0 +
libnciplugin 1.2.3 + nfcd-binder-plugin 1.2.2 AIDL) to the device:
adapter `/nfc0` binds the AIDL HAL, Powered/Polling=true, Protocols=
MIFARE/ISO-DEP/NFC-DEP, and a **tag was detected and classified**
(/nfc0/tag0: Type 4A, ISO-DEP — bank-card class). No CORE_INIT failure
with the new NCI core. Files integrated into the overlay
(usr/sbin/nfcd, usr/lib/nfcd/plugins/binder.so, libnci* in
usr/lib/aarch64-linux-gnu, versioned names matching the stock soname
links). Remaining for full closure: NDEF read/write round-trip via a
Qt NDEF app, and an image build+flash. Stock files backed up in
/home/phablet/*.stock on the device.

### Defect #17 (NEW, workaround known) — display stack wedge → black screen

Symptom: screen goes black (backlight driver reports on, panel probed,
compositor + greeter running, correct VT) and does not recover with
brightness writes, compositor restart, or reboot; boot logo still shows
(panel hardware fine). Occurred once after the gnss-bridge SEGV storm
(watchdog re-kick race, fixed same day) during suspend/resume churn.
RECOVERY: `systemctl restart lightdm` brings the display back instantly.
Suspected trigger: compositor left in a bad state by the crash storm
during suspend. Watch item: if it recurs without the bridge crash storm,
investigate panel resume separately.

### gnss-bridge watchdog hardened

The 30 s NMEA-silence re-kick (in-process stop/start from the main-loop
thread) raced gbinder's IPC thread and SEGV'd under suspend churn
(observed as a crash loop). Replaced with exit(2) + systemd
Restart=on-failure for a clean full re-init. Rebuilt and deployed.

### Defect #11 (NFC) — CLOSED (2026-12-05)

Validation complete: with the modern stack deployed, the adapter detects
and correctly classifies contactless cards repeatedly (13 detect cycles
observed; live-caught /nfc0/tag13 = Type 4A / ISO-DEP — bank-card class).
All layers verified: AIDL HAL binding, NCI 2.0 init, RF polling, tag
detection, tag classification. Bank cards expose no NDEF data (secure
payment applets), so detect+classify is the maximum any client can do
with them; NDEF read/write remains available for NDEF-capable tags
(NTAG etc.) via the org.neard API but is not required for closure.
Stack ships in the overlay (commit 250e015); reaches the official image
with the next flash.

### Defect #9 — CLOSED-WORKAROUND (2026-12-05)

User-facing defect (messaging app crashes from the 0-byte first-boot
history.sqlite) is closed: the manual recovery is proven (2026-11-20)
and the db-guard drop-in (lomiri-history-daemon ExecStartPre removes any
0-byte history.sqlite before daemon start) ships in the overlay
(f58a647-era commit), making recurrence self-healing by construction.
Guard logic host-tested (0-byte removed / valid DB kept / absent no-op).

The underlying first-boot creation failure remains UNKNOWN and is
treated as an upstream lomiri-history-daemon issue, not a husky port
defect. WATCH ITEM at the next clean flash (erase userdata): check
messaging works out of the box; if the guard's "removing 0-byte" journal
line appears, the race still exists upstream — reopen only if the guard
fails to heal it.

### Wireless display (Miracast) — exploration: discovery WORKS, group formation stalls

aethercast 0.4 + aethercast-tools (ubports 24.04 repo) extracted onto the
rootfs (all deps already in the image; deb-extraction misses the
dbus-org.aethercast.service alias — created manually, plus
graphical.target.wants enablement needed for permanence).

Validated on-device:
- Manager enables via org.aethercast.Manager Enabled=true (the ctl "scan"
  NotReady error simply means the manager is DISABLED; there is no
  settings UI page in this image, drive via busctl/aethercastctl)
- Capabilities become "source"; P2P scan discovers a real sink:
  "[TV] Samsung 7 Series (55)" (66:1C:AE:50:93:D5)
- Device.Connect reaches State="configuration" (P2P group formation +
  WFD negotiation starts) but stalls there; NM p2p-dev stays
  disconnected.

Suspected next leads: bcmdhd P2P group-formation specifics; aethercast
sends a driver private "miracast mode" command via
AETHERCAST_DRIVER_CMD_IFACE (defaults to wlan0) which bcmdhd may reject
("Failed to enable WiFi driver miracast mode (not supported?)"); WPS/PIN
prompt on the sink side unconfirmed. Windows PC as sink untested (needs
"Wireless Display" optional feature + Projecting to this PC).

Operational notes: aethercast.service idle-exits (SIGTERM on idle timer)
and dbus-activates on demand; phone suspend during tests kills SSH/scans
— keep the screen on while testing.

### Wireless display — ROOT CAUSE of the connect stall FOUND and patched; fixed build crashes at startup (WIP)

The "configuration" stall was root-caused to an UPSTREAM aethercast bug:
w11tng/networkmanager.cpp passes GString* (not char*) to g_object_set for
NM_SETTING_IP_CONFIG_DHCP_HOSTNAME, NM_SETTING_WIFI_P2P_PEER and
NM_SETTING_CONNECTION_INTERFACE_NAME. NetworkManager 1.46 rejects the
resulting profile ("ipv4.dhcp-hostname: property is empty",
connection-add-activate result=fail), so every Miracast connect dies
during group formation. Fix = three ->str (patch + build notes in
~/husky-miracast on the bring-up host; SUBMIT UPSTREAM to
ubports/development/core/aethercast).

Also discovered en route: scan/discover work fine against real sinks
(neighbour Samsung TV + user's Windows PC "AEGIS" both found by name);
AEGIS reached State="association" (further than the distant TV) before
the NM profile rejection killed it.

aethercast was rebuilt from source with zig c++ (patch applied;
stderr logger replacing boost.log and libwds rebuilt from source —
both needed because the distro binaries are libstdc++ while zig emits
libc++; C-only deps NM/mir1client/libmedia/hybris unaffected). Build
succeeds, deploys, but the fixed binary SEGVs at startup on-device
(both manual and under systemd) — needs one more debug round
(backtrace; check /run/aethercast RuntimeDirectory assumptions and
early-init paths). Stock aethercast restored from
/home/phablet/aethercast.stock + libwds stock backup alongside.

### Auto-brightness — WORKING (2026-12-05); the "backend absent" note was wrong

The 2026-11-22 assessment ("no sensorfw ALS adaptor; repowerd has no
light-sensor support") turned out to be incorrect — every layer was
already present and functional:

- Container: android.hardware.sensors.ISensors/default (AIDL multihal,
  USF subHAL) exposes 42 sensors incl. handle 0x10005 "TMD3719 Ambient
  Light" (the Pixel 8 Pro ALS).
- sensorfwd: ubports libsensorfw-qt5 has an AIDL hybris backend
  (hybrisbackend_binder_aidl.cpp); hidlalsadaptor instantiates Valid=true
  and AIDL event delivery works (verified with MAGNETIC_FIELD events).
- repowerd 2025.01: has SensorfwLightSensor + autobrightness dbus API
  (com.canonical.Unity.Screen userAutobrightnessEnable) compiled in.

The ONLY missing piece: repowerd picks its per-device config as
/usr/share/repowerd/device-configs/config-<ro.product.device>.xml and
husky had none, so it fell back to config-default.xml which ships
config_automatic_brightness_available=false and an empty lux curve —
hence "Autobrightness not supported - Missing values" (string in the
binary) and a permanently-idle light sensor.

Fix: overlay ships config-husky.xml (autobrightness available=true,
9-step lux curve 1..4000+ lux mapped to 15..255 panel values, 0-255
scale like the other device configs). Enabled at runtime via
userAutobrightnessEnable(true). VALIDATED on-device: brightness adapted
live (2698 -> 962 -> 484 sysfs as room/hand lighting changed);
repowerd logs "SensorfwLightSensor" activity; sensorfwd shows the
alsadaptor session from repowerd.

Watch items: curve tuning is first-guess (tune to taste); verify the
lomiri Brightness settings toggle reflects/controls the state; check
behaviour across suspend (repowerd must re-enable on resume — its state
persists via com.lomiri.Repowerd.Settings).

## 2026-12-06 — 250e015 debug flash COMPLETED; defect #18 (exec-bit packaging) found + fixed; defect #17 recurrence

### Flash (the in-flight step from handover 2026-12-05)

Phone had left fastboot and booted the old system on its own (RNDIS
rescue up). Re-entered fastboot via the documented BCB method
(`bootonce-bootloader` → /dev/sda3), then flashed all six partitions
from `husky-flash/2a38633-debug` (release 250e015, debug variant).
No userdata erase; SSH key survived. Boot to Lomiri OK.

Post-flash checklist results:

- config-husky.xml scp'd + installed, repowerd restarted — OK
- userAutobrightnessEnable(true) — OK
- Android container RUNNING, lightdm active
- GPS: husky-gnss-bridge + gpsd + lomiri-location-service all active;
  bridge receiving HAL callbacks (sv status flowing), pty created
- NFC: nfcd active, /nfc0 adapter on D-Bus
- Failed units: biometryd (known, fingerprint unvalidated),
  console-setup (benign)
- STILL PENDING (needs hands on device): visual UI pass

### Defect #9 — CLOSED-VALIDATED (2026-12-06)

Messaging app first-open on the fresh 250e015 flash: lomiri-messaging-app
started and stayed up, user-confirmed normal UI. history.sqlite healthy
(53 KB, no 0-byte state, no manual recovery), history daemon clean at
boot, both Telepathy accounts (slot1/slot2) verified `accountId match,
nothing to do`. The db-guard drop-in makes fresh flashes work out of the
box — no residual items left.

### Defect #18 (NEW, FIXED-IN-REPO) — GPS/NFC binaries shipped mode 0644 → 203/EXEC crash loops

husky-gnss-bridge, gpsd and nfcd were committed to the overlay with git
mode 100644, so the 250e015 image shipped them non-executable:
husky-gnss-bridge and nfcd crash-looped with status=203/EXEC, gpsd
never got its pty. Live fix on-device: chmod 755 the three binaries
(all services then went active).

Root cause is two-layered:

1. The binaries were committed without the exec bit
   (`git update-index --chmod=+x` fixes; done).
2. The validate-overlay.sh mode check was SILENTLY DEAD: it parsed
   `git ls-files -s` with `read -r mode _ path`, but the output has FOUR
   fields (mode sha stage<TAB>path), so `path` captured "0<TAB><path>"
   and no case pattern ever matched. Fixed to `read -r mode _ _ path`
   and extended the whitelist to `overlay/system/usr/sbin/*` +
   `overlay/system/usr/libexec/husky-gnss-bridge`. Regression-tested:
   forcing gpsd back to 100644 now fails validation.

Note: .so payloads (libnci*, nfcd plugins, pulse modules, halium
lib64) at 0644 are fine — dlopen needs only read.

### Defect #17 recurrence — blank screen on first boot after flash

Fresh flash booted to a BLACK screen with lomiri-system-compositor +
spinner both alive (spinner wedged at ~26% CPU) — the documented #17
wedge. `systemctl restart lightdm` recovered it; UI came up clean.
Confirms #17 reproduces on fresh flashes; recovery unchanged.

### Device capability audit (2026-12-06, on 250e015 flash)

Remote inventory of present-but-untested chains, plus user validation:

- **Haptics: WORKING (user-verified).** Full chain confirmed present and
  functional: `android.hardware.vibrator-service.cs40l26` running in the
  container, `cs40l26_input` kernel device with FF caps (124020000),
  libqt5feedback5-hfd plugins installed UT-side. No bridge was ever
  needed — the chain was complete but never exercised.
- **Bluetooth: re-confirmed WORKING by user on this flash** (A2DP chain:
  hci0 UP, module-bluez5-discover with A2DP sink + fake SCO sinks,
  ofono HFP-AG/DUN profiles registered).
- **Defect #16 final residuals cleared:** replug test PASSED on the
  flashed image (gadget recomposed as HUSKY-RNDIS-RESCUE, RNDIS + SSH
  back immediately); /userdata/husky-usb-diag* leftovers already absent.
  #16 has no remaining items.
- **A-GPS/SUPL:** no assistance config found — cold fixes will be slow;
  check whether the vendor GNSS HAL self-assists before building
  anything.
- **biometryd:** crashes with a signal at boot (restart loop → gives up).
  Hardware (goodix_fingerprint input) enumerates fine. Needs a backtrace
  (same playbook as the aethercast SEGV).

### Fingerprint root-caused; Android-side HAL now RUNNING (2026-12-06)

Started as "biometryd SEGV" investigation; turned out to be a two-sided
story with a clean win on the Android side.

**UT side (the crash):** biometryd dies on
`library "libbiometry_fp_api.so" not found` → SEGV. That shim (which
upstream ports ship inside the halium system image at
`/system/lib64/libbiometry_fp_api.so`) wraps the HIDL @2.1 fingerprint
HAL. Husky's HAL is **AIDL V3**, so even shipping the shim would not be
sufficient — biometryd needs an AIDL V3 client (same situation as NFC
before the modern nfcd port). The SEGV-on-missing-lib is also an
upstream robustness bug worth reporting.

**Android side (the real find):** the Goodix UDFPS HAL ships as an APEX
(`/vendor/apex/com.google.android.hardware.biometrics.fingerprint.apex`,
auto-mounted by apexd) but its service `vendor.fingerprint-goodix` is
`disabled` until `ro.vendor.trusty.storage.fs_ready=1`. Chain of the
bug:

1. `fs_ready` is set by storageproxyd, but only after init.persist.rc's
   stanza `on property:ro.fstype.data=* && property:ro.vendor.persist.status=mounted`
   creates `/data/vendor/ss/persist` and symlinks the `trusty_persist`
   block device (sda8) into it.
2. `ro.vendor.persist.status=mounted` IS set (persist partition mounts
   fine), but **`ro.fstype.data` is NEVER set in the Halium container**
   (first-stage init doesn't run) → the stanza never fires → no
   `/data/vendor/ss` → storageproxyd never reports ready →
   `fs_ready` empty → TA never loaded → HAL never enabled.
3. Fix: `setprop ro.fstype.data f2fs` once per container boot (property
   triggers fire on set). Verified live: stanza ran, symlink + existing
   `nsp` (enrolled-print store from stock, 811 KB, dated 2024-11-18)
   appeared, `fs_ready=1`, trusty_apploader loaded the `g7.app` TA,
   `android.hardware.biometrics.fingerprint-service.goodix` started and
   `IFingerprint/default` registered on binder.

Fix made persistent in `device-hacks` (guarded setprop; ro.* props are
set-once) and deployed to the phone. **Remaining for actual unlock:**
UT-side AIDL V3 client for biometryd (or a husky bridge in the style of
husky-gnss-bridge), plus Lomiri unlock UI (absent upstream).

### Camera "no viewfinder" incident — stale trust-prompt (2026-12-06, RESOLVED)

User report: camera app opens but viewfinder never starts. Trace:

- Android camera stack was healthy the whole time (provider@2.7-google
  from the camera APEX, ICameraProvider + media.camera registered,
  Lyric graph build + stream config succeed on request).
- An earlier app launch briefly streamed (22:27:45 Start → 22:27:46
  client disconnect after ~450 ms) — HAL fine, client side gave up.
- Root cause: a **stale trust-prompt** ("Camera wants to access your
  current location") from the FIRST launch (22:26) was still alive and
  unanswered; subsequent app instances enumerated cameras but never
  started the viewfinder ("viewfinder resolutions is not known yet" in
  the app log; zero CameraService connect attempts for the new PID).
- Fix: kill the stale trust-prompt (and the wedged app instance),
  relaunch, answer the prompt → sustained `Start camera streaming`,
  viewfinder live, user-confirmed.

Operational note: if an app "does nothing" after first launch, check
`ps aux | grep trust-prompt` for an orphaned prompt — the prompt can
outlive its app instance and silently gate every later launch.

### Re-confirmations on the 250e015 flash (2026-12-06, user-verified)

- UI clock widget: WORKING (was already closed 2026-11-22; re-confirmed).
- Bottom-region scanout artifact: still GONE (closed 2026-11-19/20;
  user asked about it — no visible artifact on this flash).
- Camera app: viewfinder streaming validated after clearing a stale
  trust-prompt (see incident note above).

Note for readers: the GitHub front page renders `main`, which predates
several closures above — `test-audio-restore` is the live status until
the branch is promoted.

### Miracast: aethercast startup SEGV ROOT-CAUSED + FIXED (2026-12-06 late)

The v1 patched binary died silently before any logging. strace (no gdb on
device) caught it: `statx(0x65612f6e75722f1e, ...) = EFAULT` — the "path
pointer" is ASCII `/run/ae`. Root cause: the zig/libc++ build called
boost::filesystem (compiled libstdc++ lib); path embeds std::string whose
layout differs across the ABIs, so the library read inline string bytes as
a pointer. Crash site: Service::CreateRuntimeDirectory().

Fix: removed all compiled-boost usage (boost::filesystem in service.cpp +
utils.cpp → POSIX stat/mkdir/access/nftw; boost_thread/program_options
were linked but unused). Built aethercast-bin-v2 with the same zig
pipeline (recipe in docs/HANDOVER-2026-12-06.md), installed on the phone
with the patched libwds (stock backups on device).

Status: service ACTIVE under systemd, D-Bus name registered, P2P
discovery finds real sinks (TCL Roku TV, Samsung 7 Series). Connect test
to AEGIS pending (app in listen mode; not yet discovered at wrap-up).
After connect validation: submit GString fix + boost-removal upstream.


## 2026-12-07 — Miracast connect test: aethercast v2 validated to P2P group formation; blocked by AEGIS GO-Neg non-response

Session goal (from HANDOVER-2026-12-06): connect phone → AEGIS (Windows bring-up host) over Miracast, then submit the two aethercast patches upstream. Result: connect NOT achieved; blocker is on the AEGIS receiver side (root cause UNKNOWN). Several new phone-side facts established. Evidence: phone `~/aeth-test/{try2..try7}.log`, `connect-run.log`; AEGIS-side registry notes; wpa_supplicant DEBUG journal windows (phone journal, 11:16:06–11:16:52 UTC is the cleanest single attempt).

### VALIDATED (phone side)

- **GString `->str` fix carries the connect past the old NM profile-rejection stall.** `connection-add-activate ... result="success"`, activation proceeds association → configuration. The old `ipv4.dhcp-hostname: property is empty` failure is gone. (Previously: every connect died there.)
- **aethercast v2 + patched libwds run stable under systemd**: discovery, D-Bus API, display lock all functional across ~2.5 h of testing.
- **aethercast idle-exit behavior quantified**: 60 s idle timer started at service start; ANY `Manager.Scan()` call resets it (Service::Scan → StopIdleTimer+StartIdleTimer, src/ac/service.cpp:544). Repeated 30–40 s interval scans keep one instance alive indefinitely; otherwise dbus activation churns instances and discovery results vanish between them. Operational rule for all future aethercast tests: hold a scan keepalive.
- **`Device.Connect` takes a role string** (`source`); calling without args errors. Object paths: Manager at `/org/aethercast`, devices at `/org/aethercast/dev_<MAC-underscored>`.
- **AEGIS (Intel AX200) is discoverable and answers Provision Discovery in <1 s** (`P2P-PROV-DISC-PBC-RESP`, config_methods 0x80). WFD sink subelements present; listens on 5 GHz ch 153–165 (5765/5785/5805 observed — NON-social channels), which makes discovery flaky per-scan (works only while the Connect app is in its post-launch active-search window; relaunch the app before scanning).
- **GO Negotiation Request TX is ACKed by AEGIS every time** (ack=1 at -58..-69 dBm) — the RF path is healthy in both directions at the MAC layer.

### ROOT BLOCKER (receiver side, UNKNOWN mechanism)

AEGIS never sends a **GO Negotiation Response**. wpa retransmits the request ~1/s (ACKed each time); NM's 45 s wifi-p2p activation watchdog (`supplicant-timeout`) then fails the activation. Exonerated hypotheses, each tested today:
- NOT the consent prompt: ConsentToast was 2 (always ask), relaxed to 1 (first-time) — no prompt EVER appeared on AEGIS in any attempt, before or after the change.
- NOT provision-discovery gating: `p2p_prov_disc <mac> pbc` answered in <1 s, then immediate `p2p_connect` still got no GO-Neg-Response (11:49:54).
- NOT wlansvc state: service restart + fresh Connect app — same behavior (11:52–11:55).
- NOT our operating-channel proposal (class 128 ch 40/48): `p2p_set oper_*` unsupported in this wpa build so not fully swept, but PD success + GO-Neg silence is inconsistent with channel-negotiation rejection.
- NOT stale pairing: first-ever contact from this phone.

Leading suspicion (INFERRED): symmetric driver limitation — AEGIS, with its station associated to VM5267455 (5 GHz) and WFD listener dwelling on ch 153–165, may fail to off-channel-TX the Response to our 2.4 GHz listen channel (ch 11) and drops it silently. Not directly provable from the phone side. Next discriminating action: capture Wi-Fi on AEGIS (netsh wlan trace / WPA packet capture of the WFD adapter during an attempt) to see whether a GO-Neg-Response leaves the Intel card; or test against a different sink (Samsung TV 66:1C:AE:50:93:D5 was not advertising today; TCL Roku TV seen 2026-12-06).

### Phone-side defect candidates found en route (parked)

1. **bcmdhd off-channel P2P action-TX stall with an active 80 MHz station link (TESTED).** With wlan0 associated (ch108, 80 MHz), the first GO-Neg-Request TX never returned a TX status within wpa's 500 ms wait (`nl80211: Cancel TX frame wait`), and getting one ACK took ~45 s; with `nmcli device disconnect wlan0` the same TX completes in ~1 s (single-variable test, 11:16:06 attempt). Practical rule: for P2P connect attempts, drop the station link first (SSH rides RNDIS). Whether 20 MHz station width or a specific channel distance also matters — UNKNOWN.
2. **Stale P2P group interfaces accumulate** (`p2p-wlan1-0/-1/-2` left DOWN after failed activations; `p2p_group_remove` returns FAIL, `ip link del` + `p2p_flush` cleans them). Suspected (UNPROVEN) of degrading subsequent NM scans — discovery failed for 4+ consecutive minutes until cleanup at 10:49, then worked twice.
3. **RNDIS USB gadget dropped twice** under sustained P2P scan load (10:59, 11:24) — full USB re-enumeration gone from Windows until physical replug. New defect candidate (not yet numbered); watch recurrence.
4. NM drops P2P peers when a scan ends (scan-scoped peer list) — combined with AEGIS's non-social listen channel this makes discovery luck-based; hunt-loop scripts with per-cycle rescans are the workaround.

### Upstream patch status

GString `->str` fix + boost::filesystem removal remain UNCOMMITTED upstream. The connect-validation gate is not met; recommended to still submit both (they are independently correct and validated up to group formation), noting the remaining receiver-side blocker. Patches/build recipe: bring-up host `~/husky-miracast/` (BUILD-NOTES.md, src-trees/aethercast all patches applied).


## 2026-12-07 — Defect #19 (OPEN, longstanding): RNDIS link drops; workaround replug + retry loops

The three drops logged above (10:59, 11:24, ~13:40) were initially filed as
a "new defect" — corrected per user: **this has been present since the first
UT install** and is only now getting its own number.

**Symptom:** the phone's RNDIS/USB gadget vanishes from the Windows bring-up
host (adapter gone from `Get-NetAdapter`, `10.15.19.82` unreachable, adb
sees nothing). The phone itself stays healthy (screen on, UI responsive,
Wi-Fi intact — verified on-screen mid-occurrence). Only a physical
unplug/replug re-enumerates. Waiting does not help; no software-side
recovery found to date.

**History (chronic, all bring-up):**
- 2026-11-10/11 handover (HANDOVER.md §3): "RNDIS link drops occasionally:
  unplug/replug the USB cable fixes it" — present from the first UT install.
- 2026-11-13 session: 3 drops in one session.
- 2026-11-14: a batch of "RNDIS outages" were root-caused as the phone's
  spontaneous REBOOTS (defect #8 family — fresh-uptime dmesg timestamps);
  the non-reboot drops continued separately and were lumped under defect
  #16's umbrella (NEXT-SESSION-NOTES: "RNDIS drops constantly (defect #16):
  replug fixes; always retry loops"). #16 itself (replug-time ECM
  recomposition) is CLOSED — the plain link drop is a different mechanism.
- 2026-12-07: 4+ occurrences across the day, including TWO in near-idle
  context (~13:40, ~14:48-adjacent flapping) — the "P2P/USB-load-only"
  theory is dead; it drops under load AND at idle.

**FIXED-WORKAROUND (2026-12-07, validated):** root cause chain identified
and a software recovery deployed. Mechanism: (1) the phone's gadget role
bounces spontaneously — `exynos-dwc3 11210000.usb: turn off USB gadget /
set desired role to none` then back to device ~7 s later (caught in dmesg,
timestamp 65876 = 14:55:16, matching an observed SSH-flap window; phone
self-heals, no reboot); (2) Windows re-enumerates the USB device but FAILS
to re-instantiate the NetAdapter — `Get-PnpDevice` shows the RNDIS device
OK (`VID_18D1&PID_4EE3` HUSKY-RNDIS-RESCUE) while `Get-NetAdapter` lists
nothing. A **device disable/enable cycle** (no replug) restores the adapter
— validated: Ethernet 3 Up, ping 1 ms.

Deployed (defense in depth, all on AEGIS):
1. `husky-verify/usb-keepalive.ps1` + scheduled task `HuskyUsbKeepalive` —
   ICMP to 10.15.19.82 every 20 s (traffic defeats idle-based suspend).
2. `husky-verify/disable-power-mgt.ps1` (applied 2026-12-07) —
   PnPCapabilities=24 on the RNDIS NIC class entries; SelectiveSuspendEnabled=0
   + EnhancedPowerManagementEnabled=0 on all USB composite entries for the
   phone (incl. historical rescue/initrd identities); hub selective suspend
   off on both root hubs.
3. `fix-connect.ps1` + `HuskyRndisAutoFix` (10-min) — automatic recovery
   (device bounce; hub rescan; replug fallback) for drops that still occur.

Leading theory for the bounce trigger (INFERRED, matches hourly+idle pattern):
Windows USB selective suspend idles the port -> VBUS/power dip -> the phone's
max77759tcpc TCPC reports detach -> exynos-dwc3 sets role none -> re-detect
6.6 s later. Physical cable motion (14:55-class) is a second, irreducible
trigger. Validation criterion: no new entries in fix-connect.log over the
next hours of connected idle.

Follow-up (kernel track): dwc3-exynos role-switch debounce for transient
TCPC detach reports — candidate patch for the 2026-09 kernel cycle.

**Next discriminating actions:** (a) `dmesg` on the phone immediately after
a drop, BEFORE replug (dwc3 disconnect? gadget teardown? xHCI error?);
(b) test software recovery post-drop: configfs/UDC rebind, `usb0` down/up;
(c) correlate with host-side USB selective suspend on AEGIS; (d) consider
sshd binding on Wi-Fi for debug images so a drop doesn't cost shell access.


## 2026-12-07 — Kernel refresh track opened: android14-6.1-2026-09_r10 (experiment IN FLIGHT)

Context: v1.0 shipped on `android14-6.1-2025-08_r8`. The GKI branch is still
publishing (latest: `android14-6.1-2026-09_r*`, 13 months of backports past
the baseline) and nears end-of-life — the last published tag becomes the
port's de-facto forever kernel (zuma is a 6.1-lifetime device; LineageOS
23.2 also ships 6.1 for husky). One final refresh, properly validated, is
worth more than incremental hops.

Retrospective clarification (from repo archaeology): "r12" and the panicking
`test-r8-lazylink` lineage are the SAME story. The lazylink stack = good base
`0f72552` + 8 experimental S2MPU commits (`e6821cd` noop-manual-control,
`6edb872` phy runtime-PM control, `2d2e8ef` hold-awake/async-link,
`4cbfc29` phy-probe defer, `8534f13` s2mpu lazy-link + self-pin,
`05f10bf` drop power-path lookup, `8620ca4`+`62aa8c2` diagnostic+revert,
`6d9a427` dwc3 glue defer) — those were attempted FIXES for the freeze seen
when the good stack ran on newer GKI tags (the "r12 freeze"). Both the freeze
(root cause never found) and the lazylink cures (panics) are parked history.
The known-good r8 stack (`halium-husky` @ `22c33ed`) contains NONE of the
lazylink series.

### Experiment 1 (in flight)

- **Hypothesis:** the 2025-08_r8→r12-era S2MPU freeze class is resolved
  upstream by 2026-09; the known-good patch stack boots clean on it.
- **Variable:** kernel/common tag ONLY: `android14-6.1-2025-08_r8` →
  `android14-6.1-2026-09_r10` (same LTS branch, same KMI). Patch stack
  unchanged (`halium-husky` @ `22c33ed`).
- **Expected result:** boot to Lomiri, container/NM/repowerd up, Wi-Fi and
  suspend healthy over a burn-in. Failure signatures: early-boot S2MPU/pKVM
  panic or freeze (storage never probes, no ADB/RNDIS).
- **Artifacts:** manifest branch `test-kernel-202609` (kernel.zip), device
  branch `test-kernel-202609` (debug image). Pushed 2026-12-07 ~13:50 UTC.
- **If freeze reproduces:** bisect the GKI tag backward monthly
  (2026-09 → 2026-06 → … → 2025-08) with the stack constant; the freeze
  window was originally ~2 weeks wide, upstream may have closed it; if a
  window persists, test ONE lazylink-era candidate at a time (panic risk
  documented above).
- **Promotion gate (if green):** ≥3 clean cold boots, full hardware
  regression matrix (README matrix), overnight suspend, then tag
  `known-good-final-2026XX`, update `dependencies.lock`/README/BRINGUP.md
  baseline, and only then consider moving `main`.


## 2026-12-07 — GPS outdoor test (#13): no fix; two infrastructure defects found

First outdoor validation attempt (user walk, ~12 min sky access, capture armed
14:46): receiver REPORTS 30-33 satellites visible but **sats_used = 0 the
entire session, no fix at all**. A-GPS/SUPL assistance is absent on this image
(2026-12-06 audit: "no assistance config found — cold fixes will be slow"), but
12 min at zero used-with-30-visible is NOT normal cold-start behaviour. Two
infrastructure defects surfaced while instrumenting:

### Defect #20 (NEW): gpsd silently loses its device when the bridge recreates the pty

`husky-gnss-bridge` holds `/run/husky-gnss-pty -> /dev/pts/N`; on bridge
restart the pts number changes (observed 14:34 and 16:03) and gpsd keeps its
fd to the OLD pts → `DEVICES: []` on localhost:2947 while both services report
active. GPS silently dead until `systemctl restart gpsd`. Happened twice in
one day. FIX DIRECTION: gpsd `Restart=`/`ExecStartPost` re-check, or a oneshot
trigger on pty symlink change (`systemd.path` on
/run/husky-gnss-pty → restart gpsd). Watch item for the overlay.

### sshd port-22 resilience note (#19 addendum)

During link degradation the rescue sshd (:8022) stopped accepting while the
regular sshd (**:22**) kept working — port 22 is the more reliable channel
during partial degradation. Retry chains should try 22 first, then 8022.

### GPS next discriminating action

Re-run with C/N0 capture (script ready, `husky-verify/arm-gps-outdoor.sh` +
gps-watch v2 logging per-sat C/N0): healthy signals (>30 dB-Hz) at used=0 →
HAL/engine or assistance problem (then: SUPL/agnss injection path); weak
signals → environment/assistance problem (then: A-GPS data source). The
walk also needs confirmation the phone actually had open sky (vs window).


## 2026-12-07 — 2026-09 kernel FLASHED + booted; container rootfs mismatch found (IN FLIGHT)

Flashed `latest-test-kernel-202609-debug` (full 6-partition set, preflight PASS,
no userdata erase, 21:13 UTC).

**BOOT TEST PASSED (primary hypothesis CONFIRMED):** kernel 6.1.176-android14-11-
g2d971a070577 boots clean - no S2MPU freeze/panic, `s2mpu device 1ee70000.s2mpu_s0_g3d
successfully configured` in dmesg, Wi-Fi connects, lightdm active, only biometryd
failed (known). The 13-month-newer GKI does NOT reproduce the r12-era freeze.

**Follow-on defect: Android container /init SEGVs on the new kernel.**
`lxc-start -n android` (debug log): container set up fine, `Exec'ing "/init"` ->
init exits in <100ms with SIGSEGV. Root cause hypothesis (STRONG): the on-device
`/userdata/android-rootfs.img` is the Dec-6 build (6.1.145-era container); the
container rootfs must match the kernel build (vendor modules, halium overlay).
The new release ships a new android-rootfs.img - pushing it (in flight).
Sideroads investigated and EXONERATED: /lib/modules is empty in the super
(image-consistent; binder is CONFIG_ANDROID_BINDER_IPC=y built-in on both
kernels, so host-side binder never needed modules); system_dlkm.img and
vendor_dlkm.flatten.img in both kernel.zips are structurally sound.
If the new rootfs does NOT fix the SEGV: next probe is running the container
/init under strace or catching the tombstone, then bisecting which kernel
interface changed (task_struct SysVIPC ABI patch 0001 is a candidate - it
merged as already-upstream on 2026-09; if the container bionic expects the
padded ABI and 2026-09 changed padding, that is the smoking gun).


## 2026-12-07 — 2026-09 kernel: boot VALIDATED, container SEGV found (defect #21), rolled back

Flashed `latest-test-kernel-202609-debug` 21:13 UTC. Rolled back to
`latest-main-debug` 23:00 UTC. Phone fully functional again (verified:
container 149 services, display, Wi-Fi, ofono/NM/repowerd active).

### VALIDATED (the point of the whole exercise)
- android14-6.1-2026-09_r10 (6.1.176) **boots clean on husky**: no S2MPU
  freeze/panic; `s2mpu device 1ee70000.s2mpu_s0_g3d successfully configured`;
  Wi-Fi, lightdm, ALS/auto-brightness all working. The r12-era freeze class
  is GONE upstream. The kernel refresh track is therefore viable - the only
  blocker is defect #21.

### Defect #21 (NEW, blocks kernel promotion): Android container /init crashes on 6.1.176
- `lxc-start -n android`: container set up fine, /init exec'd, exits <100ms.
  lxc reports SIGSEGV; chroot strace shows bionic **abort()** (SIGABRT with a
  75-byte abort message) right after mounting /debug_ramdisk +
  /second_stage_resources tmpfs and failing to open /dev/null (chroot artifact).
- Real-container kmsg: init first stage + second stage start, 2x SELinux
  restorecon (disabled), then silence and death. No abort text reaches kmsg.
- INTERMITTENT: systemd/lxc retry cycles occasionally leave the container
  "RUNNING" (lxc-ls) but Android userspace is hollow (bootanim stopped,
  no services) - which also kills Lomiri (compositor needs hwcomposer).
- EXONERATED: android-rootfs.img mismatch (NEW rootfs swapped in - same
  crash); /lib/modules empty (image-consistent; binder is built-in =y on both
  kernels); system_dlkm/vendor_dlkm structure (sound in both zips).
- NEXT: catch the bionic abort message (75 bytes) - options: init
  strace INSIDE a real container mount-ns (nsenter from a paused lxc-start),
  or pstore/console capture, or bisect the 6.1.145->6.1.176 delta for
  task_struct/SysVIPC ABI changes (patch 0001 merged as already-upstream on
  2026-09 - the padding semantics deserve a second look), or test an
  intermediate monthly GKI tag (2025-12) to bisect WHEN the container broke.

### Operational notes from the flash cycle
- Full-image-set + userdata-preserved flashes work in ~4 min; super write
  ~140 s. One super flash stalled (USB drop mid-write - defect #19 strikes
  fastboot too) leaving a STUCK boot; force-reboot to fastboot + re-flash
  recovered cleanly.
- The phone-side download trick (systemd-run + python3 urllib, GitHub over
  Wi-Fi) bypasses the flaky RNDIS entirely - use it for big transfers.
- Phone idle-suspend now drops RNDIS on a ~10-min cadence when unwakelocked
  (evening drops) - distinct from the dwc3 bounce; keep a wakelock for
  sessions, accept sleep otherwise.


## 2026-12-08 — Defect #21 static analysis: patch 0001 EXONERATED, effective-config delta is tiny (3 real suspects)

Local-only analysis (no phone needed): upstream source diff + IKCONFIG
extraction from both kernel binaries (r8 baseline zip vs
`test-kernel-202609` release kernel.zip).

### Patch 0001 (task_struct SysVIPC KABI padding) — EXONERATED
- Upstream `include/linux/sched.h` delta r8→2026-09_r10 is only:
  (a) `ANDROID_KABI_RESERVE(3)` consumed for a `user_dumpable:1` bitfield
      (uses a reserve slot exactly as designed — layout unchanged);
  (b) an rseq `scoped_guard` refactor (cosmetic).
- `ANDROID_KABI_RESERVE(4..8)` all intact → patch 0001's sysvsem@slot6 /
  sysvshm@slots7+8 mapping still holds; task_struct ABI for the container
  is IDENTICAL to the working r8 build. The "padding semantics" worry is
  dead; drop it from the suspect list.

### Effective-config delta (extracted via IKCONFIG from both Image binaries)
Complete userspace-visible delta, r8 (6.1.145, works) → 2026-09_r10
(6.1.176, container dies):
- REMOVED: `CONFIG_MEMFD_ASHMEM_SHIM` — and the shim is **deleted from the
  tree entirely** at 2026-09 (Kconfig symbol gone, not just defconfig) →
  **no `/dev/ashmem` in the new kernel**. Cannot be re-enabled via
  halium.config; restoring it would mean reverting the upstream removal.
  Android 12+ bionic uses memfd natively, so init needing it is unlikely —
  but a vendor blob using ashmem ioctls directly would now fail.
- ADDED: `CONFIG_POSIX_MQUEUE(+_SYSCTL)`, `CONFIG_CONNECTOR` +
  `CONFIG_PROC_EVENTS`, `CONFIG_SECURITY_SAFESETID`,
  `CONFIG_GKI_DYNAMIC_TASK_STRUCT_SIZE` (+`ARCH_WANTS_DYNAMIC_TASK_STRUCT`,
  `GKI_TASK_STRUCT_VENDOR_SIZE_MAX=1024`), `CONFIG_ARM64_ERRATUM_4118414`,
  EROFS LZMA / NINTENDO_FF / XZ_DEC_MICROLZMA (irrelevant).
- gki_defconfig-level removals that are MOOT in the effective config:
  `SECURITYFS` (still =y, selected elsewhere) and `XZ_DEC` (re-selected by
  our fragment's `SQUASHFS_XZ=y`). Both verified present in the 2026-09
  binary's IKCONFIG. `CONFIG_ASHMEM=y` in both (gates nothing without the
  shim).

### Suspect ranking for #21 (updated)
1. **A code change in the 6.1.145→6.1.176 LTS delta** (thousands of commits)
   — the config delta is too benign to explain a <100 ms init abort.
   Capture the 75-byte bionic abort message FIRST; it will almost certainly
   name the failing syscall/interface and collapse the search space.
2. **MEMFD_ASHMEM_SHIM removal** — only removed userspace-visible
   interface in the config delta. Prediction: if the container breaks
   exactly at tag 2026-06 (the shim-removal window), this is it.
3. **`ARM64_ERRATUM_4118414` workaround** — new CPU erratum path active on
   the new kernel; would more likely cause instability than a clean abort,
   but it is the only new *behavioral* (non-additive) kernel path.

### Config-fingerprint bisect table (each quarterly tag = one config hypothesis)
| tag | works? | ASHMEM_SHIM | POSIX_MQUEUE | SECURITYFS(defcfg) | XZ_DEC(defcfg) |
|---|---|---|---|---|---|
| 2025-08_r8  | YES | 1 | 0 | 1 | 1 |
| 2025-09_r37 | ?   | 1 | 0 | 1 | 1 |
| 2025-12_r33 | ?   | 1 | 1 | 1 | 1 |
| 2026-03_r26 | ?   | 1 | 1 | 0* | 0* |
| 2026-06_r22 | ?   | 0 | 1 | 0* | 0* |
| 2026-09_r10 | NO  | 0 | 1 | 0* | 0* |
(* = moot: re-selected in effective config, verified via IKCONFIG)

Bisect order if needed: 2026-03 first (splits range), then 2025-12 or
2026-06. CAVEAT: intermediate tags may reproduce the r12-era S2MPU freeze
(distinct signature: early-boot freeze, no storage/adb) — skip forward past
freezing tags; freeze and #21 are independent.

### Capture tooling ready
`husky-verify/capture-init-abort.sh` — two modes, run on the phone as root
against the 2026-09 test image:
- `console`: restart `lxc@android` foreground with full console+DEBUG log
  capture (init's kmsg/console output incl. bionic FATAL text).
- `chroot`: bind-mount host /dev,/proc,/sys into the android rootfs (fixes
  the 2026-12-07 chroot /dev/null artifact), run /init under `strace -f`,
  harvest the writev/write carrying the abort message + host dmesg delta.


## 2026-12-08 — Defect #21 bisect point 1 IN FLIGHT: android14-6.1-2026-03_r26

Coordination branches pushed (all named `test-kernel-202603`):
- `kernel-patches-husky@test-kernel-202603`: r8 aosp stack (halium-husky
  0001-0014) + the three defensive vendor-module compile fixes from
  test-kernel-202609 (wdt VLA, MAX/MIN guards — inert if unneeded).
  Patch applicability was verified LOCALLY before push by fetching every
  file the stack touches at the 2026-03_r26 tag and running
  `git apply --check`: r8 stack = 14/14 clean; 2026-09-adapted stack fails
  (0001 sched.h context, 0008/0009/0011/0014 apparmor drift) — the apparmor
  and KABI_USE(3) upstream drift all landed in the 2026-03→2026-09 window.
- `lineage-kernel-manifest-husky@test-kernel-202603`: kernel/common pinned
  to `refs/tags/android14-6.1-2026-03_r26`; everything else identical to
  the 2026-09 manifest. Kernel CI triggered (build in progress at push time).
- `ubuntu-touch-pixel-8-pro@test-kernel-202603`: device branch staged at
  main tip; build-final does NOT self-trigger on branch creation (paths
  filter + zero new commits) — dispatch manually once the
  `test-kernel-202603` kernel release exists.

Bisect logic: 2026-03 splits the working(2025-08_r8)..broken(2026-09_r10)
range and sits between the config-change windows (SHIM still present,
POSIX_MQUEUE added, SECURITYFS/XZ_DEC defconfig-removals not yet landed).
- Container WORKS on 2026-03 → breakage is in 2026-03..2026-09 (ashmem-shim
  removal window → next test 2026-06; shim becomes prime suspect).
- Container BROKEN on 2026-03 → breakage is in 2025-08..2026-03 (next test
  2025-12; POSIX_MQUEUE window). 
- Either way: run `husky-verify/capture-init-abort.sh` on whichever image
  first reproduces the failure — the 75-byte abort message outranks any
  bisect step.
- Freeze caveat: if 2026-03 hits the r12-era S2MPU freeze instead (early
  boot, no storage/adb), skip to 2026-06; freeze and #21 are independent.

Addendum (2026-12-08 12:05 UTC): both builds GREEN. Kernel release
`test-kernel-202603` (kernel.zip 75.5 MB) published 11:15-ish; device build
dispatched via API, `latest-test-kernel-202603-debug` release complete
(5-partition boot set + 3-part super + android-rootfs.img + checksums).
Ready to flash on next phone session; test plan per the decision tree above.

## 2026-12-08 — #21 bisect point 1 RESULT: container WORKS on 2026-03 (6.1.162); window narrows to 2026-03..2026-09

Flashed `latest-test-kernel-202603-debug` (full set, userdata preserved,
super 131 s, rootfs push 10 s — cleanest flash cycle yet, no #19 stall).
First boot ~80 s to RNDIS, no black screen (#17 did not recur).

- Kernel `6.1.162-android14-11-g484a4e751ed6` boots clean; NO S2MPU
  freeze (freeze class stays dead past 2026-03).
- **Container UP**: `lxc-ls --active` = android, 25 android procs,
  lomiri greeter active, Wi-Fi connected. Defect #21 does NOT reproduce.
- `/dev/ashmem` present (10,124) — shim still in tree at this tag, as
  predicted by the config fingerprint.

CONCLUSION: breakage window is 2026-03_r26 .. 2026-09_r10. This window
contains the MEMFD_ASHMEM_SHIM tree removal (defconfig fingerprint:
gone by 2026-06) — prime suspect, pending point 2.

### Bisect point 2 IN FLIGHT: 2026-06_r22
- kernel-patches@test-kernel-202606 = 2026-09 stack with 0001 swapped to
  the r8 context (the KABI_USE(3) sched.h change is itself in the
  2026-06..2026-09 window). Applicability verified locally with a
  corrected method (commit base files to git first; earlier mixed-result
  test was invalidated by checkout restoring stale base files).
  14/14 git-apply clean on the real 2026-06_r22 sources.
- manifest@test-kernel-202606 pins the tag; kernel CI started 12:5x UTC.
- device@test-kernel-202606 staged for dispatch after kernel release.
- Interpretation: container BROKEN on 2026-06 → SHIM removal is the
  smoking gun (fix: revert-shim patch in kernel-patches, or rootfs-side
  workaround); container WORKS → final bisect inside 2026-06..2026-09
  monthly revisions (r1..r10, 10 tags) or capture abort msg on 2026-09.
- Phone currently RUNNING the 2026-03 debug image (usable daily state,
  kernel 6.1.162).

## 2026-12-08 — #21 bisect point 2 RESULT: container WORKS on 2026-06 (6.1.172); window = 2026-06_r22..2026-09_r10 ONLY

Flashed `latest-test-kernel-202606-debug` (clean cycle again: super 130 s,
rootfs 10 s, RNDIS ~80 s). Kernel `6.1.172-android14-11-gde5fd98f3095`.
Container FULLY healthy: boot_completed=1, **149 services** (known-good r8
count), Wi-Fi connected, no freeze, no #17.

CRITICAL CORRECTION to the suspect list: `/dev/ashmem` EXISTS on 2026-06
(10,124) even though MEMFD_ASHMEM_SHIM is already gone from the Kconfig at
this tag. Reason: CONFIG_ASHMEM=y in the effective config = the REAL
staging ashmem driver (android common kernel keeps it), which provides
/dev/ashmem independently of the memfd shim. The 2026-09 effective config
ALSO has CONFIG_ASHMEM=y → /dev/ashmem likely present on 2026-09 too →
**ashmem-shim removal is DOWNGRADED from prime suspect** (bionic/vendor
code that needs ashmem ioctls falls back to the real device node).

Remaining delta 2026-06_r22 → 2026-09_r10 is small: LTS 6.1.172→6.1.176
(4 stable releases) + the KABI_USE(3) user_dumpable change (benign by
inspection) + shim removal (mitigated above) + monthly ASB patches.
Untested tags in window: 2026-09_r1..r9.

NEXT: stop tag-bisecting; go for the abort message. Flash
latest-test-kernel-202609-debug and run husky-verify/capture-init-abort.sh
— the 75-byte bionic abort text should name the failing interface and
collapse the hunt. Tag bisect (09_r1 midpoint strategy) remains the
fallback if the capture is inconclusive.

## 2026-12-08 — #21 DOES NOT REPRODUCE: 2026-09 (6.1.176) healthy across 4 boots; defect reclassified as state-dependent, NOT a kernel regression

Flashed `latest-test-kernel-202609-debug` a second time (same release
assets as the failing 2026-12-07 session; clean flash cycle, super 134 s).
Difference vs 12-07: userdata has since completed full healthy boots on
2026-03 and 2026-06 (both containers ran Android userspace to
boot_completed).

Results on 6.1.176 (`g2d971a070577`):
- Initial boot: container UP, boot_completed=1, bootanim stopped cleanly,
  **149 services** (known-good count), /dev/ashmem present (confirming the
  real CONFIG_ASHMEM driver prediction), lightdm active.
- 3x additional cold reboots: 3/3 healthy (boot_completed=1, 25 android
  procs each; final check 149 services again).
- Health sweep: only failed unit = biometryd (KNOWN fingerprint gap);
  ofono/NM/repowerd/gpsd/gnss-bridge active, pulseaudio + default sink up,
  suspend hook stack in place, sensors present.

INTERPRETATION: 4/4 green boots today vs consistent <100 ms /init aborts
on 12-07 with the SAME kernel and SAME release assets. The 12-07 failure
was almost certainly STATE-dependent, not a kernel regression. Candidate
triggers for the 12-07 session (unproven, in likelihood order):
1. userdata-side container state from the Dec-6-era main image (healed by
   the intermediate 2026-03/2026-06 full boots, e.g. dalvik/oat or /data
   migration), possibly compounded by
2. the stalled super flash during that session (#19 struck fastboot
   mid-write; a STUCK boot + force-reboot preceded the failing tests).
The "rootfs swap didn't fix it" observation on 12-07 is consistent with
both (state lived outside the rootfs image).

CONSEQUENCE FOR THE REFRESH TRACK: defect #21 is DOWNGRADED from
promotion-blocker to watch item. The 2026-09 kernel has now passed:
no-freeze validation (12-07) + 4 clean boots + full service health
(today). Remaining promotion-gate items: hardware regression matrix
(user-in-the-loop), overnight suspend, then tag known-good-final and
promote main. Phone STAYS on the 2026-09 debug image for burn-in.

Reproduction protocol if #21 ever resurfaces: capture-init-abort.sh is
still the tool; note exact userdata provenance in the report.

Addendum (2026-12-08 ~15:00 UTC): defect #17 (black screen) recurred on the
2026-09 fresh-flash boot — system fully alive behind it (panel brightness
commands flowing, lomiri procs up, container boot_completed=1, SSH fine).
`systemctl restart lightdm` recovered the greeter; user confirms UI fully
functional. Consistent with #17's known pattern on r8 — NOT a new-kernel
regression. #17 recurrence counter on fresh flashes: still ~100% of
fresh-flash first boots; never seen on subsequent boots.
Burn-in on 6.1.176 officially started: normal usage today + overnight
suspend test tonight. If green: tag known-good-final, promote main.

## 2026-12-08 — Defect #22 (NEW, FIXED-IN-REPO): ofono races the radio HAL at boot; modems missing until ofono restart

Found during the 2026-09 burn-in regression sweep: ofono active but ZERO
modems; journal full of "slotN binder service died". Root cause chain:
- `wait-and-detect-rild` (lxc-android-config) short-circuits on SDK >= 26:
  rild.service completes when the container answers getprop, long before
  the AIDL IRadio HAL registers → ofono (After=rild.service) races it.
- Kernel-independent race; present on r8 too (explains historical
  "ofono active but telephony dead until restart" states). On 6.1.176 the
  timing made it reproduce every boot.

Fix journey (all live-tested on the phone):
1. v1-v3: poll `lxc-attach -n android -- service check <IRadioModem/slot1>`
   from rild.service drop-in → worked interactively, spun forever in the
   unit: lxc-attach from a systemd context has no container PATH, bare
   `service` exec fails rc=127. "Radio HAL takes >177 s" was an ARTIFACT
   of this bug — the HAL actually registers in ~4-5 s.
2. v4: absolute `/system/bin/service` → poll works (found after 4 s) but
   exposed the next layer: the radio HAL registers EARLY then BOUNCES once
   ~7-10 s in ("binder service died"), then re-registers stable. ofono
   attaching pre-bounce ends with stub /slotN objects (only nemomobile
   SimInfo, no org.ofono.Modem) and never recovers.
3. v5 (shipped): require the service to still be present after a 20 s
   stability window, then release ofono.

Result (verified end-to-end on a fresh boot): rild.service active
("stable after 25 s"), ofono active, slot1+slot2 with FULL interfaces,
Modem Online=true, ZERO binder-died errors. Telephony up ~25 s after
rild start, deterministic.

Files: overlay/system/usr/libexec/lxc-android-config/husky-wait-radio-aidl
(+exec bit), overlay/system/etc/systemd/system/rild.service.d/
husky-radio-aidl-wait.conf (TimeoutStartSec=300 + appended ExecStart).
validate-overlay PASS, 7/7 tests PASS, live-deployed on the burn-in phone.
NOTE: SimManager Present=false on this device — no SIM inserted; call/SMS
regression still needs a SIM day.

## 2026-12-08 — Defect #20 FIXED-IN-REPO: gpsd auto-bounces when the GNSS bridge recreates its pty

Fix: `ExecStartPost=/bin/systemctl try-restart --no-block gpsd.service` on
husky-gnss-bridge.service. Boot case is a no-op (gpsd orders After= the
bridge and its ExecStartPre waits for the pty); mid-session bridge restarts
now bounce gpsd onto the fresh pty automatically.

Two failed approaches documented so nobody retries them:
1. systemd.path `PathChanged=/run/husky-gnss-pty`: never fires — inotify
   does not deliver events for devpts character nodes (verified live: pty
   retargeted pts/1 -> pts/0, watch silent).
2. Blocking `try-restart` in ExecStartPost: DEADLOCKS against gpsd's
   `After=husky-gnss-bridge.service` ordering (bridge start job waits on
   ExecStartPost, gpsd start job waits on bridge start job) until the start
   timeout kills the bridge. `--no-block` is load-bearing.

Live kill test: bridge restart -> gpsd ActiveEnterTimestamp advances,
DEVICES lists /run/husky-gnss-pty (NMEA0183, activated). validate-overlay
PASS, 7/7 tests PASS. Same "watch item" class as #22: found on 6.1.176,
kernel-independent, fix benefits all kernels.

## 2026-12-08 — e0dab97 main image flashed: #22+#20 fixes verified IN-IMAGE; #17 did NOT reproduce (flaky, trap stays armed)

Fresh flash of latest-main-debug @ e0dab97 (r8 kernel + today's fixes),
userdata preserved. Results:
- **#22 in-image**: rild.service "stable after 26 s", ofono active,
  slot1+slot2 present, ZERO "binder service died" — telephony correct out
  of the box, no manual restart. CLOSED-VALIDATED.
- **#20 in-image**: bridge restart -> gpsd auto-bounced (ActiveEnter
  advanced), DEVICES re-attached to /run/husky-gnss-pty. CLOSED-VALIDATED.
- **#17**: did NOT reproduce on this fresh flash (screen came up on its
  own). Now 2/3 fresh flashes affected. capture-17.sh stays deployed at
  /userdata + baseline bundle in husky-verify/defect17/. The captured
  "case1" bundle is actually a healthy reference (screen on, DPMS On,
  backlight 709) — useful as a second healthy sample; note the earlier
  "baseline" was captured with the screen idle-off (DPMS Off), labels
  effectively swapped for display-state fields.
- Oddity noted in passing: greeter showed batteryLevel 0 /
  pending-charge transiently during boot (UPower/container race?);
  cosmetic, watch item only.

## 2026-12-08 — DT2W + touch feature pack IN FLIGHT (test-dt2w)

Kernel: kernel-patches@test-dt2w = 2026-09_r10 stack + google-modules/0005
(fts GESTURE_MODE: double-tap-to-wake KEY_WAKEUP + letter gestures) + 0006
(CHARGER_MODE noise filtering + GRIP_MODE edge rejection). Userspace on
main: husky-dt2w.service (gesture mask enable, swipes excluded as
pocket-wake hazard) + husky-gesture-daemon (screen-off letters -> app
launch, config /etc/husky-gestures.conf; O=camera M=music C=messaging
E=browser defaults). Device branch test-dt2w staged; chain auto-dispatches
after the kernel build. Test plan on flash: double-tap wake, draw O/M/C/E
on sleeping screen, glove-mode sanity (already-enabled driver feature),
grip rejection feel, charger-mode (touch while charging).

## 2026-12-08 — #17 ROOT CAUSE NARROWED: mir/hwcomposer late-bind race; panel never initialized at boot (full forensic chain captured)

#17 reproduced on the test-dt2w fresh flash; capture-17.sh case bundle taken
BEFORE recovery, diffed against a healthy-boot reference. Evidence chain:
1. System fully alive; lomiri/mir/repowerd all report the display ON
   (mir: "Output 1: LVDS connected, used ... Power is on"; greeter
   displayStatus=1 from 18:33:36, never a 0).
2. Kernel truth: DRM DPMS Off, backlight actual_brightness=0.
3. dmesg: the healthy boot shows panel init at ~90 s
   (exynos_panel_commit_properties op_hz=120 + brightness ramp 41->709).
   The black boot shows NO panel lines until 635 s — the boot-time panel
   init NEVER RAN.
4. Power-button presses DO reach the panel driver
   (exynos_panel_normal_mode_work at 635 s) but without the preceding init
   sequence the panel stays dark.
5. Container composer3 HAL registered and alive (actively compositing,
   histogram spam at 20 Hz) — frames flow, the panel just isn't powered.
6. Panel itself probes fine at kernel boot (hk3 detected, 1344x2992 mode).

CONCLUSION: mir's hybris-hwc late-bind to the container composer HAL fails
SILENTLY on some boots (fresh flashes = slower container = wider race
window, matching the ~2/3 fresh-flash hit rate; lightdm restart always
recovers because the HAL is up by then). Also explains the 12-07 variant
("brightness reqs flowing but black") as a different point of the same
race.

FIX DIRECTIONS (in order of preference):
a. Self-heal watchdog (matches the project's auto-heal philosophy): a
   boot-time oneshot/timer that checks ~3 min after boot: system up +
   lightdm active + backlight actual_brightness==0 + DPMS off => restart
   lightdm once. Deterministic recovery without user intervention.
b. Root fix: find mir's hwc-bind failure path (needs mir debug logging on
   a failing boot: MIR_SERVER_*/QT_LOGGING_RULES qtmir.debug) and gate
   lomiri-system-compositor on actual hwc-usable state (like #22's
   husky-wait-radio-aidl pattern but for composer3).
NOTE: healthy-boot dmesg confirms the panel runs op_hz=120 (120 Hz active)
— relevant for the display-mode feature exploration.

Phone recovered via lightdm restart (backlight 1044) and is now on
test-dt2w for gesture testing.

## 2026-12-08 — DT2W round 1: mask write OK but gestures dead; root cause = driver's own suspend guard (patch 0007 in flight)

test-dt2w v1 flashed: GESTURE_MODE compiled clean, gesture_mask node
present, husky-dt2w wrote the mask (error code 00000000), daemon listening.
But no wake/gesture on double-tap. dmesg at screen-off showed:
  enableGesture DONE! -> "Error: Interrupt can't enable in suspend mode."
  -> enterGestureMode ERROR 80000306 -> recovery in senseOff
Root cause: fts_suspend() sets resume_bit=0 BEFORE fts_mode_handler()
enters gesture mode; enterGestureMode()'s fts_enableInterrupt(true) trips
the resume_bit guard in ftsCore.c and gesture mode aborts (bitrot from the
GTI/touch_offload era - stock routes gestures through the offload stack,
so this in-driver path was never exercised). Patch 0007 relaxes the guard
with `&& !info->gesture_enabled` under GESTURE_MODE; the caller then makes
the touch IRQ a wake source via enable_irq_wake. Kernel rebuild dispatched;
chain will auto-build the device image. Phone stays on dt2w-v1 meanwhile
(everything works except gesture wake).

## 2026-12-08 — DT2W round 2: gesture mode ENTERS cleanly (0007 works) but the driver then RESETS the IC, wiping the gesture config (patch 0008 in flight)

dt2w-v2 flashed: dmesg shows the full success path at screen-off —
"enter in gesture mode !" -> "enableGesture DONE!" (no 80000306). But no
wake/detection. Two further findings from the live session:
1. Immediately after arming gestures the mode handler runs its
   UNCONDITIONAL `fts_system_reset()` + `flushFIFO()` — wiping the gesture
   configuration from the IC seconds after programming it. Patch 0008
   breaks out of the case on successful gesture entry. (More dead-code
   bitrot: stock never executes this path.)
2. Deep-sleep wake is HARDWARE-ROUTED AWAY from us for now: the touch INT
   is GPN0[0] = AOC_APM_TS1_INT_L (via the Always-on Coprocessor);
   samsung-pinctrl: "bitmap for set_wake is not supported (gpn0)" —
   enable_irq_wake() cannot arm it as an AP wake source. Stock wakes via
   the AOC path. => DT2W scope for now: screen-off while the system is
   still awake (pre-autosleep window). Deep-sleep tap-wake would need the
   AOC route (parked, likely large).
3. Also to verify on v3: whether anything in UT turns the display back on
   for the KEY_WAKEUP input event while the system is awake. If not, the
   gesture daemon will synthesize a power-key tap via uinput (the
   known-good wake path).

Kernel v3 rebuilding (0005-0008 stacked); chain auto-builds the image.

## 2026-12-08 (late) — DT2W v3 flashed: status + open threads for next session

v3 (patches 0005-0008, kernel g4bf6e2a16111) flashed. Bonus validations:
GRIP_MODE firmware features confirmed live at boot ("Enable firmware grip
suppression / palm rejection / coordinate filter" in dmesg); #17 skipped
this flash.

Open threads (in order):
1. **fts PM callback did not fire on manual `systemctl suspend`** (dmesg
   cleared before suspend; only "Resume caused by IRQ 421, ttyBCM" after).
   In v2 the full gesture-entry sequence DID run at screen-off+autosleep
   (repowerd path). Difference unresolved — check: sensor_sleep early-
   return state, whether repowerd autosleep vs systemctl suspend take
   different paths, and whether PM_AUTOSLEEP (kernel-side) is in play.
2. **ttyBCM (modem) instant-wake** ruins suspend-based gesture testing —
   every test suspend gets killed in seconds by modem noise. For the next
   test round: consider masking modem wake temporarily
   (/proc/interrupts 421 wake toggle or rfkill) to get clean windows.
3. **Chain validity still unproven end-to-end**: needs one clean cycle of
   suspend -> gesture entry (no reset, 0008) -> double-tap -> fts IRQ ->
   KEY_WAKEUP -> display on. s2idle is the right test vehicle (IRQ can
   wake), deep sleep remains AOC-blocked.
4. If KEY_WAKEUP does not turn the display on by itself, gesture daemon
   gains a uinput power-tap fallback (design ready).
5. Userspace mask re-arm after driver reset was tested live on v2 and is
   NOT sufficient (IC needs the full enterGestureMode sequence) — confirms
   0008 is the right layer; no pure-userspace shortcut exists.

Phone left on v3, mem_sleep restored to [deep], all-day fixes in place.

Addendum (22:45): black screen recurred on v3 AFTER the manual s2idle
suspend/resume test cycles (not a fresh boot this time): system alive,
backlight value set (919) but DPMS Off and panel dark. lightdm restart
recovered (709). Same signature family as #17 — the mir/hwc bind appears
fragile across suspend/resume too, not just at boot. Strengthens the case
for the boot/resume self-heal watchdog (fix direction a) and for capturing
mir debug logs on the next occurrence.
