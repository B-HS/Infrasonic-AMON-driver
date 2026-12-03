#pragma once

#include <array>
#include <cstdint>

#include "usb/amon_usb.h"

namespace amon {

constexpr uint8_t CODEC_BASE = 0x9F;
constexpr size_t REGISTER_SEQUENCE_BYTES = 35;

enum class InputSource : uint8_t {
  Line = 0,
  Mic = 1,
  Aux = 2,
};

enum class CodecRegister : uint8_t {
  DacLeftVolume = 0x03,
  DacRightVolume = 0x04,
  AdcControl = 0x0D,
  AdcLeftVolume = 0x0E,
  AdcRightVolume = 0x0F,
  AdcInputMux = 0x15,
  MonitorControl = 0x16,
};

constexpr uint16_t MUTE_BIT = 0x100;
constexpr uint16_t VOLUME_MASK = 0xFF;
constexpr uint16_t INPUT_VOLUME_MAX = 0xFF;
constexpr uint16_t OUTPUT_VOLUME_MAX = 0xFF;

std::array<uint8_t, REGISTER_SEQUENCE_BYTES> encodeRegisterWrite(uint8_t address, uint16_t value);

bool sendRegister(USBDevice& device, uint8_t address, uint16_t value,
                  uint32_t delayMicroseconds = 1000);

bool setInputSource(USBDevice& device, InputSource source, uint32_t delayMicroseconds = 1000);
bool setInputMute(USBDevice& device, bool muted, uint32_t delayMicroseconds = 1000);
bool setOutputVolume(USBDevice& device, uint8_t left, uint8_t right, bool muted,
                     uint32_t delayMicroseconds = 1000);
bool setMonitor(USBDevice& device, bool enabled, uint32_t delayMicroseconds = 1000);
bool initializeCodec(USBDevice& device, uint32_t delayMicroseconds = 1000);

}  // namespace amon
