#include <CoreAudio/AudioHardware.h>
#include <stdio.h>
#include <string.h>

static AudioDeviceID findAMON(void) {
  AudioObjectPropertyAddress a = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                  kAudioObjectPropertyElementMain};
  UInt32 size = 0;
  AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, NULL, &size);
  AudioDeviceID ids[64];
  UInt32 count = size / sizeof(AudioDeviceID);
  if (count > 64) count = 64;
  AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &size, ids);
  for (UInt32 i = 0; i < count; i++) {
    CFStringRef name = NULL;
    UInt32 nameSize = sizeof(name);
    AudioObjectPropertyAddress na = {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal,
                                     kAudioObjectPropertyElementMain};
    if (AudioObjectGetPropertyData(ids[i], &na, 0, NULL, &nameSize, &name) != noErr) continue;
    char buffer[256] = {0};
    if (name) CFStringGetCString(name, buffer, sizeof(buffer), kCFStringEncodingUTF8);
    int match = strstr(buffer, "AMON") != NULL;
    if (name) CFRelease(name);
    if (match) return ids[i];
  }
  return 0;
}

static void printFormats(AudioObjectID stream, const char* label) {
  AudioObjectPropertyAddress a = {kAudioStreamPropertyAvailablePhysicalFormats,
                                  kAudioObjectPropertyScopeGlobal,
                                  kAudioObjectPropertyElementMain};
  UInt32 size = 0;
  OSStatus status = AudioObjectGetPropertyDataSize(stream, &a, 0, NULL, &size);
  UInt32 count = size / sizeof(AudioStreamRangedDescription);
  printf("%s available size=%u count=%u status=%d\n", label, size, count, (int)status);
  AudioStreamRangedDescription descriptions[16];
  if (count > 16) count = 16;
  status = AudioObjectGetPropertyData(stream, &a, 0, NULL, &size, descriptions);
  printf("%s available status=%d size=%u\n", label, (int)status, size);
  for (UInt32 i = 0; i < count; i++) {
    const AudioStreamBasicDescription* format = &descriptions[i].mFormat;
    printf("  range=%.1f..%.1f rate=%.1f ch=%u bits=%u bytesPerFrame=%u flags=0x%x\n",
           descriptions[i].mSampleRateRange.mMinimum,
           descriptions[i].mSampleRateRange.mMaximum, format->mSampleRate,
           format->mChannelsPerFrame, format->mBitsPerChannel, format->mBytesPerFrame,
           (unsigned)format->mFormatFlags);
  }
  AudioObjectPropertyAddress current = {kAudioStreamPropertyPhysicalFormat,
                                        kAudioObjectPropertyScopeGlobal,
                                        kAudioObjectPropertyElementMain};
  AudioStreamBasicDescription format = {0};
  size = sizeof(format);
  status = AudioObjectGetPropertyData(stream, &current, 0, NULL, &size, &format);
  printf("%s current status=%d rate=%.1f ch=%u\n", label, (int)status, format.mSampleRate,
         format.mChannelsPerFrame);
}

int main(void) {
  AudioDeviceID device = findAMON();
  if (!device) {
    printf("no AMON\n");
    return 1;
  }
  printf("device=%u\n", device);
  for (int direction = 0; direction < 2; direction++) {
    AudioObjectPropertyScope scope = direction ? kAudioObjectPropertyScopeInput
                                               : kAudioObjectPropertyScopeOutput;
    AudioObjectPropertyAddress a = {kAudioDevicePropertyStreams, scope,
                                    kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    AudioObjectGetPropertyDataSize(device, &a, 0, NULL, &size);
    AudioObjectID streams[8];
    UInt32 count = size / sizeof(AudioObjectID);
    if (count > 8) count = 8;
    AudioObjectGetPropertyData(device, &a, 0, NULL, &size, streams);
    printf("%s streams=%u\n", direction ? "input" : "output", count);
    for (UInt32 i = 0; i < count; i++) {
      printFormats(streams[i], direction ? "input" : "output");
    }
  }
  return 0;
}
