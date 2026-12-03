#include "amon_usb.h"

#include <CoreFoundation/CoreFoundation.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>
#include <sstream>
#include <thread>

namespace amon {
namespace {

constexpr uint8_t REQUEST_TYPE_CLASS_IN_ENDPOINT = 0xA2;
constexpr uint8_t REQUEST_TYPE_CLASS_OUT_ENDPOINT = 0x22;
constexpr uint8_t REQUEST_GET_CUR = 0x81;
constexpr uint8_t REQUEST_SET_CUR = 0x01;
constexpr uint16_t SAMPLING_FREQ_CONTROL = 0x0100;

CFTypeRef copyProperty(io_service_t service, CFStringRef key) {
  return IORegistryEntryCreateCFProperty(service, key, kCFAllocatorDefault, 0);
}

std::string stringProperty(io_service_t service, CFStringRef key) {
  CFTypeRef value = copyProperty(service, key);
  if (!value) return {};
  std::string result;
  if (CFGetTypeID(value) == CFStringGetTypeID()) {
    char buffer[256] = {0};
    if (CFStringGetCString((CFStringRef)value, buffer, sizeof(buffer), kCFStringEncodingUTF8)) {
      result = buffer;
    }
  }
  CFRelease(value);
  return result;
}

int intProperty(io_service_t service, CFStringRef key, int fallback = 0) {
  CFTypeRef value = copyProperty(service, key);
  if (!value) return fallback;
  int result = fallback;
  if (CFGetTypeID(value) == CFNumberGetTypeID()) {
    CFNumberGetValue((CFNumberRef)value, kCFNumberIntType, &result);
  }
  CFRelease(value);
  return result;
}

int32_t signExtend24(const uint8_t* bytes) {
  int32_t value = bytes[0] | (bytes[1] << 8) | (bytes[2] << 16);
  if (value & 0x800000) value |= 0xFF000000;
  return value;
}

void store24(uint8_t* bytes, int32_t value) {
  bytes[0] = value & 0xFF;
  bytes[1] = (value >> 8) & 0xFF;
  bytes[2] = (value >> 16) & 0xFF;
}

}  // namespace

SampleRing::SampleRing(size_t capacityFrames)
    : data_(capacityFrames * 2, 0), capacity_(capacityFrames) {}

size_t SampleRing::write(const int32_t* interleavedStereo, size_t frameCount) {
  size_t write = writeIndex_.load(std::memory_order_relaxed);
  size_t read = readIndex_.load(std::memory_order_acquire);
  size_t freeFrames = capacity_ - (write - read);
  size_t count = std::min(frameCount, freeFrames);
  if (count == 0) return 0;
  size_t offset = write % capacity_;
  size_t first = std::min(count, capacity_ - offset);
  std::memcpy(&data_[offset * 2], interleavedStereo, first * 2 * sizeof(int32_t));
  if (count > first) {
    std::memcpy(&data_[0], interleavedStereo + first * 2, (count - first) * 2 * sizeof(int32_t));
  }
  writeIndex_.store(write + count, std::memory_order_release);
  return count;
}

size_t SampleRing::read(int32_t* interleavedStereo, size_t frameCount) {
  size_t read = readIndex_.load(std::memory_order_relaxed);
  size_t write = writeIndex_.load(std::memory_order_acquire);
  size_t available = write - read;
  size_t count = std::min(frameCount, available);
  if (count == 0) return 0;
  size_t offset = read % capacity_;
  size_t first = std::min(count, capacity_ - offset);
  std::memcpy(interleavedStereo, &data_[offset * 2], first * 2 * sizeof(int32_t));
  if (count > first) {
    std::memcpy(interleavedStereo + first * 2, &data_[0], (count - first) * 2 * sizeof(int32_t));
  }
  readIndex_.store(read + count, std::memory_order_release);
  return count;
}

size_t SampleRing::availableFrames() const {
  return writeIndex_.load(std::memory_order_acquire) - readIndex_.load(std::memory_order_acquire);
}

size_t SampleRing::freeFrames() const {
  return capacity_ - availableFrames();
}

void SampleRing::clear() {
  readIndex_.store(0, std::memory_order_release);
  writeIndex_.store(0, std::memory_order_release);
}

USBDevice::USBDevice() = default;

USBDevice::~USBDevice() { close(); }

std::vector<DeviceInfo> USBDevice::scan() {
  std::vector<DeviceInfo> devices;
  CFMutableDictionaryRef matching = IOServiceMatching("IOUSBHostDevice");
  if (!matching) return devices;
  io_iterator_t iterator = 0;
  if (IOServiceGetMatchingServices(kIOMainPortDefault, matching, &iterator) != KERN_SUCCESS) {
    return devices;
  }
  io_service_t service = 0;
  while ((service = IOIteratorNext(iterator)) != 0) {
    int vendor = intProperty(service, CFSTR("idVendor"));
    int product = intProperty(service, CFSTR("idProduct"));
    if (vendor == VENDOR_ID && product == PRODUCT_ID) {
      DeviceInfo info;
      info.service = service;
      info.vendorID = (uint16_t)vendor;
      info.productID = (uint16_t)product;
      info.locationID = (uint32_t)intProperty(service, CFSTR("locationID"));
      info.productName = stringProperty(service, CFSTR("USB Product Name"));
      info.manufacturer = stringProperty(service, CFSTR("USB Vendor Name"));
      devices.push_back(info);
    } else {
      IOObjectRelease(service);
    }
  }
  IOObjectRelease(iterator);
  return devices;
}

bool USBDevice::ensureRunLoop() {
  if (runLoopReady_.load()) return true;
  runLoopThread_ = std::make_unique<std::thread>([this] { runLoopMain(); });
  for (int i = 0; i < 200 && !runLoopReady_.load(); i++) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return runLoopReady_.load();
}

void USBDevice::runLoopMain() {
  runLoop_ = CFRunLoopGetCurrent();
  CFRetain(runLoop_);

  if (interface_) {
    if ((*interface_)->CreateInterfaceAsyncEventSource(interface_, &eventSource_) == kIOReturnSuccess && eventSource_) {
      CFRunLoopAddSource(runLoop_, eventSource_, kCFRunLoopDefaultMode);
    }
  }

  runLoopReady_.store(true);
  while (!runLoopStopping_.load()) {
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.1, false);
  }
  if (eventSource_) {
    CFRunLoopRemoveSource(runLoop_, eventSource_, kCFRunLoopDefaultMode);
    CFRelease(eventSource_);
    eventSource_ = nullptr;
  }
  CFRelease(runLoop_);
  runLoop_ = nullptr;
}

