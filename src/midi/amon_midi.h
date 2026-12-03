#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>

#include "usb/amon_usb.h"

namespace amon {

class MIDIBridge {
 public:
  explicit MIDIBridge(USBDevice& usb);
  ~MIDIBridge();
  MIDIBridge(const MIDIBridge&) = delete;
  MIDIBridge& operator=(const MIDIBridge&) = delete;

  bool start();
  void stop();
  bool isRunning() const { return running_.load(); }

 private:
  void outLoop();
  void inLoop();
  bool readOutMessage(uint8_t* data, size_t& length);
  void writeInMessage(const uint8_t* data, size_t length);

  USBDevice& usb_;
  std::atomic<bool> running_{false};
  std::thread outThread_;
  std::thread inThread_;
  std::mutex fileMutex_;
  uint32_t lastOutSequence_ = 0;
  uint32_t inSequence_ = 0;
};

}  // namespace amon
