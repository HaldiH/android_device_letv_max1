# Porting notes (LineageOS 23.2 on a 3.10 kernel with Android 6 blobs)

Symptom, cause, fix. "Kernel" commits are in the msm8994 kernel repository.

## Kernel

- **adb push / install fail, WebView renderer killed (`bad IPC message, reason 123`)**: AF_UNIX stream
  writes over 36544 bytes repeated their beginning. A backport passed offset 0 instead of `sent` to
  `skb_copy_datagram_from_iovec`. Kernel: `af_unix: fix stream writes larger than one skb`.
- **Apps never killed when memory is low** (`Failed to parse zoneinfo!`): lmkd needs the
  `per-node stats` block of `/proc/zoneinfo` and the `pgscan_*` / `pgrefill` totals of `/proc/vmstat`,
  absent from 3.10. Kernel: `mm/vmstat: provide the /proc fields that lmkd expects`.
- **kswapd panic after some hours**: the dm-bufio client was allocated with kmalloc, its shrinker had
  uninitialised fields. Kernel: `dm-bufio: zero the client`.
- **ext4 BUG when /data is unmounted at shutdown**: the renameat2 backport leaked a dentry reference.
- **Reset about 28 s after boot**: modem authentication failed when the opener had a fatal signal
  pending, and the retry reset the SoC. Kernel: `soc: qcom: pil-msa: ...`.
- **Camera provider stuck in D state after a crash**: open/close race in msm camera_v2, now serialised.
- **Wi-Fi does not come back after being turned off**: the built-in driver now accepts `off` in fwpath,
  see `WIFI_DRIVER_STATE_CTRL_PARAM` in BoardConfig.mk.

## Boot

- **62 s stall in `boot_adsp`**: ueventd missed a firmware segment. The kernel loads firmware directly
  with `firmware_class.path=/firmware/image`.
- **`boringssl-self-check-failed` on some boots**: apexd gave up on APEXes after 1 s.
  `apexd.config.dm_create.timeout=10000`. Why ueventd is late is unknown.
- **`Missing permission definition`**: aconfigd needs `/metadata`, there is no such partition. It is a
  tmpfs here, so its content is lost at every reboot.

## Radio

- Android 16 refuses IRadio older than 1.4 and the RIL speaks 1.1: LineageOS
  `android.hardware.radio@1.4-service.legacy` wraps it. Both rild must restart with the wrapper,
  otherwise the phone process loops (`patches/hardware_lineage_interfaces.patch`).
- rild needs a vendor stub for the audio client library (`libshims`).

- **Manual network search fails at once**: the RIL refuses `startNetworkScan`, the only call Android 16
  uses. The wrapper runs the old `getAvailableNetworks` instead and returns its list as a scan result.
- **No LTE by default**: without `ro.telephony.default_network` Android only allows 2G and 3G.

## NFC

- The PN547 needs the LeEco kernel driver, its device tree node was already there. The open source NXP HAL
  (`hardware/nxp/nfc/pn8x`) drives it, with the antenna settings of the LeEco `libnfc-nxp.conf`.
- **Tags seen by the chip but ignored by Android** (`Unknown tech type -1`): the Android 6 configuration has
  no `NFA_PROPRIETARY_CFG`, so ISO 15693 is not recognised. `ISO_DEP_MAX_TRANSCEIVE` is missing too.
- The chip firmware file is left out on purpose: the HAL then skips the firmware update.

## Camera, video, torch

- **Daemon crash in OpenCL**: `libCB.so` does not match the GPU libraries, not installed.
- **Provider crash when switching to video**: libcrypto was unloaded while one of its thread-local
  destructors was still registered. The shim keeps it loaded.
- **Videos without frames**: gralloc returned size 0 for `NV12_ENCODEABLE`, the display `Android.bp` had
  lost `-DVENUS_COLOR_FORMAT -DMDSS_TARGET`.
- **Preview frozen after the second flash photo**: the sensor library drops 2 preview frames per flash
  photo and the HAL runs out of buffers. One call is skipped by `tools/fixup_blobs.py`. Flash photo
  brightness varies between shots, with or without this patch.
- **Torch**: the PMIC torch LEDs are not wired. The shim drives the LM3643 through
  `/sys/devices/soc.0/qcom,camera-flash.79/flashled{1,2}` and refuses while a camera is open.
- **Screen recording fails**: the AVC decoder announced level 4, too low for the screen size. Raised to
  5.1, not confirmed yet.

## Framework

- **system_server loops after a memory report**: libmeminfo aborts without the GPU eBPF map
  (`patches/system_memory_libmeminfo.patch`).
- **GPS without assistance data**: Android 16 reads the PSDS servers from `/vendor/etc/gps_debug.conf`,
  not from `gps.conf`.

## Fingerprint and lock screen

The fingerprint TA checks auth tokens with the key of the keymaster TA. The gatekeeper blob is patched so
that loading its own TA (`kmota`) fails and it falls back to the keymaster TA. Remove the lock screen
credential before changing this, or the phone can no longer be unlocked.

## To do

SELinux enforcing (labels for the radio wrapper and the torch nodes), remove `WITH_ADB_INSECURE` and the
kernel debug options, get a stable mobile network, test hotspot, headset and GPS, NFC card emulation.