bool USBDevice::open(const DeviceInfo& info) {
  close();
  deviceService_ = info.service;
  IOObjectRetain(deviceService_);

  SInt32 score = 0;
  IOReturn result = IOCreatePlugInInterfaceForService(
      deviceService_, kIOUSBDeviceUserClientTypeID, kIOCFPlugInInterfaceID, &plugin_, &score);
  if (result != kIOReturnSuccess || !plugin_) {
    lastError_ = "device plugin creation failed";
    return false;
  }
  result = (*plugin_)->QueryInterface(plugin_, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID),
                                      (LPVOID*)&device_);
  if (result != kIOReturnSuccess || !device_) {
    lastError_ = "device interface query failed";
    return false;
  }
  result = (*device_)->USBDeviceOpen(device_);
  if (result != kIOReturnSuccess) {
    lastError_ = "USBDeviceOpen failed";
    return false;
  }

  IOUSBFindInterfaceRequest request;
  request.bInterfaceClass = kIOUSBFindInterfaceDontCare;
  request.bInterfaceSubClass = kIOUSBFindInterfaceDontCare;
  request.bInterfaceProtocol = kIOUSBFindInterfaceDontCare;
  request.bAlternateSetting = kIOUSBFindInterfaceDontCare;
  io_iterator_t iterator = 0;
  result = (*device_)->CreateInterfaceIterator(device_, &request, &iterator);
  if (result != kIOReturnSuccess) {
    lastError_ = "interface iterator failed";
    return false;
  }
  io_service_t interfaceService = 0;
  while ((interfaceService = IOIteratorNext(iterator)) != 0) {
    IOCFPlugInInterface** probePlugin = nullptr;
    result = IOCreatePlugInInterfaceForService(interfaceService, kIOUSBInterfaceUserClientTypeID,
                                               kIOCFPlugInInterfaceID, &probePlugin, &score);
    IOUSBInterfaceInterface** probeInterface = nullptr;
    if (result == kIOReturnSuccess && probePlugin) {
      (*probePlugin)->QueryInterface(probePlugin, CFUUIDGetUUIDBytes(kIOUSBInterfaceInterfaceID),
                                     (LPVOID*)&probeInterface);
    }
    if (probeInterface) {
      UInt8 number = 0;
      (*probeInterface)->GetInterfaceNumber(probeInterface, &number);
      if (number == STREAM_INTERFACE) {
        interfacePlugin_ = probePlugin;
        interface_ = probeInterface;
        IOObjectRelease(interfaceService);
        break;
      }
      (*probeInterface)->Release(probeInterface);
    }
    if (probePlugin) (*probePlugin)->Release(probePlugin);
    IOObjectRelease(interfaceService);
  }
  IOObjectRelease(iterator);
  if (!interface_) {
    lastError_ = "stream interface not found";
    return false;
  }

  result = (*interface_)->USBInterfaceOpen(interface_);
  if (result != kIOReturnSuccess) {
    lastError_ = "USBInterfaceOpen failed";
    return false;
  }

  UInt8 endpointCount = 0;
  (*interface_)->GetNumEndpoints(interface_, &endpointCount);
  for (UInt8 ref = 1; ref <= endpointCount; ref++) {
    UInt8 direction = 0, number = 0, type = 0, interval = 0;
    UInt16 maxPacket = 0;
    (*interface_)->GetPipeProperties(interface_, ref, &direction, &number, &type, &maxPacket,
                                     &interval);
    UInt8 address = (UInt8)((direction ? 0x80 : 0x00) | number);
    if (address == ENDPOINT_ISOC_IN) inPipeRef_ = ref;
    if (address == ENDPOINT_ISOC_OUT) outPipeRef_ = ref;
    if (address == ENDPOINT_INTERRUPT_IN) interruptInRef_ = ref;
    if (address == ENDPOINT_BULK_OUT) bulkOutRef_ = ref;
  }

  if (!ensureRunLoop()) {
    lastError_ = "usb run loop did not start";
    return false;
  }
  return true;
}

