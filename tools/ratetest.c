#include <CoreAudio/AudioHardware.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static AudioDeviceID findAMON(void) {
  AudioObjectPropertyAddress a = {kAudioHardwarePropertyDevices,
                                  kAudioObjectPropertyScopeGlobal,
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
    AudioObjectPropertyAddress na = {kAudioObjectPropertyName,
                                     kAudioObjectPropertyScopeGlobal,
                                     kAudioObjectPropertyElementMain};
    if (AudioObjectGetPropertyData(ids[i], &na, 0, NULL, &nameSize, &name) != noErr) {
      continue;
    }
    char buffer[256] = {0};
    if (name) CFStringGetCString(name, buffer, sizeof(buffer), kCFStringEncodingUTF8);
    int match = strstr(buffer, "AMON") != NULL;
    if (name) CFRelease(name);
    if (match) return ids[i];
  }
  return 0;
}

static void showRate(AudioDeviceID device) {
  AudioObjectPropertyAddress rate = {kAudioDevicePropertyNominalSampleRate,
                                     kAudioObjectPropertyScopeGlobal,
                                     kAudioObjectPropertyElementMain};
  Float64 value = 0;
  UInt32 size = sizeof(value);
  if (AudioObjectGetPropertyData(device, &rate, 0, NULL, &size, &value) == noErr) {
    printf("rate=%.1f\n", value);
  } else {
    printf("rate query failed\n");
  }
  AudioObjectPropertyAddress buffer = {kAudioDevicePropertyBufferFrameSize,
                                       kAudioObjectPropertyScopeGlobal,
                                       kAudioObjectPropertyElementMain};
  UInt32 frames = 0;
  size = sizeof(frames);
  if (AudioObjectGetPropertyData(device, &buffer, 0, NULL, &size, &frames) == noErr) {
    printf("buffer=%u\n", frames);
  }
  AudioObjectPropertyAddress available = {kAudioDevicePropertyAvailableNominalSampleRates,
                                          kAudioObjectPropertyScopeGlobal,
                                          kAudioObjectPropertyElementMain};
  size = 0;
  if (AudioObjectGetPropertyDataSize(device, &available, 0, NULL, &size) == noErr) {
    AudioValueRange ranges[16];
    UInt32 count = size / sizeof(AudioValueRange);
    printf("available size=%u count=%u\n", size, count);
    if (count > 16) count = 16;
    OSStatus st = AudioObjectGetPropertyData(device, &available, 0, NULL, &size, ranges);
    printf("available status=%d size=%u\n", (int)st, size);
    for (UInt32 i = 0; i < count; i++) {
      printf("available=%.1f..%.1f\n", ranges[i].mMinimum, ranges[i].mMaximum);
    }
  }
}

static int setRate(AudioDeviceID device, double rate) {
  AudioObjectPropertyAddress address = {kAudioDevicePropertyNominalSampleRate,
                                        kAudioObjectPropertyScopeGlobal,
                                        kAudioObjectPropertyElementMain};
  Float64 value = rate;
  OSStatus status = AudioObjectSetPropertyData(device, &address, 0, NULL, sizeof(value), &value);
  printf("set rate %.1f -> %d\n", rate, (int)status);
  return status == noErr;
}

static int setBuffer(AudioDeviceID device, unsigned frames) {
  AudioObjectPropertyAddress address = {kAudioDevicePropertyBufferFrameSize,
                                        kAudioObjectPropertyScopeGlobal,
                                        kAudioObjectPropertyElementMain};
  UInt32 value = frames;
  OSStatus status = AudioObjectSetPropertyData(device, &address, 0, NULL, sizeof(value), &value);
  printf("set buffer %u -> %d\n", frames, (int)status);
  return status == noErr;
}

int main(int argc, char** argv) {
  AudioDeviceID device = findAMON();
  if (!device) {
    printf("AMON not found\n");
    return 1;
  }
  showRate(device);
  if (argc > 1) {
    double rate = strtod(argv[1], NULL);
    if (rate > 0) {
      if (!setRate(device, rate)) return 1;
      usleep(500000);
      showRate(device);
    }
  }
  if (argc > 2) {
    unsigned frames = (unsigned)strtoul(argv[2], NULL, 0);
    if (frames > 0) {
      if (!setBuffer(device, frames)) return 1;
      usleep(200000);
      showRate(device);
    }
  }
  return 0;
}
