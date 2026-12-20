/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * max1: Android 6 ABI of android::CameraMetadata for the EUI 5.8 camera HAL.
 * In Android 6 the class had no vtable ({mBuffer, mLocked}); since Android 7
 * it derives from Parcelable, so the HAL's inline-constructed objects are
 * misread by the Android 11 libcamera_client. The HAL's DT_NEEDED
 * libcamera_client.so is patched to libcamera_clien6.so (this library),
 * which re-exports the rest of libcamera_client through its own dependency.
 */
#define LOG_TAG "CameraMetadataA6"
#include <log/log.h>
#include <system/camera_metadata.h>
#include <utils/String8.h>

namespace android {

class CameraMetadata {
  public:
    CameraMetadata();
    CameraMetadata(const CameraMetadata &other);
    ~CameraMetadata();
    CameraMetadata &operator=(const camera_metadata_t *buffer);
    camera_metadata_t *release();
    size_t entryCount() const;
    bool exists(uint32_t tag) const;
    camera_metadata_entry_t find(uint32_t tag);
    camera_metadata_ro_entry_t find(uint32_t tag) const;
    status_t append(const CameraMetadata &other);
    status_t update(uint32_t tag, const uint8_t *data, size_t count);
    status_t update(uint32_t tag, const int32_t *data, size_t count);
    status_t update(uint32_t tag, const float *data, size_t count);
    status_t update(uint32_t tag, const int64_t *data, size_t count);
    status_t update(uint32_t tag, const double *data, size_t count);
    status_t update(uint32_t tag, const camera_metadata_rational_t *data, size_t count);
    status_t update(uint32_t tag, const String8 &string);

  private:
    void clear();
    status_t resizeIfNeeded(size_t extraEntries, size_t extraData);
    status_t checkType(uint32_t tag, uint8_t expectedType);
    status_t updateImpl(uint32_t tag, const void *data, size_t count);