bool USBDevice::openFirst() {
  auto devices = scan();
  if (devices.empty()) {
    lastError_ = "AMON not found";
    return false;
  }
  return open(devices.front());
}

void USBDevice::close() {
  stopStreaming();
  runLoopStopping_.store(true);
  if (runLoop_ && CFRunLoopIsWaiting(runLoop_)) {
    CFRunLoopStop(runLoop_);
  }
  if (runLoopThread_ && runLoopThread_->joinable()) {
    runLoopThread_->join();
  }
  runLoopThread_.reset();
  runLoopReady_.store(false);
  runLoopStopping_.store(false);
  freeTransfers();

  if (interface_) {
    (*interface_)->USBInterfaceClose(interface_);
    (*interface_)->Release(interface_);
    interface_ = nullptr;
  }
  if (interfacePlugin_) {
    (*interfacePlugin_)->Release(interfacePlugin_);
    interfacePlugin_ = nullptr;
  }
  if (device_) {
    (*device_)->USBDeviceClose(device_);
    (*device_)->Release(device_);
    device_ = nullptr;
  }
  if (plugin_) {
    (*plugin_)->Release(plugin_);
    plugin_ = nullptr;
  }
  if (deviceService_) {
    IOObjectRelease(deviceService_);
    deviceService_ = 0;
  }
  inPipeRef_ = outPipeRef_ = interruptInRef_ = bulkOutRef_ = 0;
  streaming_.store(false);
}

