# LineageOS 18.1 for the LeEco Le Max (X900+, `max1`)

Android 11 device tree for the LeEco / LeTV Le Max X900+ (Snapdragon 810, msm8994). Unofficial,
developed and tested on a single phone. The Android 16 port is in the `lineage-23.2` branch.

Based on the OnePlus 2 port by [mukul2259](https://github.com/mukul2259), with the LeEco drivers and
EUI 5.8 blobs for the hardware that differs.

- Kernel: branch `lineage-18.1-max1` of the msm8994 kernel repository, in `kernel/letv/msm8994`
- Blobs: not included. `proprietary-files.txt` lists them and their two sources (LeEco EUI 5.8, OnePlus 2
  OxygenOS). `tools/regen_patched_blobs.py` rebuilds the patched ones; its paths at the top of the file
  must be adapted.
- Remove the lock screen credential before changing the gatekeeper or keymaster blobs, or the phone can
  no longer be unlocked.
