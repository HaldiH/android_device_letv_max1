# max1: the camera HAL (camera.msm8994), mm-camera-interface and
# mm-jpeg-interface are EUI 5.8 blobs (vendor/letv/max1) matching the EUI
# mm-qcamera-daemon. Only build the parts still used from source.
include $(call all-named-subdir-makefiles,mm-image-codec proximity)