bool USBDevice::getSampleRate(uint32_t& rate) {
  if (!interface_) return false;
  IOUSBDevRequest request = {};
  uint8_t data[4] = {0};
  request.bmRequestType = REQUEST_TYPE_CLASS_IN_ENDPOINT;
  request.bRequest = REQUEST_GET_CUR;
  request.wValue = SAMPLING_FREQ_CONTROL;
  request.wIndex = ENDPOINT_ISOC_IN;
  request.wLength = 3;
  request.pData = data;
  IOReturn result = (*interface_)->ControlRequest(interface_, 0, &request);
  if (result != kIOReturnSuccess) {
    lastError_ = "GET_CUR sampling frequency failed";
    return false;
  }
  rate = (uint32_t)data[0] | ((uint32_t)data[1] << 8) | ((uint32_t)data[2] << 16);
  return true;
}

bool USBDevice::setSampleRate(uint32_t rate) {
  if (!interface_) return false;
  IOUSBDevRequest request = {};
  uint8_t data[4] = {(uint8_t)(rate & 0xFF), (uint8_t)((rate >> 8) & 0xFF),
                     (uint8_t)((rate >> 16) & 0xFF), 0};
  request.bmRequestType = REQUEST_TYPE_CLASS_OUT_ENDPOINT;
  request.bRequest = REQUEST_SET_CUR;
  request.wValue = SAMPLING_FREQ_CONTROL;
  request.wIndex = ENDPOINT_ISOC_IN;
  request.wLength = 3;
  request.pData = data;
  IOReturn result = (*interface_)->ControlRequest(interface_, 0, &request);
  if (result != kIOReturnSuccess) {
    lastError_ = "SET_CUR sampling frequency failed";
    return false;
  }
  return true;
}

bool USBDevice::setAlternate(uint8_t alt) {
  if (!interface_) return false;
  IOReturn result = (*interface_)->SetAlternateInterface(interface_, alt);
  if (result != kIOReturnSuccess) {
    lastError_ = "SetAlternateInterface failed";
    return false;
  }
  refreshPipes();
  return true;
}

void USBDevice::refreshPipes() {
  if (!interface_) return;
  UInt8 endpointCount = 0;
  (*interface_)->GetNumEndpoints(interface_, &endpointCount);
  inPipeRef_ = outPipeRef_ = interruptInRef_ = bulkOutRef_ = 0;
  for (UInt8 ref = 1; ref <= endpointCount; ref++) {
    UInt8 direction = 0, number = 0, type = 0, interval = 0;
    UInt16 maxPacket = 0;
    (*interface_)->GetPipeProperties(interface_, ref, &direction, &number, &type, &maxPacket,
                                     &interval);
    UInt8 address = (UInt8)((direction ? 0x80 : 0x00) | number);
    if (address == ENDPOINT_ISOC_IN && type == 1) inPipeRef_ = ref;
    if (address == ENDPOINT_ISOC_OUT && type == 1) outPipeRef_ = ref;
    if (address == ENDPOINT_INTERRUPT_IN) interruptInRef_ = ref;
    if (address == ENDPOINT_BULK_OUT) bulkOutRef_ = ref;
  }
}

bool USBDevice::writeBulk(const void* data, size_t length, size_t& written) {
  std::lock_guard<std::recursive_mutex> lock(writeMutex_);
  if (!interface_ || !bulkOutRef_) return false;
  UInt32 size = (UInt32)length;
  IOReturn result = (*interface_)->WritePipeTO(interface_, bulkOutRef_, const_cast<void*>(data), size,
                                                1000, 1000);
  if (result == kIOUSBPipeStalled) {
    (*interface_)->ClearPipeStall(interface_, bulkOutRef_);
    result = (*interface_)->WritePipeTO(interface_, bulkOutRef_, const_cast<void*>(data), size,
                                        1000, 1000);
  }
  if (result != kIOReturnSuccess) {
    char buffer[64];
    snprintf(buffer, sizeof(buffer), "bulk write failed 0x%08X", result);
    lastError_ = buffer;
    written = 0;
    return false;
  }
  written = size;
  return true;
}