    camera_metadata_t *mBuffer;
    bool mLocked;
};

CameraMetadata::CameraMetadata() : mBuffer(nullptr), mLocked(false) {}

CameraMetadata::CameraMetadata(const CameraMetadata &other) : mLocked(false) {
    mBuffer = other.mBuffer ? clone_camera_metadata(other.mBuffer) : nullptr;
}

CameraMetadata::~CameraMetadata() {
    mLocked = false;
    clear();
}

void CameraMetadata::clear() {
    if (mLocked) return;
    if (mBuffer) {
        free_camera_metadata(mBuffer);
        mBuffer = nullptr;
    }
}

CameraMetadata &CameraMetadata::operator=(const camera_metadata_t *buffer) {
    if (mLocked) {
        ALOGE("%s: locked", __func__);
        return *this;
    }
    if (buffer != mBuffer) {
        camera_metadata_t *newBuffer = buffer ? clone_camera_metadata(buffer) : nullptr;
        clear();
        mBuffer = newBuffer;
    }
    return *this;
}

camera_metadata_t *CameraMetadata::release() {
    if (mLocked) return nullptr;
    camera_metadata_t *released = mBuffer;
    mBuffer = nullptr;
    return released;
}

size_t CameraMetadata::entryCount() const {
    return mBuffer ? get_camera_metadata_entry_count(mBuffer) : 0;
}

bool CameraMetadata::exists(uint32_t tag) const {
    camera_metadata_ro_entry entry;
    return mBuffer && find_camera_metadata_ro_entry(mBuffer, tag, &entry) == 0;
}

camera_metadata_entry_t CameraMetadata::find(uint32_t tag) {
    camera_metadata_entry entry;
    if (mLocked || !mBuffer || find_camera_metadata_entry(mBuffer, tag, &entry) != 0) {
        entry.count = 0;
        entry.data.u8 = nullptr;
    }
    return entry;
}

camera_metadata_ro_entry_t CameraMetadata::find(uint32_t tag) const {
    camera_metadata_ro_entry entry;
    if (!mBuffer || find_camera_metadata_ro_entry(mBuffer, tag, &entry) != 0) {
        entry.count = 0;
        entry.data.u8 = nullptr;
    }
    return entry;
}

status_t CameraMetadata::resizeIfNeeded(size_t extraEntries, size_t extraData) {
    if (mBuffer == nullptr) {
        mBuffer = allocate_camera_metadata(extraEntries * 2, extraData * 2);
        return mBuffer ? OK : NO_MEMORY;
    }
    size_t currentEntryCount = get_camera_metadata_entry_count(mBuffer);
    size_t currentEntryCap = get_camera_metadata_entry_capacity(mBuffer);
    size_t newEntryCount = currentEntryCount + extraEntries;
    newEntryCount = (newEntryCount > currentEntryCap) ? newEntryCount * 2 : currentEntryCap;

    size_t currentDataCount = get_camera_metadata_data_count(mBuffer);
    size_t currentDataCap = get_camera_metadata_data_capacity(mBuffer);
    size_t newDataCount = currentDataCount + extraData;
    newDataCount = (newDataCount > currentDataCap) ? newDataCount * 2 : currentDataCap;

    if (newEntryCount > currentEntryCap || newDataCount > currentDataCap) {
        camera_metadata_t *oldBuffer = mBuffer;
        mBuffer = allocate_camera_metadata(newEntryCount, newDataCount);
        if (mBuffer == nullptr) {
            mBuffer = oldBuffer;
            return NO_MEMORY;
        }
        if (append_camera_metadata(mBuffer, oldBuffer) != OK) {
            free_camera_metadata(mBuffer);
            mBuffer = oldBuffer;
            return BAD_VALUE;
        }
        free_camera_metadata(oldBuffer);
    }
    return OK;
}

status_t CameraMetadata::append(const CameraMetadata &other) {
    if (mLocked) return INVALID_OPERATION;
    if (!other.mBuffer) return OK;
    size_t extraEntries = get_camera_metadata_entry_count(other.mBuffer);
    size_t extraData = get_camera_metadata_data_count(other.mBuffer);
    status_t res = resizeIfNeeded(extraEntries, extraData);
    if (res != OK) return res;
    return append_camera_metadata(mBuffer, other.mBuffer);
}

status_t CameraMetadata::checkType(uint32_t tag, uint8_t expectedType) {
    int tagType = get_camera_metadata_tag_type(tag);
    if (tagType == -1) {
        ALOGE("Update metadata entry: Unknown tag %d", tag);
        return INVALID_OPERATION;
    }
    if (tagType != expectedType) {
        ALOGE("Mismatched tag type for tag %#x: expected %d, got %d", tag, expectedType, tagType);
        return INVALID_OPERATION;
    }
    return OK;
}

status_t CameraMetadata::updateImpl(uint32_t tag, const void *data, size_t count) {
    if (mLocked) return INVALID_OPERATION;
    int type = get_camera_metadata_tag_type(tag);
    if (type == -1) return BAD_VALUE;
    size_t data_size = calculate_camera_metadata_entry_data_size(type, count);
    status_t res = resizeIfNeeded(1, data_size);
    if (res != OK) return res;
    camera_metadata_entry_t entry;
    res = find_camera_metadata_entry(mBuffer, tag, &entry);
    if (res == NAME_NOT_FOUND) {
        res = add_camera_metadata_entry(mBuffer, tag, data, count);
    } else if (res == OK) {
        res = update_camera_metadata_entry(mBuffer, entry.index, data, count, nullptr);
    }
    return res;
}

#define UPDATE(T, TYPE)                                                        \
    status_t CameraMetadata::update(uint32_t tag, const T *data, size_t count) { \
        status_t res = checkType(tag, TYPE);                                    \
        if (res != OK) return res;                                              \
        return updateImpl(tag, data, count);                                    \
    }
UPDATE(uint8_t, TYPE_BYTE)
UPDATE(int32_t, TYPE_INT32)
UPDATE(float, TYPE_FLOAT)
UPDATE(int64_t, TYPE_INT64)
UPDATE(double, TYPE_DOUBLE)
UPDATE(camera_metadata_rational_t, TYPE_RATIONAL)

status_t CameraMetadata::update(uint32_t tag, const String8 &string) {
    status_t res = checkType(tag, TYPE_BYTE);
    if (res != OK) return res;
    return updateImpl(tag, (const void *)string.string(), string.size() + 1);
}

}  // namespace android
