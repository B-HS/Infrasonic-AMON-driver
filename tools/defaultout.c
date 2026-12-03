#include <CoreAudio/AudioHardware.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static AudioDeviceID findNamed(const char* needle) {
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
    int match = strstr(buffer, needle) != NULL;
    if (name) CFRelease(name);
    if (match) return ids[i];
  }
  return 0;
}

static AudioDeviceID getDefault(AudioObjectPropertySelector selector) {
  AudioDeviceID device = 0;
  UInt32 size = sizeof(device);
  AudioObjectPropertyAddress address = {selector, kAudioObjectPropertyScopeGlobal,
                                        kAudioObjectPropertyElementMain};
  if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &address, 0, NULL, &size, &device) !=
      noErr) {
    return 0;
  }
  return device;
}

static void setDefault(AudioObjectPropertySelector selector, AudioDeviceID device) {
  AudioObjectPropertyAddress address = {selector, kAudioObjectPropertyScopeGlobal,
                                        kAudioObjectPropertyElementMain};
  AudioObjectSetPropertyData(kAudioObjectSystemObject, &address, 0, NULL, sizeof(device), &device);
}

static void show(void) {
  printf("default output=%u system=%u\n",
         getDefault(kAudioHardwarePropertyDefaultOutputDevice),
         getDefault(kAudioHardwarePropertyDefaultSystemOutputDevice));
}

static int saveDefaults(void) {
  FILE* file = fopen("/tmp/amon-default.out", "w");
  if (!file) return 0;
  fprintf(file, "%u %u\n", getDefault(kAudioHardwarePropertyDefaultOutputDevice),
          getDefault(kAudioHardwarePropertyDefaultSystemOutputDevice));
  fclose(file);
  return 1;
}

static int restoreDefaults(void) {
  FILE* file = fopen("/tmp/amon-default.out", "r");
  if (!file) return 0;
  unsigned output = 0;
  unsigned system = 0;
  int count = fscanf(file, "%u %u", &output, &system);
  fclose(file);
  if (count != 2) return 0;
  if (output) setDefault(kAudioHardwarePropertyDefaultOutputDevice, output);
  if (system) setDefault(kAudioHardwarePropertyDefaultSystemOutputDevice, system);
  return 1;
}

int main(int argc, char** argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: defaultout amon|restore|show\n");
    return 1;
  }
  if (strcmp(argv[1], "show") == 0) {
    show();
    return 0;
  }
  if (strcmp(argv[1], "restore") == 0) {
    if (!restoreDefaults()) return 1;
    sleep(1);
    show();
    return 0;
  }
  AudioDeviceID device = findNamed(argv[1]);
  if (!device) {
    fprintf(stderr, "device not found: %s\n", argv[1]);
    return 1;
  }
  if (!saveDefaults()) return 1;
  setDefault(kAudioHardwarePropertyDefaultOutputDevice, device);
  setDefault(kAudioHardwarePropertyDefaultSystemOutputDevice, device);
  sleep(1);
  show();
  return 0;
}