bool USBDevice::writeControlByte(uint8_t value) {
  std::lock_guard<std::recursive_mutex> lock(writeMutex_);
  if (!interface_ || !bulkOutRef_) {
    lastError_ = "bulk out pipe unavailable";
    return false;
  }
  uint8_t packet[9] = {0xFD, 0xFD, 0xFD, 0xFD, 0xFD, 0xFD, 0xFD, 0xFD, value};
  UInt32 size = sizeof(packet);
  IOReturn result = (*interface_)->WritePipeTO(interface_, bulkOutRef_, packet, size, 1000, 1000);
  if (result != kIOReturnSuccess) {
    char buffer[64];
    snprintf(buffer, sizeof(buffer), "control byte write failed 0x%08X", result);
    lastError_ = buffer;
    return false;
  }
  return true;
}

uint64_t USBDevice::busFrame() {
  if (!interface_) return 0;
  UInt64 frame = 0;
  AbsoluteTime time;
  (*interface_)->GetBusFrameNumber(interface_, &frame, &time);
  return frame;
}

std::string USBDevice::pipeInfo() const {
  char buffer[160];
  snprintf(buffer, sizeof(buffer), "isoIn=%u isoOut=%u intIn=%u bulkOut=%u", inPipeRef_,
           outPipeRef_, interruptInRef_, bulkOutRef_);
  return buffer;
}

bool USBDevice::writeControlSequence(const uint8_t* bytes, size_t count,
                                     uint32_t delayMicroseconds) {
  std::lock_guard<std::recursive_mutex> lock(writeMutex_);
  for (size_t i = 0; i < count; i++) {
    if (!writeControlByte(bytes[i])) return false;
    if (delayMicroseconds) {
      std::this_thread::sleep_for(std::chrono::microseconds(delayMicroseconds));
    }
  }
  return true;
}

bool USBDevice::readInterrupt(void* buffer, size_t& length, uint32_t timeoutMilliseconds) {
  if (!interface_ || !interruptInRef_) return false;
  UInt32 size = (UInt32)length;
  IOReturn result = (*interface_)->ReadPipeTO(interface_, interruptInRef_, buffer, &size,
                                              timeoutMilliseconds, timeoutMilliseconds);
  if (result == kIOUSBPipeStalled) {
    (*interface_)->ClearPipeStall(interface_, interruptInRef_);
    result = (*interface_)->ReadPipeTO(interface_, interruptInRef_, buffer, &size,
                                       timeoutMilliseconds, timeoutMilliseconds);
  }
  if (result != kIOReturnSuccess) {
    length = 0;
    return false;
  }
  length = size;
  return true;
}

void USBDevice::resyncFrame() {
  if (!interface_) return;
  UInt64 frame = 0;
  AbsoluteTime time;
  (*interface_)->GetBusFrameNumber(interface_, &frame, &time);
  nextReadFrame_ = frame + 8;
  nextWriteFrame_ = frame + 8;
}

