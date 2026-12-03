#include <CoreAudio/AudioHardware.h>
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CoreFoundation.h>
#include <fcntl.h>
#include <mach/mach_time.h>
#include <os/log.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "control/amon_control.h"
#include "control/amon_shared.h"
#include "midi/amon_midi.h"
#include "usb/amon_usb.h"

namespace amon {

static os_log_t gLog = nullptr;

__attribute__((constructor)) static void amonhal_loaded() {
  if (!gLog) gLog = os_log_create("com.amon.hal", "driver");
  os_log(gLog, "AmonHAL bundle loaded");
}

constexpr AudioObjectID kObjectID_PlugIn = kAudioObjectPlugInObject;
constexpr AudioObjectID kObjectID_Box = 2;
constexpr AudioObjectID kObjectID_Device = 3;
constexpr AudioObjectID kObjectID_Stream_Input = 4;
constexpr AudioObjectID kObjectID_Stream_Output = 5;

constexpr UInt64 kConfigChange_SampleRate = 1;

constexpr double kSupportedRates[] = {44100.0, 48000.0, 88200.0, 96000.0};
constexpr size_t kSupportedRateCount = sizeof(kSupportedRates) / sizeof(kSupportedRates[0]);

constexpr UInt32 kDefaultBufferFrames = 512;
constexpr UInt32 kMinBufferFrames = 64;
constexpr UInt32 kMaxBufferFrames = 4096;

bool isInputScope(AudioObjectPropertyScope scope) {
  return scope == kAudioObjectPropertyScopeInput;
}
bool isOutputScope(AudioObjectPropertyScope scope) {
  return scope == kAudioObjectPropertyScopeOutput;
}

AudioStreamBasicDescription makeFormat(Float64 rate) {
  AudioStreamBasicDescription format = {};
  format.mSampleRate = rate;
  format.mFormatID = kAudioFormatLinearPCM;
  format.mFormatFlags =
      kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked | kAudioFormatFlagsNativeEndian;
  format.mBytesPerPacket = 4 * 2;
  format.mFramesPerPacket = 1;
  format.mBytesPerFrame = 4 * 2;
  format.mChannelsPerFrame = 2;
  format.mBitsPerChannel = 32;
  return format;
}

class Driver {
 public:
  Driver();
  ~Driver();
  static Driver& instance();

  AudioServerPlugInDriverInterface* interface() { return &interface_; }

  OSStatus initialize(AudioServerPlugInHostRef host);
  OSStatus createDevice(CFDictionaryRef, const AudioServerPlugInClientInfo*, AudioObjectID*);
  OSStatus destroyDevice(AudioObjectID);
  OSStatus addDeviceClient(AudioObjectID, const AudioServerPlugInClientInfo*);
  OSStatus removeDeviceClient(AudioObjectID, const AudioServerPlugInClientInfo*);
  OSStatus performConfigurationChange(AudioObjectID, UInt64, void*);
  OSStatus abortConfigurationChange(AudioObjectID, UInt64, void*);

  Boolean hasProperty(AudioObjectID, const AudioObjectPropertyAddress&);
  OSStatus isPropertySettable(AudioObjectID, const AudioObjectPropertyAddress&, Boolean*);
  OSStatus getPropertyDataSize(AudioObjectID, const AudioObjectPropertyAddress&, UInt32,
                               const void*, UInt32*);
  OSStatus getPropertyData(AudioObjectID, const AudioObjectPropertyAddress&, UInt32, const void*,
                           UInt32, UInt32*, void*);
  OSStatus setPropertyData(AudioObjectID, const AudioObjectPropertyAddress&, UInt32, const void*,
                           UInt32, const void*);

  OSStatus startIO(AudioObjectID, UInt32);
  OSStatus stopIO(AudioObjectID, UInt32);
  OSStatus getZeroTimeStamp(AudioObjectID, UInt32, Float64*, UInt64*, UInt64*);
  Boolean willDoIOOperation(AudioObjectID, UInt32, UInt32);
  OSStatus doIOOperation(AudioObjectID, AudioObjectID, UInt32, UInt32, UInt32,
                         const AudioServerPlugInIOCycleInfo&, void*, void*);

 private:
  bool ensureUSB();
  bool ensureStreaming();
  void controlLoop();
  void pollSharedState();
  void writeSharedLevels();

  AudioServerPlugInHostRef host_ = nullptr;
  AudioServerPlugInDriverInterface interface_ = {};
  std::atomic<ULONG> refCount_{1};

  USBDevice usb_;
  std::unique_ptr<MIDIBridge> midi_;
  std::mutex stateMutex_;
  std::condition_variable controlCV_;
  std::thread controlThread_;
  bool shutdown_ = false;
  bool needStream_ = false;

  std::atomic<bool> running_{false};
  AudioObjectID deviceID_ = 0;
  Float64 nominalRate_ = 48000.0;
  UInt32 bufferFrames_ = kDefaultBufferFrames;

  float volumeLeft_ = 1.0f;
  float volumeRight_ = 1.0f;
  float inputGain_ = 1.0f;
  bool outputMuted_ = false;
  bool inputMuted_ = false;
  bool monitorEnabled_ = false;
  UInt32 inputSource_ = 0;
  bool boxAcquired_ = true;

  uint32_t lastSequence_ = 0;
  uint32_t levelSequence_ = 0;
  bool lastMonitor_ = false;
  bool lastInputMute_ = false;
  UInt32 lastSource_ = 0;
  bool dirty_ = false;
  bool codecInitialized_ = false;
  std::chrono::steady_clock::time_point nextCodecRetry_{};

  std::atomic<float> softwareVolumeLeft_{1.0f};
  std::atomic<float> softwareVolumeRight_{1.0f};
  std::atomic<float> softwareInputGain_{1.0f};
  std::atomic<bool> softwareOutputMute_{false};
  std::atomic<bool> softwareInputMute_{false};
  std::atomic<float> inputPeakLeft_{0.0f};
  std::atomic<float> inputPeakRight_{0.0f};
  std::atomic<float> outputPeakLeft_{0.0f};
  std::atomic<float> outputPeakRight_{0.0f};

