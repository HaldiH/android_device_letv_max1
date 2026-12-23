# LineageOS for the LeEco Le Max (X900+, `max1`)

Device tree for the LeEco / LeTV Le Max X900+ (Snapdragon 810, msm8994). Unofficial, developed and
tested on a single phone.

| Branch | Android | State |
|---|---|---|
| `lineage-23.2` | 16 | usable, still in bring-up (see below) |
| `lineage-18.1` | 11 | stable on the test phone |

Based on the OnePlus 2 port by [mukul2259](https://github.com/mukul2259) (same SoC), with the LeEco
drivers and EUI 5.8 blobs for the hardware that differs.

## Status of 23.2

**Working:** display, touch, Wi-Fi 2.4/5 GHz, Bluetooth, sound, photos (with flash), video recording,
torch, fingerprint, rotation, automatic brightness, modem start (baseband and IMEI are read), NFC tag
reading (ISO 15693 tested), manual network search.

**Partly working:** mobile network. The SIM is read and the phone registered on a roaming 3G network, but
only for seconds; LTE has not been seen yet.

**Not tested or not confirmed:** data, SMS, calls (emergency calls included), hotspot, headset, other NFC
cards, screen recording (fix included, not confirmed), GPS position (satellites are received, no fix yet).

**Not working:** VoLTE / VT. The Android 6 Qualcomm IMS apps crash the phone process and are removed: no
calls where 2G and 3G are switched off. NFC card emulation: the chip refuses the routing setup.

## Security warning

These are bring-up builds, do not keep sensitive data on them:

- SELinux is permissive and neverallow rules are ignored
- `WITH_ADB_INSECURE := true`: anyone with a USB cable gets adb, and root, without confirmation, in
  Android and in the recovery
- the kernel still has debug options

## Building

You need a LineageOS 23.2 build environment, about 300 GB of disk, and a lot of memory: soong was
killed with 31 GB of RAM and 4 GB of swap.

1. `repo init -u https://github.com/LineageOS/android.git -b lineage-23.2 --git-lfs`
2. Copy `manifests/max1.xml` to `.repo/local_manifests/`, then `repo sync`. It holds the third-party
   repositories only.
3. Check out this repository in `device/letv/max1` and the kernel in `kernel/letv/msm8994`.
4. Apply the source patches: `device/letv/max1/patches/apply.sh`
5. Provide the blobs in `vendor/letv/max1` (next section).
6. `source build/envsetup.sh && lunch lineage_max1-bp4a-userdebug && m bacon`

Do not edit `Android.bp` or `*.mk` files while a build is running: the result can silently miss changes.

## Proprietary blobs

They belong to LeEco, OnePlus, Qualcomm and others and are **not** part of this repository.
`proprietary-files.txt` lists them. You need three sources:

1. **LeEco EUI 5.8 for the X900+** (5.8.259D was used): its `/system`. Either mount `system.img` from the
   fastboot package (run `simg2img` on it first if it is a sparse image), or copy it from a phone that
   runs it, with adb root: `adb pull /system eui_system`.
2. **OnePlus 2, 18.1 set**, extracted by mukul2259:
   `git clone -b lineage-18.1 --depth 1 https://github.com/mukul2259/proprietary_vendor_oneplus op18`
3. **OnePlus 2, 23.2 set**: the same repository with `-b lineage-23.2`, in `op23`.

Then, from the root of the LineageOS tree:

```
T=device/letv/max1/tools
$T/collect_blobs.py --eui eui_system --op18 op18/oneplus2/proprietary --op23 op23/oneplus2/proprietary
$T/regen_patched_blobs.py --stock eui_system --write   # binary patches shared with 18.1
$T/fixup_blobs.py                                      # 23.2 library dependencies, flash photo fix
(cd device/letv/max1 && ./extract-files.py --regenerate_makefiles)
$T/fixup_makefiles.py
```

`collect_blobs.py` must end without any `MISSING` line. `regen_patched_blobs.py` and `fixup_blobs.py` stop
on a blob whose content is not the expected one, which means another EUI version.

## Layout

- `libshims/`: glue between the Android 6 blobs and Android 16 (camera, torch, RIL, metadata)
- `patches/`: changes needed in other repositories, with the revision they were made on
- `tools/`: blob collection, blob and makefile fixups
- `docs/PORTING.md`: problems met during the port, causes and fixes

## Credits

mukul2259 (OnePlus 2 trees, msm8994 forks), the LineageOS project, bju2000 (LeEco kernel source),
htimsxela and alexsmithbr (earlier max1 attempt).
