# husky-gnss-bridge

AIDL `android.hardware.gnss.IGnss` → NMEA → pty bridge for the Pixel 8 Pro
(husky) Ubuntu Touch port. Fixes defect #13 (GPS): the stock
`lomiri-location-service` gps provider needs the HIDL-era platform-api glue
that can never bind husky's AIDL-only GNSS HAL, so this bridge feeds the
compiled-in `gpsd::Provider` instead:

```
BCM4776 → vendor gpsd → gnss_service (AIDL IGnss/default)
        → husky-gnss-bridge → NMEA → pty → gpsd → lomiri-location-service
```

## Build

Cross-compiled from Windows with zig cc (see `build.sh` in the dev tree) or
any aarch64-linux-gnu gcc:

```
aarch64-linux-gnu-gcc -O2 -o husky-gnss-bridge husky-gnss-bridge.c \
    $(pkg-config --cflags --libs libgbinder libglibutil glib-2.0) -lm
```

Requires `libgbinder-dev` + `libglibutil-dev` (repo.ubports.com) and glib.

## Usage

```
husky-gnss-bridge            # daemon: forwards HAL NMEA to /run/husky-gnss-pty
husky-gnss-bridge -l         # list AIDL services (debug)
husky-gnss-bridge -i LAT LON # inject coarse location, then exit
```

Then point gpsd at the pty: `gpsd -N -n /run/husky-gnss-pty`.

`start-gnss.sh` is a dev launcher; production uses systemd units (TODO:
integrate into image build together with the container-side fixes below).

## Wire-format notes (hard-won, do not regress)

- AIDL servicemanager on /dev/binder speaks dialect `aidl6` on Android 16;
  older dialects connect but return empty service lists.
- Top-level parcelable method args carry a presence marker: `int32(1)` then
  `int32(size)`. **Nested** parcelable fields are size-only (no marker).
- `gbinder_remote_request_init_reader` does NOT skip the interface token;
  the reader starts at the strict-policy header. Skip: 3×int32 + String16.
- NMEA arrives as String16 (UTF-16) despite `@utf8InCpp`. gbinder's
  `read_string16`/`read_string8` both fail on these parcels; the bridge
  parses the raw parcel bytes itself (see CB_nmea handler).
- `injectTime` timeReferenceMs must be CLOCK_BOOTTIME (elapsedRealtime),
  not wall clock — wrong values assert the Broadcom position engine
  (glpe_datetime.h).
- Local callback object needs `GBINDER_STABILITY_VINTF`.

## Required container-side fixes (currently runtime-only, TODO persist)

The vendor `gpsd` daemon crash-loops without these (defect #13 root cause 2):

1. `setprop hwservicemanager.disabled false` + `start hwservicemanager`
   (vendor API level 34 makes init disable it, but the vendor manifest still
   declares HIDL `vendor.samsung_slsi.telephony.hardware.radioExternal`,
   which `BipChMgr` inside gpsd requires).
2. Add `android.hidl.manager@1.2::IServiceManager/default` to the framework
   VINTF manifest (`/system/etc/vintf/manifest.xml`) or hwservicemanager
   refuses to run ("HIDL is not supported on this device").
3. Restart order after enabling: `vendor.google.radioext@1.0` →
   `ril-daemon` (registers radioExternal) → `gpsd`.