bool USBDevice::startStreaming(uint32_t sampleRate, size_t microframesPerTransfer,
                               size_t transfersInFlight) {
  if (streaming_.load()) return true;
  if (!interface_) return false;
  sampleRate_ = sampleRate;
  framesPerTransfer_ = microframesPerTransfer;
  transfersInFlight_ = std::max<size_t>(2, transfersInFlight);
  size_t maxSamplesPerMicroframe = (sampleRate + 7999) / 8000;
  maxBytesPerMicroframe_ = maxSamplesPerMicroframe * 6;
  if (requestBytesOverride_) maxBytesPerMicroframe_ = requestBytesOverride_;
  sampleAccumulator_ = 0;

  input_.clear();
  output_.clear();

  if (!setAlternate(STREAM_ALT_SETTING)) return false;

  UInt8 endpointCount = 0;
  (*interface_)->GetNumEndpoints(interface_, &endpointCount);
  inPipeRef_ = outPipeRef_ = 0;
  for (UInt8 ref = 1; ref <= endpointCount; ref++) {
    UInt8 direction = 0, number = 0, type = 0, interval = 0;
    UInt16 maxPacket = 0;
    (*interface_)->GetPipeProperties(interface_, ref, &direction, &number, &type, &maxPacket,
                                     &interval);
    UInt8 address = (UInt8)((direction ? 0x80 : 0x00) | number);
    if (address == ENDPOINT_ISOC_IN && type == 1) inPipeRef_ = ref;
    if (address == ENDPOINT_ISOC_OUT && type == 1) outPipeRef_ = ref;
  }
  if (!inPipeRef_ || !outPipeRef_) {
    lastError_ = "isochronous pipes not found";
    (*interface_)->SetAlternateInterface(interface_, 0);
    return false;
  }

  const size_t transferBytes = framesPerTransfer_ * maxBytesPerMicroframe_;
  freeTransfers();
  for (size_t i = 0; i < transfersInFlight_; i++) {
    Transfer read;
    read.frameList = (IOUSBIsocFrame*)calloc(framesPerTransfer_, sizeof(IOUSBIsocFrame));
    read.buffer = (uint8_t*)calloc(transferBytes, 1);
    read.capacity = transferBytes;
    readTransfers_.push_back(read);

    Transfer write;
    write.frameList = (IOUSBIsocFrame*)calloc(framesPerTransfer_, sizeof(IOUSBIsocFrame));
    write.buffer = (uint8_t*)calloc(transferBytes, 1);
    write.capacity = transferBytes;
    writeTransfers_.push_back(write);
  }

  const size_t targetFrames = std::max<size_t>(sampleRate_ / 100, 128);
  std::vector<int32_t> silence(targetFrames * 2, 0);
  output_.write(silence.data(), targetFrames);

  resyncFrame();
  streaming_.store(true);
  for (size_t i = 0; i < transfersInFlight_; i++) {
    submitRead();
    submitWrite();
  }
  return true;
}

bool USBDevice::submitRead() {
  if (!streaming_.load() || !interface_ || !inPipeRef_) return false;
  Transfer& transfer = readTransfers_[readTransferIndex_ % readTransfers_.size()];
  if (transfer.active) return false;
  for (size_t i = 0; i < framesPerTransfer_; i++) {
    transfer.frameList[i].frStatus = 0;
    transfer.frameList[i].frReqCount = (UInt16)maxBytesPerMicroframe_;
    transfer.frameList[i].frActCount = 0;
  }
  UInt64 start = nextReadFrame_;
  IOReturn result = (*interface_)->ReadIsochPipeAsync(
      interface_, inPipeRef_, transfer.buffer, start, (UInt32)framesPerTransfer_, transfer.frameList,
      &USBDevice::readComplete, this);
  if (result != kIOReturnSuccess) {
    readSubmitFailures_.fetch_add(1);
    UInt64 frame = 0;
    AbsoluteTime time;
    (*interface_)->GetBusFrameNumber(interface_, &frame, &time);
    nextReadFrame_ = frame + 16;
    return false;
  }
  transfer.startFrame = start;
  transfer.active = true;
  nextReadFrame_ = start + (framesPerTransfer_ + 7) / 8;
  readTransferIndex_++;
  return true;
}

bool USBDevice::submitWrite() {
  if (!streaming_.load() || !interface_ || !outPipeRef_) return false;
  Transfer& transfer = writeTransfers_[writeTransferIndex_ % writeTransfers_.size()];
  if (transfer.active) return false;

  size_t offset = 0;
  std::vector<int32_t> frames;
  for (size_t i = 0; i < framesPerTransfer_; i++) {
    size_t samples = 0;
    if (sampleRate_ % 8000 == 0) {
      samples = sampleRate_ / 8000;
    } else {
      sampleAccumulator_ += sampleRate_;
      samples = sampleAccumulator_ / 8000;
      sampleAccumulator_ %= 8000;
    }
    size_t bytes = samples * 6;
    if (offset + bytes > transfer.capacity) break;
    frames.resize(samples * 2);
    size_t got = output_.read(frames.data(), samples);
    if (got < samples) {
      std::fill(frames.begin() + got * 2, frames.end(), 0);
    }
    for (size_t s = 0; s < samples; s++) {
      store24(transfer.buffer + offset + s * 6, frames[s * 2]);
      store24(transfer.buffer + offset + s * 6 + 3, frames[s * 2 + 1]);
    }
    transfer.frameList[i].frStatus = 0;
    transfer.frameList[i].frReqCount = (UInt16)bytes;
    transfer.frameList[i].frActCount = 0;
    offset += bytes;
  }

  UInt64 start = nextWriteFrame_;
  IOReturn result = (*interface_)->WriteIsochPipeAsync(
      interface_, outPipeRef_, transfer.buffer, start, (UInt32)framesPerTransfer_, transfer.frameList,
      &USBDevice::writeComplete, this);
  if (result != kIOReturnSuccess) {
    writeSubmitFailures_.fetch_add(1);
    lastWriteStatus_.store((int32_t)result);
    UInt64 frame = 0;
    AbsoluteTime time;
    (*interface_)->GetBusFrameNumber(interface_, &frame, &time);
    nextWriteFrame_ = frame + 16;
    return false;
  }
  transfer.startFrame = start;
  transfer.active = true;
  nextWriteFrame_ = start + (framesPerTransfer_ + 7) / 8;
  writeTransferIndex_++;
  return true;
}

