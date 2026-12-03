#include <CoreAudio/AudioHardware.h>
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CoreFoundation.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

extern "C" void* CreateAmonHAL(CFAllocatorRef, CFUUIDRef);

static OSStatus hostPropertiesChanged(AudioServerPlugInHostRef, AudioObjectID, UInt32,
                                      const AudioObjectPropertyAddress*) {
  return noErr;
}
static OSStatus hostCopyFromStorage(AudioServerPlugInHostRef, CFStringRef,
                                    CFPropertyListRef* outData) {
  if (outData) *outData = nullptr;
  return noErr;
}
static OSStatus hostWriteToStorage(AudioServerPlugInHostRef, CFStringRef, CFPropertyListRef) {
  return noErr;
}
static OSStatus hostDeleteFromStorage(AudioServerPlugInHostRef, CFStringRef) { return noErr; }
static OSStatus hostRequestConfigurationChange(AudioServerPlugInHostRef, AudioObjectID, UInt64,
                                               void*) {
  return noErr;
}

int main() {
  AudioServerPlugInHostInterface host = {};
  host.PropertiesChanged = hostPropertiesChanged;
  host.CopyFromStorage = hostCopyFromStorage;
  host.WriteToStorage = hostWriteToStorage;
  host.DeleteFromStorage = hostDeleteFromStorage;
  host.RequestDeviceConfigurationChange = hostRequestConfigurationChange;

  void* raw = CreateAmonHAL(kCFAllocatorDefault, kAudioServerPlugInTypeUUID);
  if (!raw) { printf("factory returned null\n"); return 1; }
  auto driverRef = (AudioServerPlugInDriverRef)raw;
  auto* driver = *driverRef;
  printf("driver=%p interface=%p\n", (void*)driverRef, (void*)driver);

  OSStatus status = driver->Initialize(driverRef, &host);
  printf("Initialize: %d\n", status);
  AudioServerPlugInClientInfo client = {};
  client.mClientID = 1;
  client.mProcessID = 0;
  AudioObjectID deviceID = 0;
  status = driver->CreateDevice(driverRef, nullptr, &client, &deviceID);
  printf("CreateDevice: %d device=%u\n", status, deviceID);

  AudioObjectPropertyAddress address = {kAudioPlugInPropertyDeviceList,
                                        kAudioObjectPropertyScopeGlobal,
                                        kAudioObjectPropertyElementMain};
  AudioObjectID listed = 0;
  UInt32 size = sizeof(listed);
  status = driver->GetPropertyData(driverRef, kAudioObjectPlugInObject, 0, &address, 0, nullptr,
                                   sizeof(listed), &size, &listed);
  printf("DeviceList: %d listed=%u size=%u\n", status, listed, size);

  address.mSelector = kAudioObjectPropertyName;
  CFStringRef name = nullptr;
  size = sizeof(name);
  status = driver->GetPropertyData(driverRef, deviceID, 0, &address, 0, nullptr, sizeof(name),
                                   &size, &name);
  char buffer[256] = {};
  if (name) CFStringGetCString(name, buffer, sizeof(buffer), kCFStringEncodingUTF8);
  printf("DeviceName: %d %s\n", status, buffer);

  address.mSelector = kAudioDevicePropertyNominalSampleRate;
  Float64 rate = 0;
  size = sizeof(rate);
  status = driver->GetPropertyData(driverRef, deviceID, 0, &address, 0, nullptr, sizeof(rate),
                                   &size, &rate);
  printf("NominalRate: %d %.0f\n", status, rate);

  address.mSelector = kAudioStreamPropertyVirtualFormat;
  address.mScope = kAudioObjectPropertyScopeInput;
  AudioStreamBasicDescription format = {};
  size = sizeof(format);
  status = driver->GetPropertyData(driverRef, 3, 0, &address, 0, nullptr, sizeof(format), &size,
                                   &format);
  printf("InputFormat: %d rate=%.0f ch=%u bits=%u flags=0x%X\n", status, format.mSampleRate,
         format.mChannelsPerFrame, format.mBitsPerChannel, format.mFormatFlags);

  status = driver->StartIO(driverRef, deviceID, 1);
  printf("StartIO: %d\n", status);
  std::this_thread::sleep_for(std::chrono::milliseconds(500));

  const UInt32 frames = 512;
  std::vector<float> left(frames, 0.0f), right(frames, 0.0f);
  AudioBufferList* list = (AudioBufferList*)calloc(1, sizeof(AudioBufferList) + sizeof(AudioBuffer));
  list->mNumberBuffers = 2;
  list->mBuffers[0].mNumberChannels = 1;
  list->mBuffers[0].mDataByteSize = frames * sizeof(float);
  list->mBuffers[0].mData = left.data();
  list->mBuffers[1].mNumberChannels = 1;
  list->mBuffers[1].mDataByteSize = frames * sizeof(float);
  list->mBuffers[1].mData = right.data();

  AudioServerPlugInIOCycleInfo cycle = {};
  for (int i = 0; i < 5; i++) {
    status = driver->DoIOOperation(driverRef, deviceID, 3, 1,
                                   kAudioServerPlugInIOOperationReadInput, frames, &cycle, list,
                                   nullptr);
    float peak = 0;
    for (UInt32 f = 0; f < frames; f++) {
      peak = std::max(peak, std::fabs(left[f]));
      peak = std::max(peak, std::fabs(right[f]));
    }
    printf("ReadInput %d status=%d peak=%.6f sample0=%.6f\n", i, status, peak, left[0]);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }

  address.mSelector = kAudioDevicePropertyVolumeScalar;
  address.mScope = kAudioObjectPropertyScopeOutput;
  address.mElement = kAudioObjectPropertyElementMain;
  Float32 volume = 0.5f;
  status = driver->SetPropertyData(driverRef, deviceID, 0, &address, 0, nullptr, sizeof(volume),
                                   &volume);
  printf("SetVolume: %d\n", status);

  address.mSelector = kAudioDevicePropertyPlayThru;
  UInt32 monitor = 1;
  status = driver->SetPropertyData(driverRef, deviceID, 0, &address, 0, nullptr, sizeof(monitor),
                                   &monitor);
  printf("SetPlayThru: %d\n", status);

  status = driver->StopIO(driverRef, deviceID, 1);
  printf("StopIO: %d\n", status);
  driver->DestroyDevice(driverRef, deviceID);
  free(list);
  return 0;
}
