#pragma once

#include <CoreAudio/CoreAudio.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace amon {

constexpr uint16_t VENDOR_ID = 0x1A4E;
constexpr uint16_t PRODUCT_ID = 0x7021;
constexpr uint8_t STREAM_INTERFACE = 1;
constexpr uint8_t STREAM_ALT_SETTING = 1;
constexpr uint8_t ENDPOINT_ISOC_IN = 0x81;
constexpr uint8_t ENDPOINT_ISOC_OUT = 0x02;
constexpr uint8_t ENDPOINT_INTERRUPT_IN = 0x83;
constexpr uint8_t ENDPOINT_BULK_OUT = 0x04;

struct DeviceInfo {
  io_service_t service = 0;
  std::string productName;
  std::string manufacturer;
  uint16_t vendorID = 0;
  uint16_t productID = 0;
  uint32_t locationID = 0;
};

class SampleRing {
 public:
  explicit SampleRing(size_t capacityFrames);
  SampleRing(const SampleRing&) = delete;
  SampleRing& operator=(const SampleRing&) = delete;

  size_t write(const int32_t* interleavedStereo, size_t frameCount);
  size_t read(int32_t* interleavedStereo, size_t frameCount);
  size_t availableFrames() const;
  size_t freeFrames() const;
  void clear();

 private:
  std::vector<int32_t> data_;
  size_t capacity_;
  std::atomic<size_t> writeIndex_{0};
  std::atomic<size_t> readIndex_{0};
};

class USBDevice {
 public:
  USBDevice();
  ~USBDevice();
  USBDevice(const USBDevice&) = delete;
  USBDevice& operator=(const USBDevice&) = delete;

  static std::vector<DeviceInfo> scan();

  bool open(const DeviceInfo& info);
  bool openFirst();
  void close();
  bool isOpen() const { return device_ != nullptr; }

  bool getSampleRate(uint32_t& rate);
  bool setSampleRate(uint32_t rate);
  bool setAlternate(uint8_t alt);

  bool writeBulk(const void* data, size_t length, size_t& written);
  bool writeControlByte(uint8_t value);
  bool writeControlSequence(const uint8_t* bytes, size_t count, uint32_t delayMicroseconds);
  bool readInterrupt(void* buffer, size_t& length, uint32_t timeoutMilliseconds = 500);

  bool startStreaming(uint32_t sampleRate, size_t microframesPerTransfer, size_t transfersInFlight);
  void stopStreaming();
  bool isStreaming() const { return streaming_; }

  SampleRing& inputRing() { return input_; }
  SampleRing& outputRing() { return output_; }

  void setInputListener(std::function<void(size_t bytes)> listener) { inputListener_ = std::move(listener); }
  void setFrameListener(std::function<void(const IOUSBIsocFrame*, size_t)> listener) { frameListener_ = std::move(listener); }
  void setIsoRequestBytes(size_t bytes) { requestBytesOverride_ = bytes; }
  std::string lastError() const { return lastError_; }
  std::string pipeInfo() const;
  uint64_t busFrame();
  uint64_t readCompletionCount() const { return readCompletions_.load(); }
  uint64_t readByteCount() const { return readBytes_.load(); }
  uint64_t readErrorCount() const { return readErrors_.load(); }
  uint64_t writeCompletionCount() const { return writeCompletions_.load(); }
  uint64_t readSubmitFailures() const { return readSubmitFailures_.load(); }
  uint64_t writeSubmitFailures() const { return writeSubmitFailures_.load(); }
  int32_t lastWriteStatus() const { return lastWriteStatus_.load(); }

 private:
  static void readComplete(void* refCon, IOReturn result, void* arg0);
  static void writeComplete(void* refCon, IOReturn result, void* arg0);
  void handleReadComplete(IOReturn result, void* arg0);
  void handleWriteComplete(IOReturn result, void* arg0);

  void runLoopMain();
  void scheduleReads();
  void scheduleWrites();
  bool submitRead();
  bool submitWrite();
  bool ensureRunLoop();
  void resyncFrame();
  void refreshPipes();
  void freeTransfers();

  io_service_t deviceService_ = 0;
  IOUSBDeviceInterface** device_ = nullptr;
  IOUSBInterfaceInterface** interface_ = nullptr;
  IOCFPlugInInterface** plugin_ = nullptr;
  IOCFPlugInInterface** interfacePlugin_ = nullptr;

  uint8_t inPipeRef_ = 0;
  uint8_t outPipeRef_ = 0;
  uint8_t interruptInRef_ = 0;
  uint8_t bulkOutRef_ = 0;

  std::atomic<bool> streaming_{false};
  std::atomic<bool> runLoopReady_{false};
  CFRunLoopRef runLoop_ = nullptr;
  CFRunLoopSourceRef eventSource_ = nullptr;
  std::unique_ptr<std::thread> runLoopThread_;
  std::atomic<bool> runLoopStopping_{false};

  uint32_t sampleRate_ = 48000;
  size_t framesPerTransfer_ = 8;
  size_t maxBytesPerMicroframe_ = 72;
  size_t requestBytesOverride_ = 0;
  size_t transfersInFlight_ = 4;

  struct Transfer {
    IOUSBIsocFrame* frameList = nullptr;
    uint8_t* buffer = nullptr;
    size_t capacity = 0;
    uint64_t startFrame = 0;
    bool active = false;
  };
  std::vector<Transfer> readTransfers_;
  std::vector<Transfer> writeTransfers_;

  uint64_t nextReadFrame_ = 0;
  uint64_t nextWriteFrame_ = 0;
  size_t readTransferIndex_ = 0;
  size_t writeTransferIndex_ = 0;

  SampleRing input_{65536};
  SampleRing output_{65536};

  std::function<void(size_t)> inputListener_;
  std::function<void(const IOUSBIsocFrame*, size_t)> frameListener_;
  std::string lastError_;
  std::recursive_mutex writeMutex_;

  uint64_t sampleAccumulator_ = 0;
  std::atomic<uint64_t> readCompletions_{0};
  std::atomic<uint64_t> readBytes_{0};
  std::atomic<uint64_t> readErrors_{0};
  std::atomic<uint64_t> writeCompletions_{0};
  std::atomic<uint64_t> readSubmitFailures_{0};
  std::atomic<uint64_t> writeSubmitFailures_{0};
  std::atomic<int32_t> lastWriteStatus_{0};
};

}  // namespace amon
