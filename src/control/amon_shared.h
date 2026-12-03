#pragma once

#include <cstdint>

namespace amon {

constexpr uint32_t kSharedMagic = 0x414D4F4EU;
constexpr uint32_t kSharedVersion = 1;
constexpr const char* kSharedStatePath = "/tmp/com.amon.hal.state";
constexpr const char* kSharedLevelsPath = "/tmp/com.amon.hal.levels";

struct SharedState {
  uint32_t magic;
  uint32_t version;
  float volume;
  uint32_t outputMute;
  uint32_t inputMute;
  uint32_t inputSource;
  uint32_t monitor;
  uint32_t sequence;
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
