#pragma once

#include <cstdint>

namespace amon {

constexpr uint32_t kSharedMagic = 0x414D4F4EU;
constexpr uint32_t kSharedVersion = 3;
constexpr uint32_t kSharedMidiVersion = 1;
constexpr const char* kSharedStatePath = "/tmp/com.amon.hal.state";
constexpr const char* kSharedLevelsPath = "/tmp/com.amon.hal.levels";
constexpr const char* kSharedMidiInPath = "/tmp/com.amon.hal.midi.in";
constexpr const char* kSharedMidiOutPath = "/tmp/com.amon.hal.midi.out";

struct SharedState {
  uint32_t magic;
  uint32_t version;
  float volumeLeft;
  float volumeRight;
  float inputGain;
  uint32_t outputMute;
  uint32_t inputMute;
  uint32_t inputSource;
  uint32_t monitor;
  uint32_t link;
  uint32_t sequence;
};

struct SharedMIDI {
  uint32_t magic;
  uint32_t version;
  uint32_t sequence;
  uint32_t length;
  uint8_t data[256];
};

struct SharedLevels {
  uint32_t magic;
  uint32_t sequence;
  float inputLeft;
  float inputRight;
  float outputLeft;
  float outputRight;
};

}  // namespace amon