void USBDevice::readComplete(void* refCon, IOReturn result, void* arg0) {
  static_cast<USBDevice*>(refCon)->handleReadComplete(result, arg0);
}

void USBDevice::writeComplete(void* refCon, IOReturn result, void* arg0) {
  static_cast<USBDevice*>(refCon)->handleWriteComplete(result, arg0);
}

void USBDevice::handleReadComplete(IOReturn result, void* arg0) {
  Transfer* transfer = nullptr;
  for (auto& candidate : readTransfers_) {
    if (candidate.frameList == arg0) {
      transfer = &candidate;
      break;
    }
  }
  if (!transfer || !transfer->active) return;
  transfer->active = false;
  readCompletions_.fetch_add(1);
  if (result != kIOReturnSuccess) readErrors_.fetch_add(1);

  if (frameListener_) frameListener_(transfer->frameList, framesPerTransfer_);
  size_t totalBytes = 0;
  std::vector<int32_t> samples;
  size_t offset = 0;
  for (size_t i = 0; i < framesPerTransfer_; i++) {
    UInt16 bytes = transfer->frameList[i].frActCount;
    if (bytes > maxBytesPerMicroframe_) bytes = (UInt16)maxBytesPerMicroframe_;
    size_t sampleCount = bytes / 6;
    for (size_t s = 0; s < sampleCount; s++) {
      const uint8_t* frame = transfer->buffer + offset + s * 6;
      samples.push_back(signExtend24(frame));
      samples.push_back(signExtend24(frame + 3));
    }
    offset += maxBytesPerMicroframe_;
    totalBytes += bytes;
  }
  readBytes_.fetch_add(totalBytes);
  if (!samples.empty()) {
    input_.write(samples.data(), samples.size() / 2);
  }
  if (inputListener_) inputListener_(totalBytes);

  if (streaming_.load()) {
    submitRead();
    if (result == kIOReturnSuccess) {
      // no-op; keep scheduling
    }
  }
}

void USBDevice::handleWriteComplete(IOReturn, void* arg0) {
  Transfer* transfer = nullptr;
  for (auto& candidate : writeTransfers_) {
    if (candidate.frameList == arg0) {
      transfer = &candidate;
      break;
    }
  }
  if (!transfer || !transfer->active) return;
  transfer->active = false;
  writeCompletions_.fetch_add(1);
  if (streaming_.load()) {
    submitWrite();
  }
}

void USBDevice::stopStreaming() {
  if (!streaming_.exchange(false)) {
    return;
  }
  if (interface_) {
    if (inPipeRef_) (*interface_)->AbortPipe(interface_, inPipeRef_);
    if (outPipeRef_) (*interface_)->AbortPipe(interface_, outPipeRef_);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  if (interface_) {
    (*interface_)->SetAlternateInterface(interface_, 0);
  }
}

void USBDevice::freeTransfers() {
  for (auto& transfer : readTransfers_) {
    free(transfer.frameList);
    free(transfer.buffer);
  }
  for (auto& transfer : writeTransfers_) {
    free(transfer.frameList);
    free(transfer.buffer);
  }
  readTransfers_.clear();
  writeTransfers_.clear();
  readTransferIndex_ = writeTransferIndex_ = 0;
}

}  // namespace amon