  uint64_t anchorHostTime_ = 0;
  Float64 anchorSampleTime_ = 0.0;
  UInt64 seed_ = 1;
  uint32_t streamRate_ = 0;
};

Driver* gDriver = nullptr;
AudioServerPlugInDriverInterface* gInterface = nullptr;
AudioServerPlugInDriverRef gDriverRef = nullptr;

Driver& Driver::instance() {
  if (!gDriver) {
    static Driver driver;
    gDriver = &driver;
    gInterface = &driver.interface_;
    gDriverRef = &gInterface;
  }
  return *gDriver;
}

Driver::Driver() {
  interface_._reserved = nullptr;
  interface_.QueryInterface = [](void*, REFIID inUUID, LPVOID* outInterface) -> HRESULT {
    if (!outInterface) return E_NOINTERFACE;
    CFUUIDRef uuid = CFUUIDCreateFromUUIDBytes(kCFAllocatorDefault, inUUID);
    bool matches = false;
    if (uuid) {
      matches = CFEqual(uuid, kAudioServerPlugInDriverInterfaceUUID) || CFEqual(uuid, IUnknownUUID);
      CFRelease(uuid);
    }
    if (!matches) return E_NOINTERFACE;
    Driver::instance().refCount_.fetch_add(1);
    *outInterface = gDriverRef;
    return S_OK;
  };
  interface_.AddRef = [](void*) -> ULONG {
    return Driver::instance().refCount_.fetch_add(1) + 1;
  };
  interface_.Release = [](void*) -> ULONG {
    return Driver::instance().refCount_.fetch_sub(1) - 1;
  };
  interface_.Initialize = [](AudioServerPlugInDriverRef, AudioServerPlugInHostRef host) {
    return Driver::instance().initialize(host);
  };
  interface_.CreateDevice = [](AudioServerPlugInDriverRef, CFDictionaryRef description,
                               const AudioServerPlugInClientInfo* client, AudioObjectID* id) {
    return Driver::instance().createDevice(description, client, id);
  };
  interface_.DestroyDevice = [](AudioServerPlugInDriverRef, AudioObjectID id) {
    return Driver::instance().destroyDevice(id);
  };
  interface_.AddDeviceClient = [](AudioServerPlugInDriverRef, AudioObjectID id,
                                  const AudioServerPlugInClientInfo* client) {
    return Driver::instance().addDeviceClient(id, client);
  };
  interface_.RemoveDeviceClient = [](AudioServerPlugInDriverRef, AudioObjectID id,
                                     const AudioServerPlugInClientInfo* client) {
    return Driver::instance().removeDeviceClient(id, client);
  };
  interface_.PerformDeviceConfigurationChange =
      [](AudioServerPlugInDriverRef, AudioObjectID id, UInt64 action, void* info) {
        return Driver::instance().performConfigurationChange(id, action, info);
      };
  interface_.AbortDeviceConfigurationChange =
      [](AudioServerPlugInDriverRef, AudioObjectID id, UInt64 action, void* info) {
        return Driver::instance().abortConfigurationChange(id, action, info);
      };
  interface_.HasProperty = [](AudioServerPlugInDriverRef, AudioObjectID id, pid_t,
                              const AudioObjectPropertyAddress* address) {
    return Driver::instance().hasProperty(id, *address);
  };
  interface_.IsPropertySettable = [](AudioServerPlugInDriverRef, AudioObjectID id, pid_t,
                                     const AudioObjectPropertyAddress* address,
                                     Boolean* settable) {
    return Driver::instance().isPropertySettable(id, *address, settable);
  };
  interface_.GetPropertyDataSize =
      [](AudioServerPlugInDriverRef, AudioObjectID id, pid_t,
         const AudioObjectPropertyAddress* address, UInt32 qualifierSize, const void* qualifier,
         UInt32* size) {
        return Driver::instance().getPropertyDataSize(id, *address, qualifierSize, qualifier, size);
      };
  interface_.GetPropertyData =
      [](AudioServerPlugInDriverRef, AudioObjectID id, pid_t,
         const AudioObjectPropertyAddress* address, UInt32 qualifierSize, const void* qualifier,
         UInt32 dataSize, UInt32* outSize, void* data) {
        return Driver::instance().getPropertyData(id, *address, qualifierSize, qualifier, dataSize,
                                                  outSize, data);
      };
  interface_.SetPropertyData =
      [](AudioServerPlugInDriverRef, AudioObjectID id, pid_t,
         const AudioObjectPropertyAddress* address, UInt32 qualifierSize, const void* qualifier,
         UInt32 dataSize, const void* data) {
        return Driver::instance().setPropertyData(id, *address, qualifierSize, qualifier, dataSize,
                                                  data);
      };
  interface_.StartIO = [](AudioServerPlugInDriverRef, AudioObjectID id, UInt32 client) {
    return Driver::instance().startIO(id, client);
  };
  interface_.StopIO = [](AudioServerPlugInDriverRef, AudioObjectID id, UInt32 client) {
    return Driver::instance().stopIO(id, client);
  };
  interface_.GetZeroTimeStamp = [](AudioServerPlugInDriverRef, AudioObjectID id, UInt32 client,
                                   Float64* sampleTime, UInt64* hostTime, UInt64* seed) {
    return Driver::instance().getZeroTimeStamp(id, client, sampleTime, hostTime, seed);
  };
  interface_.WillDoIOOperation = [](AudioServerPlugInDriverRef, AudioObjectID id, UInt32 client,
                                    UInt32 operation, Boolean* willDo,
                                    Boolean* inPlace) -> OSStatus {
    bool result = Driver::instance().willDoIOOperation(id, client, operation);
    if (willDo) *willDo = result;
    if (inPlace) *inPlace = true;
    return noErr;
  };
  interface_.BeginIOOperation = [](AudioServerPlugInDriverRef, AudioObjectID, UInt32, UInt32,
                                   UInt32,
                                   const AudioServerPlugInIOCycleInfo*) -> OSStatus {
    return noErr;
  };
  interface_.DoIOOperation = [](AudioServerPlugInDriverRef, AudioObjectID id, AudioObjectID stream,
                                UInt32 client, UInt32 operation, UInt32 frames,
                                const AudioServerPlugInIOCycleInfo* cycle, void* mainBuffer,
                                void* secondary) -> OSStatus {
    return Driver::instance().doIOOperation(id, stream, client, operation, frames, *cycle,
                                            mainBuffer, secondary);
  };
  interface_.EndIOOperation = [](AudioServerPlugInDriverRef, AudioObjectID, UInt32, UInt32, UInt32,
                                 const AudioServerPlugInIOCycleInfo*) -> OSStatus {
    return noErr;
  };
  controlThread_ = std::thread([this] { controlLoop(); });
}

Driver::~Driver() {
  {
    std::lock_guard<std::mutex> lock(stateMutex_);
    shutdown_ = true;
  }
  controlCV_.notify_all();
  if (controlThread_.joinable()) controlThread_.join();
  if (midi_) midi_->stop();
  usb_.close();
}

OSStatus Driver::initialize(AudioServerPlugInHostRef host) {
  host_ = host;
  if (!gLog) gLog = os_log_create("com.amon.hal", "driver");
  os_log(gLog, "Initialize");
  return noErr;
}

OSStatus Driver::createDevice(CFDictionaryRef, const AudioServerPlugInClientInfo*,
                              AudioObjectID* id) {
  deviceID_ = kObjectID_Device;
  if (id) *id = kObjectID_Device;
  return noErr;
}

OSStatus Driver::destroyDevice(AudioObjectID id) {
  if (id == kObjectID_Device) deviceID_ = 0;
  return noErr;
}

OSStatus Driver::addDeviceClient(AudioObjectID, const AudioServerPlugInClientInfo*) { return noErr; }
OSStatus Driver::removeDeviceClient(AudioObjectID, const AudioServerPlugInClientInfo*) {
  return noErr;
}

OSStatus Driver::performConfigurationChange(AudioObjectID id, UInt64 action, void* info) {
  if (id != kObjectID_Device) return kAudioHardwareBadObjectError;
  if (action == kConfigChange_SampleRate) {
    Float64 rate = (Float64)(uintptr_t)info;
    if (usb_.isStreaming()) {
      usb_.stopStreaming();
      streamRate_ = 0;
    }
    nominalRate_ = rate;
    if (running_.load()) ensureStreaming();
    if (host_) {
      AudioObjectPropertyAddress address = {kAudioDevicePropertyNominalSampleRate,
                                            kAudioObjectPropertyScopeGlobal,
                                            kAudioObjectPropertyElementMain};
      host_->PropertiesChanged(host_, id, 1, &address);
    }
  }
  return noErr;
}

OSStatus Driver::abortConfigurationChange(AudioObjectID, UInt64, void*) { return noErr; }

bool Driver::ensureUSB() {
  if (usb_.isOpen()) return true;
  auto devices = USBDevice::scan();
  if (devices.empty()) return false;
  return usb_.open(devices.front());
}

bool Driver::ensureStreaming() {
  if (!ensureUSB()) {
    os_log(gLog, "ensureStreaming: USB open failed");
    return false;
  }
  uint32_t rate = (uint32_t)llround(nominalRate_);
  if (usb_.isStreaming() && streamRate_ == rate) return true;
  if (usb_.isStreaming()) {
    usb_.stopStreaming();
    streamRate_ = 0;
  }
  if (!usb_.setSampleRate(rate)) {
    os_log(gLog, "ensureStreaming: setSampleRate %u failed", rate);
    return false;
  }
  if (!usb_.startStreaming(rate, 32, 4)) {
    os_log(gLog, "ensureStreaming: startStreaming %u failed", rate);
    return false;
  }
  os_log(gLog, "ensureStreaming: started at %u", rate);
  streamRate_ = rate;
  if (!midi_) {
    auto bridge = std::make_unique<MIDIBridge>(usb_);
    if (bridge->start()) {
      midi_ = std::move(bridge);
    }
  }
  if (running_.load()) usb_.inputRing().clear();
  return true;
}

void Driver::pollSharedState() {
  int fd = open(kSharedStatePath, O_RDONLY);
  if (fd < 0) return;
  SharedState state = {};
  ssize_t count = read(fd, &state, sizeof(state));
  close(fd);
  if (count != (ssize_t)sizeof(state) || state.magic != kSharedMagic ||
      state.version != kSharedVersion || state.sequence == lastSequence_) {
    return;
  }
  lastSequence_ = state.sequence;
  bool changed = false;
  {
    std::lock_guard<std::mutex> lock(stateMutex_);
    float left = std::clamp(state.volumeLeft, 0.0f, 1.0f);
    float right = std::clamp(state.volumeRight, 0.0f, 1.0f);
    if (std::fabs(left - volumeLeft_) > 0.001f ||
        std::fabs(right - volumeRight_) > 0.001f) {
      volumeLeft_ = left;
      volumeRight_ = right;
      softwareVolumeLeft_.store(left);
      softwareVolumeRight_.store(right);
      changed = true;
    }
    float inputGain = std::clamp(state.inputGain, 0.0f, 1.0f);
    if (std::fabs(inputGain - inputGain_) > 0.001f) {
      inputGain_ = inputGain;
      softwareInputGain_.store(inputGain);
      changed = true;
    }
    bool outputMute = state.outputMute != 0;
    if (outputMute != outputMuted_) {
      outputMuted_ = outputMute;
      softwareOutputMute_.store(outputMute);
      changed = true;
    }
    bool inputMute = state.inputMute != 0;
    if (inputMute != inputMuted_) {
      inputMuted_ = inputMute;
      softwareInputMute_.store(inputMute);
      changed = true;
    }
    UInt32 source = state.inputSource;
    if (source > 2) source = 0;
    if (source != inputSource_) {
      inputSource_ = source;
      changed = true;
    }
    bool monitor = state.monitor != 0;
    if (monitor != monitorEnabled_) {
      monitorEnabled_ = monitor;
      changed = true;
    }
    if (changed) dirty_ = true;
  }
  if (changed) controlCV_.notify_one();
}

void Driver::writeSharedLevels() {
  SharedLevels levels = {};
  levels.magic = kSharedMagic;
  levels.sequence = ++levelSequence_;
  levels.inputLeft = inputPeakLeft_.load();
  levels.inputRight = inputPeakRight_.load();
  levels.outputLeft = outputPeakLeft_.load();
  levels.outputRight = outputPeakRight_.load();
  int fd = open(kSharedLevelsPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return;
  ssize_t written = write(fd, &levels, sizeof(levels));
  close(fd);
  (void)written;
}

void Driver::controlLoop() {
  while (true) {
    pollSharedState();
    writeSharedLevels();

    std::unique_lock<std::mutex> lock(stateMutex_);
    controlCV_.wait_for(lock, std::chrono::milliseconds(50),
                        [this] { return shutdown_ || needStream_ || dirty_; });
    if (shutdown_) break;

    bool monitor = monitorEnabled_;
    bool inputMute = inputMuted_;
    UInt32 source = inputSource_;
    dirty_ = false;
    bool sourceChanged = source != lastSource_;
    bool monitorChanged = monitor != lastMonitor_;
    bool inputMuteChanged = inputMute != lastInputMute_;
    lastSource_ = source;
    lastMonitor_ = monitor;
    lastInputMute_ = inputMute;
    lock.unlock();

    if (!usb_.isStreaming()) {
      codecInitialized_ = false;
      continue;
    }
    if (!codecInitialized_) {
      auto now = std::chrono::steady_clock::now();
      if (now < nextCodecRetry_) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        continue;
      }
      InputSource input = InputSource::Line;
      if (source == 1) input = InputSource::Mic;
      if (source == 2) input = InputSource::Aux;
      bool initOk = initializeCodec(usb_, 1000);
      bool dacOk = setOutputVolume(usb_, 0xFF, 0xFF, false, 1000);
      bool muteOk = setInputMute(usb_, inputMute, 1000);
      bool muxOk = setInputSource(usb_, input, 1000);
      bool monitorOk = setMonitor(usb_, monitor, 1000);
      bool ok = initOk && dacOk && muteOk && muxOk && monitorOk;
      os_log(gLog, "codec init=%d dac=%d mute=%d mux=%d monitor=%d %{public}s",
             initOk, dacOk, muteOk, muxOk, monitorOk,
             ok ? "ok" : usb_.lastError().c_str());
      lastSource_ = source;
      lastMonitor_ = monitor;
      lastInputMute_ = inputMute;
      codecInitialized_ = ok;
      if (!ok) nextCodecRetry_ = now + std::chrono::seconds(2);
      continue;
    }
    if (sourceChanged) {
      InputSource input = InputSource::Line;
      if (source == 1) input = InputSource::Mic;
      if (source == 2) input = InputSource::Aux;
      bool ok = setInputSource(usb_, input, 1000);
      os_log(gLog, "set input source=%u ok=%d %{public}s", source, ok,
             ok ? "" : usb_.lastError().c_str());
    }
    if (monitorChanged) {
      bool ok = setMonitor(usb_, monitor, 1000);
      os_log(gLog, "set monitor=%d ok=%d %{public}s", monitor, ok,
             ok ? "" : usb_.lastError().c_str());
    }
    if (inputMuteChanged) {
      bool ok = setInputMute(usb_, inputMute, 1000);
      os_log(gLog, "set input mute=%d ok=%d %{public}s", inputMute, ok,
             ok ? "" : usb_.lastError().c_str());
    }
  }
}

Boolean Driver::hasProperty(AudioObjectID objectID, const AudioObjectPropertyAddress& address) {
  if (objectID == kObjectID_PlugIn) {
    switch (address.mSelector) {
      case kAudioObjectPropertyClass:
      case kAudioObjectPropertyBaseClass:
      case kAudioObjectPropertyOwner:
      case kAudioObjectPropertyOwnedObjects:
      case kAudioObjectPropertyControlList:
      case kAudioObjectPropertyName:
      case kAudioObjectPropertyManufacturer:
      case kAudioPlugInPropertyDeviceList:
      case kAudioPlugInPropertyBoxList:
      case kAudioPlugInPropertyTranslateUIDToDevice:
      case kAudioPlugInPropertyResourceBundle:
        return true;
      default:
        return false;
    }
  }
  if (objectID == kObjectID_Device) {
    switch (address.mSelector) {
      case kAudioObjectPropertyClass:
      case kAudioObjectPropertyBaseClass:
      case kAudioObjectPropertyOwner:
      case kAudioObjectPropertyName:
      case kAudioObjectPropertyManufacturer:
      case kAudioObjectPropertyOwnedObjects:
      case kAudioObjectPropertyControlList:
      case kAudioDevicePropertyDeviceUID:
      case kAudioDevicePropertyModelUID:
      case kAudioDevicePropertyTransportType:
      case kAudioDevicePropertyRelatedDevices:
      case kAudioDevicePropertyClockDomain:
      case kAudioDevicePropertyDeviceIsAlive:
      case kAudioDevicePropertyDeviceIsRunning:
      case kAudioDevicePropertyDeviceIsRunningSomewhere:
      case kAudioDevicePropertyDeviceCanBeDefaultDevice:
      case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice:
      case kAudioDevicePropertyLatency:
      case kAudioDevicePropertySafetyOffset:
      case kAudioDevicePropertyZeroTimeStampPeriod:
      case kAudioDevicePropertyIsHidden:
      case kAudioDevicePropertyStreams:
      case kAudioDevicePropertyPreferredChannelsForStereo:
      case kAudioDevicePropertyPreferredChannelLayout:
      case kAudioDevicePropertyNominalSampleRate:
      case kAudioDevicePropertyAvailableNominalSampleRates:
      case kAudioDevicePropertyBufferFrameSize:
      case kAudioDevicePropertyBufferFrameSizeRange:
        return true;
      default:
        return false;
    }
  }
  if (objectID == kObjectID_Box) {
    switch (address.mSelector) {
      case kAudioObjectPropertyClass:
      case kAudioObjectPropertyBaseClass:
      case kAudioObjectPropertyOwner:
      case kAudioObjectPropertyOwnedObjects:
      case kAudioObjectPropertyControlList:
      case kAudioObjectPropertyName:
      case kAudioBoxPropertyBoxUID:
      case kAudioBoxPropertyTransportType:
      case kAudioBoxPropertyHasAudio:
      case kAudioBoxPropertyHasVideo:
      case kAudioBoxPropertyHasMIDI:
      case kAudioBoxPropertyIsProtected:
      case kAudioBoxPropertyAcquired:
      case kAudioBoxPropertyAcquisitionFailed:
      case kAudioBoxPropertyDeviceList:
        return true;
      default:
        return false;
    }
  }
  if (objectID == kObjectID_Stream_Input || objectID == kObjectID_Stream_Output) {
    switch (address.mSelector) {
      case kAudioObjectPropertyClass:
      case kAudioObjectPropertyBaseClass:
      case kAudioObjectPropertyOwner:
      case kAudioObjectPropertyName:
      case kAudioObjectPropertyControlList:
      case kAudioObjectPropertyOwnedObjects:
      case kAudioStreamPropertyIsActive:
      case kAudioStreamPropertyDirection:
      case kAudioStreamPropertyTerminalType:
      case kAudioStreamPropertyStartingChannel:
      case kAudioStreamPropertyLatency:
      case kAudioStreamPropertyVirtualFormat:
      case kAudioStreamPropertyAvailableVirtualFormats:
      case kAudioStreamPropertyPhysicalFormat:
      case kAudioStreamPropertyAvailablePhysicalFormats:
        return true;
      default:
        return false;
    }
  }
  return false;
}

OSStatus Driver::isPropertySettable(AudioObjectID objectID,
                                    const AudioObjectPropertyAddress& address, Boolean* settable) {
  if (!settable) return kAudioHardwareIllegalOperationError;
  *settable = false;
  if (objectID == kObjectID_Device && address.mSelector == kAudioDevicePropertyNominalSampleRate) {
    *settable = true;
  }
  if (objectID == kObjectID_Device && address.mSelector == kAudioDevicePropertyBufferFrameSize) {
    *settable = true;
  }
  if (objectID == kObjectID_Box && (address.mSelector == kAudioBoxPropertyAcquired ||
                                    address.mSelector == kAudioObjectPropertyIdentify)) {
    *settable = true;
  }
  return noErr;
}

OSStatus Driver::getPropertyDataSize(AudioObjectID objectID,
                                     const AudioObjectPropertyAddress& address, UInt32,
                                     const void*, UInt32* size) {
  if (!size) return kAudioHardwareIllegalOperationError;
  if (address.mSelector == kAudioObjectPropertyControlList) {
    *size = 0;
    return noErr;
  }
  if (objectID == kObjectID_PlugIn) {
    if (address.mSelector == kAudioPlugInPropertyDeviceList ||
        address.mSelector == kAudioPlugInPropertyBoxList ||
        address.mSelector == kAudioObjectPropertyOwnedObjects) {
      *size = (address.mSelector == kAudioObjectPropertyOwnedObjects)
                  ? 2 * sizeof(AudioObjectID)
                  : sizeof(AudioObjectID);
      return noErr;
    }
    if (address.mSelector == kAudioPlugInPropertyTranslateUIDToDevice) {
      *size = sizeof(AudioObjectID);
      return noErr;
    }
    if (address.mSelector == kAudioPlugInPropertyResourceBundle ||
        address.mSelector == kAudioObjectPropertyName ||
        address.mSelector == kAudioObjectPropertyManufacturer) {
      *size = sizeof(CFStringRef);
      return noErr;
    }
    if (address.mSelector == kAudioObjectPropertyClass ||
        address.mSelector == kAudioObjectPropertyBaseClass ||
        address.mSelector == kAudioObjectPropertyOwner) {
      *size = sizeof(UInt32);
      return noErr;
    }
  }
  if (objectID == kObjectID_Device) {
    switch (address.mSelector) {
      case kAudioObjectPropertyClass:
      case kAudioObjectPropertyBaseClass:
      case kAudioObjectPropertyOwner:
      case kAudioDevicePropertyTransportType:
      case kAudioDevicePropertyClockDomain:
      case kAudioDevicePropertyDeviceIsAlive:
      case kAudioDevicePropertyDeviceIsRunning:
      case kAudioDevicePropertyDeviceIsRunningSomewhere:
      case kAudioDevicePropertyDeviceCanBeDefaultDevice:
      case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice:
      case kAudioDevicePropertyLatency:
      case kAudioDevicePropertySafetyOffset:
      case kAudioDevicePropertyZeroTimeStampPeriod:
      case kAudioDevicePropertyIsHidden:
      case kAudioDevicePropertyBufferFrameSize:
        *size = sizeof(UInt32);
        return noErr;
      case kAudioObjectPropertyName:
      case kAudioObjectPropertyManufacturer:
      case kAudioDevicePropertyDeviceUID:
      case kAudioDevicePropertyModelUID:
        *size = sizeof(CFStringRef);
        return noErr;
      case kAudioDevicePropertyRelatedDevices:
      case kAudioDevicePropertyStreams:
        *size = sizeof(AudioObjectID);
        return noErr;
      case kAudioObjectPropertyOwnedObjects:
        *size = 2 * sizeof(AudioObjectID);
        return noErr;
      case kAudioDevicePropertyPreferredChannelsForStereo:
        *size = 2 * sizeof(UInt32);
        return noErr;
      case kAudioDevicePropertyPreferredChannelLayout:
        *size = sizeof(AudioChannelLayout);
        return noErr;
      case kAudioDevicePropertyNominalSampleRate:
        *size = sizeof(Float64);
        return noErr;
      case kAudioDevicePropertyAvailableNominalSampleRates:
        *size = (UInt32)(kSupportedRateCount * sizeof(AudioValueRange));
        return noErr;
      case kAudioDevicePropertyBufferFrameSizeRange:
        *size = sizeof(AudioValueRange);
        return noErr;
      default:
        break;
    }
  }
  if (objectID == kObjectID_Box) {
    switch (address.mSelector) {
      case kAudioObjectPropertyClass:
      case kAudioObjectPropertyBaseClass:
      case kAudioObjectPropertyOwner:
      case kAudioBoxPropertyTransportType:
      case kAudioBoxPropertyHasAudio:
      case kAudioBoxPropertyHasVideo:
      case kAudioBoxPropertyHasMIDI:
      case kAudioBoxPropertyIsProtected:
      case kAudioBoxPropertyAcquired:
      case kAudioBoxPropertyAcquisitionFailed:
        *size = sizeof(UInt32);
        return noErr;
      case kAudioObjectPropertyName:
      case kAudioBoxPropertyBoxUID:
        *size = sizeof(CFStringRef);
        return noErr;
      case kAudioObjectPropertyOwnedObjects:
      case kAudioBoxPropertyDeviceList:
        *size = sizeof(AudioObjectID);
        return noErr;
      default:
        break;
    }
  }
  if (objectID == kObjectID_Stream_Input || objectID == kObjectID_Stream_Output) {
    switch (address.mSelector) {
      case kAudioObjectPropertyClass:
      case kAudioObjectPropertyBaseClass:
      case kAudioObjectPropertyOwner:
      case kAudioStreamPropertyIsActive:
      case kAudioStreamPropertyDirection:
      case kAudioStreamPropertyTerminalType:
      case kAudioStreamPropertyStartingChannel:
      case kAudioStreamPropertyLatency:
        *size = sizeof(UInt32);
        return noErr;
      case kAudioObjectPropertyName:
        *size = sizeof(CFStringRef);
        return noErr;
      case kAudioStreamPropertyVirtualFormat:
      case kAudioStreamPropertyPhysicalFormat:
        *size = sizeof(AudioStreamBasicDescription);
        return noErr;
      case kAudioStreamPropertyAvailableVirtualFormats:
      case kAudioStreamPropertyAvailablePhysicalFormats:
        *size = (UInt32)(kSupportedRateCount * sizeof(AudioStreamRangedDescription));
        return noErr;
      default:
        break;
    }
  }
  return kAudioHardwareUnknownPropertyError;
}

OSStatus Driver::getPropertyData(AudioObjectID objectID, const AudioObjectPropertyAddress& address,
                                 UInt32 qualifierSize, const void* qualifier, UInt32, UInt32*,
                                 void* data) {
  if (!data) return kAudioHardwareIllegalOperationError;
  if (address.mSelector == kAudioObjectPropertyControlList) return noErr;

  if (objectID == kObjectID_PlugIn) {
    if (address.mSelector == kAudioPlugInPropertyDeviceList) {
      *(AudioObjectID*)data = kObjectID_Device;
      return noErr;
    }
    if (address.mSelector == kAudioPlugInPropertyBoxList) {
      *(AudioObjectID*)data = kObjectID_Box;
      return noErr;
    }
    if (address.mSelector == kAudioObjectPropertyOwnedObjects) {
      auto* objects = (AudioObjectID*)data;
      objects[0] = kObjectID_Box;
      objects[1] = kObjectID_Device;
      return noErr;
    }
    if (address.mSelector == kAudioPlugInPropertyTranslateUIDToDevice) {
      if (!qualifier || qualifierSize < sizeof(CFStringRef)) return kAudioHardwareBadPropertySizeError;
      CFStringRef uid = *(const CFStringRef*)qualifier;
      bool match = uid && CFStringCompare(uid, CFSTR("AMON-1A4E-7021"), 0) == kCFCompareEqualTo;
      *(AudioObjectID*)data = match ? kObjectID_Device : kAudioObjectUnknown;
      return noErr;
    }
    if (address.mSelector == kAudioPlugInPropertyResourceBundle) {
      *(CFStringRef*)data = CFSTR("/Library/Audio/Plug-Ins/HAL/AmonHAL.driver");
      return noErr;
    }
    if (address.mSelector == kAudioObjectPropertyClass) {
      *(UInt32*)data = kAudioPlugInClassID;
      return noErr;
    }
    if (address.mSelector == kAudioObjectPropertyBaseClass) {
      *(UInt32*)data = kAudioObjectClassID;
      return noErr;
    }
    if (address.mSelector == kAudioObjectPropertyOwner) {
      *(AudioObjectID*)data = kObjectID_PlugIn;
      return noErr;
    }
    if (address.mSelector == kAudioObjectPropertyName ||
        address.mSelector == kAudioObjectPropertyManufacturer) {
      *(CFStringRef*)data = CFSTR("Infrasonic AMON");
      return noErr;
    }
  }

  if (objectID == kObjectID_Device) {
    switch (address.mSelector) {
      case kAudioObjectPropertyClass:
        *(UInt32*)data = kAudioDeviceClassID;
        return noErr;
      case kAudioObjectPropertyBaseClass:
        *(UInt32*)data = kAudioObjectClassID;
        return noErr;
      case kAudioObjectPropertyOwner:
        *(AudioObjectID*)data = kObjectID_PlugIn;
        return noErr;
      case kAudioObjectPropertyName:
        *(CFStringRef*)data = CFSTR("Infrasonic AMON");
        return noErr;
      case kAudioObjectPropertyManufacturer:
        *(CFStringRef*)data = CFSTR("Infrasonic");
        return noErr;
      case kAudioObjectPropertyOwnedObjects: {
        auto* objects = (AudioObjectID*)data;
        objects[0] = kObjectID_Stream_Input;
        objects[1] = kObjectID_Stream_Output;
        return noErr;
      }
      case kAudioDevicePropertyDeviceUID:
        *(CFStringRef*)data = CFSTR("AMON-1A4E-7021");
        return noErr;
      case kAudioDevicePropertyModelUID:
        *(CFStringRef*)data = CFSTR("AMON");
        return noErr;
      case kAudioDevicePropertyTransportType:
        *(UInt32*)data = kAudioDeviceTransportTypeUSB;
        return noErr;
      case kAudioDevicePropertyRelatedDevices:
        *(AudioObjectID*)data = kObjectID_Device;
        return noErr;
      case kAudioDevicePropertyClockDomain:
        *(UInt32*)data = 0;
        return noErr;
      case kAudioDevicePropertyDeviceIsAlive:
      case kAudioDevicePropertyDeviceCanBeDefaultDevice:
      case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice:
        *(UInt32*)data = 1;
        return noErr;
      case kAudioDevicePropertyDeviceIsRunning:
      case kAudioDevicePropertyDeviceIsRunningSomewhere:
        *(UInt32*)data = running_.load() ? 1 : 0;
        return noErr;
      case kAudioDevicePropertyLatency:
        *(UInt32*)data = 0;
        return noErr;
      case kAudioDevicePropertySafetyOffset:
        *(UInt32*)data = 128;
        return noErr;
      case kAudioDevicePropertyZeroTimeStampPeriod:
        *(UInt32*)data = 16384;
        return noErr;
      case kAudioDevicePropertyIsHidden:
        *(UInt32*)data = 0;
        return noErr;
      case kAudioDevicePropertyBufferFrameSize:
        *(UInt32*)data = bufferFrames_;
        return noErr;
      case kAudioDevicePropertyBufferFrameSizeRange: {
        auto* range = (AudioValueRange*)data;
        range->mMinimum = kMinBufferFrames;
        range->mMaximum = kMaxBufferFrames;
        return noErr;
      }
      case kAudioDevicePropertyNominalSampleRate:
        *(Float64*)data = nominalRate_;
        return noErr;
      case kAudioDevicePropertyAvailableNominalSampleRates: {
        auto* ranges = (AudioValueRange*)data;
        for (size_t i = 0; i < kSupportedRateCount; i++) {
          ranges[i].mMinimum = kSupportedRates[i];
          ranges[i].mMaximum = kSupportedRates[i];
        }
        return noErr;
      }
      case kAudioDevicePropertyStreams:
        *(AudioObjectID*)data = isInputScope(address.mScope) ? kObjectID_Stream_Input
                                                             : kObjectID_Stream_Output;
        return noErr;
      case kAudioDevicePropertyPreferredChannelsForStereo: {
        auto* channels = (UInt32*)data;
        channels[0] = 1;
        channels[1] = 2;
        return noErr;
      }
      case kAudioDevicePropertyPreferredChannelLayout: {
        auto* layout = (AudioChannelLayout*)data;
        memset(layout, 0, sizeof(*layout));
        layout->mChannelLayoutTag = kAudioChannelLayoutTag_Stereo;
        return noErr;
      }
      default:
        break;
    }
  }

  if (objectID == kObjectID_Box) {
    switch (address.mSelector) {
      case kAudioObjectPropertyClass:
        *(UInt32*)data = kAudioBoxClassID;
        return noErr;
      case kAudioObjectPropertyBaseClass:
        *(UInt32*)data = kAudioObjectClassID;
        return noErr;
      case kAudioObjectPropertyOwner:
        *(AudioObjectID*)data = kObjectID_PlugIn;
        return noErr;
      case kAudioObjectPropertyOwnedObjects:
        *(AudioObjectID*)data = kObjectID_Device;
        return noErr;
      case kAudioObjectPropertyName:
        *(CFStringRef*)data = CFSTR("Infrasonic AMON");
        return noErr;
      case kAudioBoxPropertyBoxUID:
        *(CFStringRef*)data = CFSTR("AMON-BOX-1A4E-7021");
        return noErr;
      case kAudioBoxPropertyTransportType:
        *(UInt32*)data = kAudioDeviceTransportTypeUSB;
        return noErr;
      case kAudioBoxPropertyHasAudio:
      case kAudioBoxPropertyHasMIDI:
      case kAudioBoxPropertyAcquired:
        *(UInt32*)data = 1;
        return noErr;
      case kAudioBoxPropertyHasVideo:
      case kAudioBoxPropertyIsProtected:
      case kAudioBoxPropertyAcquisitionFailed:
        *(UInt32*)data = 0;
        return noErr;
      case kAudioBoxPropertyDeviceList:
        *(AudioObjectID*)data = kObjectID_Device;
        return noErr;
      default:
        break;
    }
  }

  if (objectID == kObjectID_Stream_Input || objectID == kObjectID_Stream_Output) {
    bool input = objectID == kObjectID_Stream_Input;
    switch (address.mSelector) {
      case kAudioObjectPropertyClass:
        *(UInt32*)data = kAudioStreamClassID;
        return noErr;
      case kAudioObjectPropertyBaseClass:
        *(UInt32*)data = kAudioObjectClassID;
        return noErr;
      case kAudioObjectPropertyOwner:
        *(AudioObjectID*)data = kObjectID_Device;
        return noErr;
      case kAudioObjectPropertyName:
        *(CFStringRef*)data = input ? CFSTR("AMON Input") : CFSTR("AMON Output");
        return noErr;
      case kAudioStreamPropertyIsActive:
        *(UInt32*)data = 1;
        return noErr;
      case kAudioStreamPropertyDirection:
        *(UInt32*)data = input ? 1 : 0;
        return noErr;
      case kAudioStreamPropertyTerminalType:
        *(UInt32*)data = input ? 0x0603 : 0x0301;
        return noErr;
      case kAudioStreamPropertyStartingChannel:
        *(UInt32*)data = 1;
        return noErr;
      case kAudioStreamPropertyLatency:
        *(UInt32*)data = 0;
        return noErr;
      case kAudioStreamPropertyVirtualFormat:
      case kAudioStreamPropertyPhysicalFormat:
        *(AudioStreamBasicDescription*)data = makeFormat(nominalRate_);
        return noErr;
      case kAudioStreamPropertyAvailableVirtualFormats:
      case kAudioStreamPropertyAvailablePhysicalFormats: {
        auto* descriptions = (AudioStreamRangedDescription*)data;
        for (size_t i = 0; i < kSupportedRateCount; i++) {
          descriptions[i].mFormat = makeFormat(kSupportedRates[i]);
          descriptions[i].mSampleRateRange.mMinimum = kSupportedRates[i];
          descriptions[i].mSampleRateRange.mMaximum = kSupportedRates[i];
        }
        return noErr;
      }
      default:
        break;
    }
  }
  return kAudioHardwareUnknownPropertyError;
}

OSStatus Driver::setPropertyData(AudioObjectID objectID, const AudioObjectPropertyAddress& address,
                                 UInt32, const void*, UInt32 dataSize, const void* data) {
  if (!data) return kAudioHardwareIllegalOperationError;
  if (objectID == kObjectID_Box) {
    if (address.mSelector == kAudioBoxPropertyAcquired) {
      if (dataSize < sizeof(UInt32)) return kAudioHardwareBadPropertySizeError;
      boxAcquired_ = *(const UInt32*)data != 0;
      return noErr;
    }
    if (address.mSelector == kAudioObjectPropertyIdentify) return noErr;
    return kAudioHardwareUnknownPropertyError;
  }
  if (objectID != kObjectID_Device) return kAudioHardwareUnknownPropertyError;
  if (address.mSelector == kAudioDevicePropertyNominalSampleRate) {
    if (dataSize < sizeof(Float64)) return kAudioHardwareBadPropertySizeError;
    Float64 rate = *(const Float64*)data;
    bool supported = false;
    for (size_t i = 0; i < kSupportedRateCount; i++) {
      if (std::fabs(kSupportedRates[i] - rate) < 0.5) supported = true;
    }
    if (!supported) return kAudioHardwareIllegalOperationError;
    if (std::fabs(rate - nominalRate_) < 0.5) return noErr;
    if (host_) {
      return host_->RequestDeviceConfigurationChange(host_, kObjectID_Device,
                                                      kConfigChange_SampleRate,
                                                      (void*)(uintptr_t)llround(rate));
    }
    return kAudioHardwareIllegalOperationError;
  }
  if (address.mSelector == kAudioDevicePropertyBufferFrameSize) {
    if (dataSize < sizeof(UInt32)) return kAudioHardwareBadPropertySizeError;
    UInt32 frames = *(const UInt32*)data;
    if (frames < kMinBufferFrames || frames > kMaxBufferFrames) {
      return kAudioHardwareIllegalOperationError;
    }
    bufferFrames_ = frames;
    return noErr;
  }
  return kAudioHardwareUnknownPropertyError;
}

OSStatus Driver::startIO(AudioObjectID id, UInt32) {
  if (id != kObjectID_Device) return kAudioHardwareBadObjectError;
  usb_.inputRing().clear();
  anchorHostTime_ = mach_absolute_time();
  anchorSampleTime_ = 0.0;
  seed_++;
  if (!ensureStreaming()) return kAudioHardwareNotRunningError;
  running_.store(true);
  return noErr;
}

OSStatus Driver::stopIO(AudioObjectID id, UInt32) {
  if (id != kObjectID_Device) return kAudioHardwareBadObjectError;
  running_.store(false);
  return noErr;
}

OSStatus Driver::getZeroTimeStamp(AudioObjectID id, UInt32, Float64* sampleTime, UInt64* hostTime,
                                  UInt64* seed) {
  if (id != kObjectID_Device) return kAudioHardwareBadObjectError;
  if (!sampleTime || !hostTime || !seed) return kAudioHardwareIllegalOperationError;
  *sampleTime = anchorSampleTime_;
  *hostTime = anchorHostTime_;
  *seed = seed_;
  return noErr;
}

Boolean Driver::willDoIOOperation(AudioObjectID id, UInt32, UInt32 operation) {
  if (id != kObjectID_Device) return false;
  return operation == kAudioServerPlugInIOOperationReadInput ||
         operation == kAudioServerPlugInIOOperationWriteMix;
}

OSStatus Driver::doIOOperation(AudioObjectID id, AudioObjectID, UInt32, UInt32 operation,
                               UInt32 frames, const AudioServerPlugInIOCycleInfo&, void* mainBuffer,
                               void*) {
  if (id != kObjectID_Device || !mainBuffer) return kAudioHardwareIllegalOperationError;
  auto* buffer = (Float32*)mainBuffer;

  if (operation == kAudioServerPlugInIOOperationReadInput) {
    std::vector<int32_t> samples(frames * 2);
    size_t got = usb_.inputRing().read(samples.data(), frames);
    if (got < frames) std::fill(samples.begin() + got * 2, samples.end(), 0);
    float peakLeft = 0.0f;
    float peakRight = 0.0f;
    bool muted = softwareInputMute_.load();
    float gain = softwareInputGain_.load();
    for (UInt32 i = 0; i < frames; i++) {
      float l = muted ? 0.0f : samples[i * 2] / 8388608.0f * gain;
      float r = muted ? 0.0f : samples[i * 2 + 1] / 8388608.0f * gain;
      buffer[i * 2] = l;
      buffer[i * 2 + 1] = r;
      peakLeft = std::max(peakLeft, std::fabs(l));
      peakRight = std::max(peakRight, std::fabs(r));
    }
    inputPeakLeft_.store(peakLeft);
    inputPeakRight_.store(peakRight);
    return noErr;
  }

  if (operation == kAudioServerPlugInIOOperationWriteMix) {
    std::vector<int32_t> samples(frames * 2);
    float peakLeft = 0.0f;
    float peakRight = 0.0f;
    bool muted = softwareOutputMute_.load();
    float gainLeft = muted ? 0.0f : softwareVolumeLeft_.load();
    float gainRight = muted ? 0.0f : softwareVolumeRight_.load();
    for (UInt32 i = 0; i < frames; i++) {
      float l = std::clamp(buffer[i * 2] * gainLeft, -1.0f, 1.0f);
      float r = std::clamp(buffer[i * 2 + 1] * gainRight, -1.0f, 1.0f);
      peakLeft = std::max(peakLeft, std::fabs(l));
      peakRight = std::max(peakRight, std::fabs(r));
      samples[i * 2] = (int32_t)lrintf(l * 8388607.0f);
      samples[i * 2 + 1] = (int32_t)lrintf(r * 8388607.0f);
    }
    outputPeakLeft_.store(peakLeft);
    outputPeakRight_.store(peakRight);
    usb_.outputRing().write(samples.data(), frames);
    return noErr;
  }
  return noErr;
}

}  // namespace amon

extern "C" __attribute__((visibility("default"))) void* CreateAmonHAL(CFAllocatorRef,
                                                                       CFUUIDRef) {
  amon::Driver::instance();
  if (!amon::gLog) amon::gLog = os_log_create("com.amon.hal", "driver");
  os_log(amon::gLog, "CreateAmonHAL factory");
  return amon::gDriverRef;
}
