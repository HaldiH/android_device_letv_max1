# LineageOS 18.1 for the LeEco Le Max (X900+, `max1`)

Android 11 device tree for the LeEco / LeTV Le Max X900+ (Snapdragon 810, msm8994). Unofficial,
developed and tested on a single phone. The Android 16 port is in the `lineage-23.2` branch.

Based on the OnePlus 2 port by [mukul2259](https://github.com/mukul2259), with the LeEco drivers and
EUI 5.8 blobs for the hardware that differs.

- Kernel: branch `lineage-18.1-max1` of the msm8994 kernel repository, in `kernel/letv/msm8994`
- Blobs: not included, `proprietary-files.txt` lists them. They come from `/system` of LeEco EUI 5.8 for the
  X900+ (`system.img` of the fastboot package, or `adb pull /system` on a phone that runs it) and from the
  `lineage-18.1` branch of https://github.com/mukul2259/proprietary_vendor_oneplus. The README of the
  `lineage-23.2` branch describes each step, and its `tools/collect_blobs.py` gathers the files.
  `tools/regen_patched_blobs.py` rebuilds the patched ones; adapt the paths at the top of the file.
- Remove the lock screen credential before changing the gatekeeper or keymaster blobs, or the phone can
  no longer be unlocked.
