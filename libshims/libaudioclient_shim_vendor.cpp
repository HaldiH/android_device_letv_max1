/*
 * Vendor-side AudioSystem stubs for libril-qc-qmi-1.so (max1, 23.2).
 *
 * The RIL blob imports three android::AudioSystem functions from libaudioclient,
 * a platform library that vendor processes can no longer load. Without them rild
 * exits at dlopen. Voice routing parameters coming from the RIL are dropped here:
 * TODO check in-call audio (the audio HAL gets the call state from telecom).
 */
#include <log/log.h>
#include <utils/Errors.h>
#include <utils/String8.h>

namespace android {

typedef void (*audio_error_callback)(int err);

class AudioSystem {
  public:
    static status_t setParameters(int ioHandle, const String8& keyValuePairs);
    static String8 getParameters(int ioHandle, const String8& keys);
    static void setErrorCallback(audio_error_callback cb);
};

status_t AudioSystem::setParameters(int, const String8& keyValuePairs) {
    ALOGI("ril AudioSystem::setParameters(%s) ignored", keyValuePairs.c_str());
    return OK;
}

String8 AudioSystem::getParameters(int, const String8& keys) {
    ALOGI("ril AudioSystem::getParameters(%s) ignored", keys.c_str());
    return String8("");
}

void AudioSystem::setErrorCallback(audio_error_callback) {}

}  // namespace android
