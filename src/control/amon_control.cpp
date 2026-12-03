#include "amon_control.h"

namespace amon {
namespace {

void appendBit(std::array<uint8_t, REGISTER_SEQUENCE_BYTES>& out, size_t& offset, bool one) {
  if (one) {
    out[offset++] = CODEC_BASE | 0xC0;
    out[offset++] = CODEC_BASE | 0xE0;
  } else {
    out[offset++] = CODEC_BASE | 0x80;
    out[offset++] = CODEC_BASE | 0xA0;
  }
}

}  // namespace

std::array<uint8_t, REGISTER_SEQUENCE_BYTES> encodeRegisterWrite(uint8_t address,
                                                                 uint16_t value) {
  std::array<uint8_t, REGISTER_SEQUENCE_BYTES> out{};
  uint16_t word = (uint16_t)((address << 9) | (value & 0x1FF));
  size_t offset = 0;
  for (int bit = 15; bit >= 0; bit--) {
    appendBit(out, offset, (word >> bit) & 1);
  }
  out[offset++] = CODEC_BASE | 0x80;
  out[offset++] = CODEC_BASE & 0x7F;
  out[offset++] = CODEC_BASE | 0x80;
  return out;
}

bool sendRegister(USBDevice& device, uint8_t address, uint16_t value,
                  uint32_t delayMicroseconds) {
  auto sequence = encodeRegisterWrite(address, value);
  return device.writeControlSequence(sequence.data(), sequence.size(), delayMicroseconds);
}

bool setInputSource(USBDevice& device, InputSource source, uint32_t delayMicroseconds) {
  uint16_t value = 0;
  switch (source) {
    case InputSource::Line:
      value = 0x10;
      break;
    case InputSource::Mic:
      value = 0x08;
      break;
    case InputSource::Aux:
      value = 0x04;
      break;
  }
  return sendRegister(device, (uint8_t)CodecRegister::AdcInputMux, value, delayMicroseconds);
}

bool setInputMute(USBDevice& device, bool muted, uint32_t delayMicroseconds) {
  uint16_t value = muted ? MUTE_BIT : (uint16_t)(MUTE_BIT | INPUT_VOLUME_MAX);
  if (!sendRegister(device, (uint8_t)CodecRegister::AdcLeftVolume, value, delayMicroseconds)) {
    return false;
  }
  return sendRegister(device, (uint8_t)CodecRegister::AdcRightVolume, value, delayMicroseconds);
}

bool setOutputVolume(USBDevice& device, uint8_t left, uint8_t right, bool muted,
                     uint32_t delayMicroseconds) {
  uint16_t leftValue = muted ? MUTE_BIT : (uint16_t)(MUTE_BIT | (left & VOLUME_MASK));
  uint16_t rightValue = muted ? MUTE_BIT : (uint16_t)(MUTE_BIT | (right & VOLUME_MASK));
  if (!sendRegister(device, (uint8_t)CodecRegister::DacLeftVolume, leftValue, delayMicroseconds)) {
    return false;
  }
  return sendRegister(device, (uint8_t)CodecRegister::DacRightVolume, rightValue, delayMicroseconds);
}

bool setMonitor(USBDevice& device, bool enabled, uint32_t delayMicroseconds) {
  return sendRegister(device, (uint8_t)CodecRegister::MonitorControl, enabled ? 0x05 : 0x01,
                      delayMicroseconds);
}

bool initializeCodec(USBDevice& device, uint32_t delayMicroseconds) {
  return sendRegister(device, (uint8_t)CodecRegister::AdcControl, 0x00, delayMicroseconds);
}

}  // namespace amon
