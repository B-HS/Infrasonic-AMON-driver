#include <CoreAudio/CoreAudio.h>
#include <CoreAudio/AudioHardware.h>
#include <stdio.h>
#include <string.h>

static AudioDeviceID findDevice(void) {
  AudioObjectPropertyAddress addr = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
  UInt32 size = 0;
  AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &addr, 0, NULL, &size);
  AudioDeviceID ids[64]; UInt32 count = size / sizeof(AudioDeviceID); if (count > 64) count = 64;
  AudioObjectGetPropertyData(kAudioObjectSystemObject, &addr, 0, NULL, &size, ids);
  for (UInt32 i = 0; i < count; i++) {
    CFStringRef name = NULL; UInt32 s = sizeof(name);
    AudioObjectPropertyAddress na = {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    if (AudioObjectGetPropertyData(ids[i], &na, 0, NULL, &s, &name) != noErr) continue;
    char buf[256] = {0}; if (name) CFStringGetCString(name, buf, sizeof(buf), kCFStringEncodingUTF8);
    int m = strstr(buf, "AMON") != NULL; if (name) CFRelease(name);
    if (m) return ids[i];
  }
  return 0;
}

static void getU32(AudioDeviceID d, OSType sel, const char* label) {
  AudioObjectPropertyAddress a = {sel, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
  UInt32 v = 0; UInt32 s = sizeof(v);
  OSStatus st = AudioObjectGetPropertyData(d, &a, 0, NULL, &s, &v);
  printf("%s get: st=%d value=%u size=%u\n", label, st, v, s);
}
static void setU32(AudioDeviceID d, OSType sel, UInt32 v, const char* label) {
  AudioObjectPropertyAddress a = {sel, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
  OSStatus st = AudioObjectSetPropertyData(d, &a, 0, NULL, sizeof(v), &v);
  printf("%s set %u: st=%d\n", label, v, st);
}

int main(void) {
  AudioDeviceID d = findDevice();
  if (!d) { printf("no AMON\n"); return 1; }
  printf("device=%u\n", d);
  AudioObjectPropertyAddress a = {'avol', kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
  Float32 v = 0; UInt32 s = sizeof(v);
  printf("avol get st=%d\n", AudioObjectGetPropertyData(d, &a, 0, NULL, &s, &v));
  printf("avol value=%.3f\n", v);
  a.mSelector = 'alev'; Float32 levels[4] = {0}; s = sizeof(levels);
  printf("alev get st=%d\n", AudioObjectGetPropertyData(d, &a, 0, NULL, &s, levels));
  printf("levels=%.4f %.4f %.4f %.4f\n", levels[0], levels[1], levels[2], levels[3]);
  getU32(d, 'aomt', "aomt"); getU32(d, 'aimt', "aimt"); getU32(d, 'aisr', "aisr"); getU32(d, 'amon', "amon");
  setU32(d, 'avol', 0x3f000000, "avol(float bits 0.5)");
  setU32(d, 'aomt', 0, "aomt"); setU32(d, 'aimt', 0, "aimt");
  setU32(d, 'aisr', 1, "aisr"); setU32(d, 'amon', 1, "amon");
  getU32(d, 'aisr', "aisr"); getU32(d, 'amon', "amon");
  return 0;
}
