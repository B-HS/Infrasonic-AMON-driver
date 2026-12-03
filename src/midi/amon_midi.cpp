#include "midi/amon_midi.h"

#include <fcntl.h>
#include <os/log.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstring>

#include "control/amon_shared.h"

namespace amon {
namespace {

constexpr uint8_t kMidiCPort = 0xE0;
constexpr uint8_t kMidiPadding = 0xFD;
constexpr size_t kPacketBytes = 9;
constexpr size_t kMidiSlotBytes = 4;
constexpr size_t kMidiPacketBytes = 8;
constexpr size_t kMaxMessageBytes = 256;

os_log_t midiLog() {
  static os_log_t log = os_log_create("com.amon.hal", "midi");
  return log;
}

bool isControlCPort(uint8_t value) {
  switch (value) {
    case 0x1F:
    case 0x3F:
    case 0x5F:
    case 0x7F:
    case 0x9F:
    case 0xBF:
    case 0xDF:
      return true;
    default:
      return false;
  }
}

bool readSharedMidi(const char* path, SharedMIDI& message) {
  int fd = open(path, O_RDONLY);
  if (fd < 0) return false;
  ssize_t count = read(fd, &message, sizeof(message));
  close(fd);
  if (count != (ssize_t)sizeof(message)) return false;
  if (message.magic != kSharedMagic || message.version != kSharedMidiVersion) return false;
  if (message.length > kMaxMessageBytes) return false;
  return true;
}

bool writeSharedMidi(const char* path, SharedMIDI& message) {
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return false;
  ssize_t count = write(fd, &message, sizeof(message));
  close(fd);
  return count == (ssize_t)sizeof(message);
}

uint32_t currentMidiSequence(const char* path) {
  SharedMIDI message = {};
  if (!readSharedMidi(path, message)) return 0;
  return message.sequence;
}

}  // namespace

MIDIBridge::MIDIBridge(USBDevice& usb) : usb_(usb) {}

MIDIBridge::~MIDIBridge() { stop(); }

bool MIDIBridge::start() {
  if (running_.load()) return true;
  lastOutSequence_ = currentMidiSequence(kSharedMidiOutPath);
  inSequence_ = currentMidiSequence(kSharedMidiInPath);
  running_.store(true);
  outThread_ = std::thread([this] { outLoop(); });
  inThread_ = std::thread([this] { inLoop(); });
  os_log(midiLog(), "USB MIDI bridge started (cport 0x%02X)", kMidiCPort);
  return true;
}

void MIDIBridge::stop() {
  if (!running_.exchange(false)) return;
  if (outThread_.joinable()) outThread_.join();
  if (inThread_.joinable()) inThread_.join();
  os_log(midiLog(), "USB MIDI bridge stopped");
}

bool MIDIBridge::readOutMessage(uint8_t* data, size_t& length) {
  std::lock_guard<std::mutex> lock(fileMutex_);
  SharedMIDI message = {};
  if (!readSharedMidi(kSharedMidiOutPath, message)) return false;
  if (message.sequence == lastOutSequence_ || message.sequence == 0) return false;
  lastOutSequence_ = message.sequence;
  length = message.length;
  if (length > kMaxMessageBytes) length = kMaxMessageBytes;
  std::memcpy(data, message.data, length);
  return length > 0;
}

void MIDIBridge::outLoop() {
  uint8_t message[kMaxMessageBytes] = {};
  bool lastStreaming = false;
  while (running_.load()) {
    bool streaming = usb_.isStreaming();
    if (streaming != lastStreaming) {
      os_log(midiLog(), "MIDI out stream state %{public}s", streaming ? "up" : "down");
      lastStreaming = streaming;
    }
    if (!streaming) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      continue;
    }
    size_t length = 0;
    if (!readOutMessage(message, length)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
      continue;
    }
    size_t offset = 0;
    while (offset < length && running_.load()) {
      size_t count = std::min(kMidiSlotBytes, length - offset);
      uint8_t packet[kPacketBytes] = {kMidiPadding, kMidiPadding, kMidiPadding, kMidiPadding,
                                      kMidiPadding, kMidiPadding, kMidiPadding, kMidiPadding,
                                      kMidiCPort};
      for (size_t i = 0; i < count; i++) {
        packet[i] = message[offset + i];
      }
      size_t written = 0;
      if (!usb_.writeBulk(packet, sizeof(packet), written)) {
        os_log(midiLog(), "MIDI bulk write failed: %{public}s", usb_.lastError().c_str());
        break;
      }
      static std::atomic<uint64_t> sentPackets{0};
      uint64_t sent = sentPackets.fetch_add(1);
      if (sent < 4 || sent % 100 == 0) {
        os_log(midiLog(), "MIDI out packet %{public}llu (%zu bytes)",
               (unsigned long long)sent + 1, count);
      }
      offset += count;
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }
}

void MIDIBridge::inLoop() {
  uint8_t buffer[512] = {};
  while (running_.load()) {
    if (!usb_.isStreaming()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      continue;
    }
    size_t length = sizeof(buffer);
    if (!usb_.readInterrupt(buffer, length, 20) || length < kPacketBytes) {
      continue;
    }
    uint8_t message[kMaxMessageBytes] = {};
    size_t messageLength = 0;
    size_t offset = 0;
    while (offset + kPacketBytes <= length && messageLength < kMaxMessageBytes) {
      uint8_t cport = buffer[offset + 8];
      if (!isControlCPort(cport)) {
        for (size_t i = 0; i < kMidiPacketBytes && messageLength < kMaxMessageBytes; i++) {
          uint8_t value = buffer[offset + i];
          if (value != kMidiPadding) message[messageLength++] = value;
        }
      }
      offset += kPacketBytes;
    }
    if (messageLength > 0) writeInMessage(message, messageLength);
  }
}

void MIDIBridge::writeInMessage(const uint8_t* data, size_t length) {
  if (length == 0) return;
  SharedMIDI message = {};
  message.magic = kSharedMagic;
  message.version = kSharedMidiVersion;
  message.sequence = ++inSequence_;
  message.length = (uint32_t)std::min(length, kMaxMessageBytes);
  std::memcpy(message.data, data, message.length);
  std::lock_guard<std::mutex> lock(fileMutex_);
  if (!writeSharedMidi(kSharedMidiInPath, message)) {
    os_log(midiLog(), "MIDI input file write failed");
  }
}

}  // namespace amon
