#include <CoreAudio/CoreAudio.h>
#include <CoreAudio/AudioHardware.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <math.h>

static AudioDeviceID findDevice(void) {
  AudioObjectPropertyAddress addr = {kAudioHardwarePropertyDevices,
                                     kAudioObjectPropertyScopeGlobal,
                                     kAudioObjectPropertyElementMain};
  UInt32 size = 0;
  if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &addr, 0, NULL, &size) != noErr) return 0;
  UInt32 count = size / sizeof(AudioDeviceID);
  AudioDeviceID ids[64];
  if (count > 64) count = 64;
  if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &addr, 0, NULL, &size, ids) != noErr) return 0;
  for (UInt32 i = 0; i < count; i++) {
    CFStringRef name = NULL;
    UInt32 s = sizeof(name);
    AudioObjectPropertyAddress na = {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal,
                                     kAudioObjectPropertyElementMain};
    if (AudioObjectGetPropertyData(ids[i], &na, 0, NULL, &s, &name) != noErr) continue;
    char buf[256] = {0};
    if (name) CFStringGetCString(name, buf, sizeof(buf), kCFStringEncodingUTF8);
    int match = strstr(buf, "AMON") != NULL;
    if (name) CFRelease(name);
    if (match) return ids[i];
  }
  return 0;
}

static volatile int gCallbacks = 0;
static volatile double gSum = 0;
static volatile float gPeak = 0;
static volatile UInt64 gFrames = 0;

static OSStatus ioProc(AudioObjectID device, const AudioTimeStamp* now,
                       const AudioBufferList* inputData, const AudioTimeStamp* inputTime,
                       AudioBufferList* outputData, const AudioTimeStamp* outputTime,
                       void* clientData) {
  gCallbacks++;
  if (inputData && inputData->mNumberBuffers > 0) {
    UInt32 frames = inputData->mBuffers[0].mDataByteSize / sizeof(Float32);
    Float32* left = (Float32*)inputData->mBuffers[0].mData;
    Float32* right = inputData->mNumberBuffers > 1 ? (Float32*)inputData->mBuffers[1].mData : left;
    for (UInt32 i = 0; i < frames; i++) {
      float l = left[i];
      float r = right[i];
      if (fabsf(l) > gPeak) gPeak = fabsf(l);
      if (fabsf(r) > gPeak) gPeak = fabsf(r);
      gSum += (double)l * l + (double)r * r;
    }
    gFrames += frames;
  }
  return noErr;
}

int main(void) {
  AudioDeviceID device = findDevice();
  if (!device) { printf("AMON device not found\n"); return 1; }
  printf("device=%u\n", device);

  AudioObjectPropertyAddress addr = {kAudioDevicePropertyNominalSampleRate,
                                     kAudioObjectPropertyScopeGlobal,
                                     kAudioObjectPropertyElementMain};
  Float64 rate = 0;
  UInt32 size = sizeof(rate);
  if (AudioObjectGetPropertyData(device, &addr, 0, NULL, &size, &rate) == noErr) {
    printf("sample rate=%.0f\n", rate);
  }

  addr.mSelector = kAudioDevicePropertyStreams;
  addr.mScope = kAudioObjectPropertyScopeInput;
  size = 0;
  if (AudioObjectGetPropertyDataSize(device, &addr, 0, NULL, &size) == noErr) {
    printf("input streams size=%u count=%u\n", size, size / sizeof(AudioStreamID));
  }
  addr.mScope = kAudioObjectPropertyScopeOutput;
  size = 0;
  if (AudioObjectGetPropertyDataSize(device, &addr, 0, NULL, &size) == noErr) {
    printf("output streams size=%u count=%u\n", size, size / sizeof(AudioStreamID));
  }

  addr.mSelector = kAudioDevicePropertyVolumeScalar;
  addr.mScope = kAudioObjectPropertyScopeOutput;
  addr.mElement = kAudioObjectPropertyElementMain;
  Float32 volume = 0.5f;
  OSStatus st = AudioObjectSetPropertyData(device, &addr, 0, NULL, sizeof(volume), &volume);
  printf("set volume %.2f -> %d\n", volume, st);
  addr.mSelector = kAudioDevicePropertyPlayThru;
  UInt32 monitor = 1;
  st = AudioObjectSetPropertyData(device, &addr, 0, NULL, sizeof(monitor), &monitor);
  printf("set playthru -> %d\n", st);

  AudioDeviceIOProcID procID = NULL;
  st = AudioDeviceCreateIOProcID(device, ioProc, NULL, &procID);
  printf("create IOProc -> %d\n", st);
  if (st != noErr) return 1;
  st = AudioDeviceStart(device, procID);
  printf("start -> %d\n", st);
  sleep(2);
  AudioDeviceStop(device, procID);
  AudioDeviceDestroyIOProcID(device, procID);
  double rms = gFrames ? sqrt(gSum / (gFrames * 2)) : 0;
  printf("callbacks=%d frames=%llu rms=%.6f peak=%.6f\n", gCallbacks,
         (unsigned long long)gFrames, rms, gPeak);
  return 0;
}
