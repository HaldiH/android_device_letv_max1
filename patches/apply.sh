#!/bin/bash
# Apply the patches to the other repositories of the tree (revision each one was made on in comment).
set -e
D=$(cd "$(dirname "$0")" && pwd); T=$(cd "$D/../../../.." && pwd)
git -C "$T/device/lineage/sepolicy" apply "$D/device_lineage_sepolicy.patch"  # 96a7247e48d7
git -C "$T/device/qcom/sepolicy-legacy" apply "$D/device_qcom_sepolicy-legacy.patch"  # 7353beddf7f4
git -C "$T/hardware/lineage/interfaces" apply "$D/hardware_lineage_interfaces.patch"  # 805d25348106
git -C "$T/hardware/qcom-caf/msm8994/display" apply "$D/hardware_qcom-caf_msm8994_display.patch"  # 7d157616d316
git -C "$T/hardware/qcom-caf/msm8994/media" apply "$D/hardware_qcom-caf_msm8994_media.patch"  # bace0baf8ba1
git -C "$T/system/memory/libmeminfo" apply "$D/system_memory_libmeminfo.patch"  # 49326ec942a0
