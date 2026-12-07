# Resume notes

The port has moved from repository setup and kernel bring-up to coordinated
normal/debug releases. The suspend workaround (quiesce + auto-heal) is
integrated and validated on the production logind path (2026-11-23).

## Current entry point

Read `BRINGUP-LOG.md` first for known-good revisions, verified functionality,
and the ordered test queue. Use `BRINGUP.md` for build and release mechanics.

## Active branches

- `ubuntu-touch-pixel-8-pro` (formerly `device-google-husky`): public v1.0 on `main` (promoted 2026-12-07); `test-audio-restore` kept only until the `main` build is green
- `lineage-kernel-manifest-husky`: r8 known-good kernel manifest
- `kernel-patches-husky`: r8 known-good patch stack

## Preserved baseline

Tag `known-good-r8-20261110` identifies the three coordinated revisions listed
in `BRINGUP-LOG.md`. Do not move the kernel foundation to r12 until the r12
freeze has been bisected and repeatedly boot-tested.

## Immediate priorities

0. Miracast: connect test executed 2026-12-07 — aethercast patches validated
   to P2P group formation but AEGIS never answers GO Negotiation (receiver
   side, root cause UNKNOWN). Next: submit both patches upstream anyway;
   then receiver-side capture or alternate sink (see docs/HANDOVER-2026-12-07.md).
   Phone-side P2P test rules (scan keepalive, station-down-before-connect,
   stale-iface cleanup) are in BRINGUP-LOG 2026-12-07.
1. PM_AUTOSLEEP increment (repowerd libsuspend path) — hooks do NOT run on
   autosleep; decide the approach per `husky-verify/repowerd-suspend-hooks-spec.md`
   step 4 after the logind-path validation (now complete).
2. Continue hardware validation in dependency order: hotspot defect #8
   (NM-level AP works, Lomiri UI path broken), GPS defect #13 (provider
   backend needed), defect #10 (airplane/hotspot), #11 (NFC tag), wireless
   charging, USB-C DP, fingerprint.
3. Defect #16: CLOSED-WORKAROUND. Fix integrated in overlay-debug
   (`husky-rndis-rescue`, pinned composer + e0/01/03 codes); validated
   live incl. replug. 2026-12-06: RNDIS rescue came up on the fresh
   250e015 flash (boot path validated). Remaining: replug test on this
   image, then remove the ad-hoc `/userdata/husky-usb-diag*` on the phone.
4. Camera/SMS permissions: CLOSED 2026-12-05 (user-reported, defect #3).
   Defect #9: CLOSED-VALIDATED 2026-12-06 — messaging app first-open on
   the fresh flash worked out of the box (healthy DB, clean daemon).
5. Defect #18: FIXED-IN-REPO 2026-12-06 (exec bits on GPS/NFC binaries +
   validator read-arity bug; see BRINGUP-LOG 2026-12-06). The live chmod
   on the phone is redundant once the next CI image is flashed. Note:
   defect #17 (black screen) recurred on the fresh-flash first boot;
   lightdm restart recovered.
