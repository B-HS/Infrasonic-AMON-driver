#include "usb/amon_usb.h"
#include "control/amon_control.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

namespace {

struct Level {
  size_t frames = 0;
  double rms = 0;
  int peak = 0;
};

Level measure(amon::USBDevice& usb, int milliseconds) {
  std::vector<int32_t> buffer(2048 * 2);
  double sum = 0;
  int peak = 0;
  size_t total = 0;
  auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
  while (std::chrono::steady_clock::now() < end) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    while (true) {
      size_t got = usb.inputRing().read(buffer.data(), 2048);
      if (!got) break;
      for (size_t i = 0; i < got * 2; i++) {
        int v = buffer[i];
        if (std::abs(v) > peak) peak = std::abs(v);
        double f = v / 8388608.0;
        sum += f * f;
      }
      total += got;
    }
  }
  Level level;
  level.frames = total;
  level.rms = total ? std::sqrt(sum / (total * 2)) : 0;
  level.peak = peak;
  return level;
}

void printLevel(const char* label, const Level& level) {
  printf("%s: frames=%zu rms=%.6f peak=%d\n", label, level.frames, level.rms, level.peak);
}

}  // namespace

int main() {
  auto devices = amon::USBDevice::scan();
  if (devices.empty()) { printf("not found\n"); return 1; }
  amon::USBDevice usb;
  if (!usb.openFirst()) { printf("open failed: %s\n", usb.lastError().c_str()); return 1; }
  uint32_t rate = 0;
  usb.getSampleRate(rate);
  printf("rate=%u\n", rate);
  if (!usb.startStreaming(rate, 32, 4)) { printf("start failed: %s\n", usb.lastError().c_str()); return 1; }
  std::this_thread::sleep_for(std::chrono::milliseconds(500));

  printf("mic=%d muteoff=%d\n", amon::setInputSource(usb, amon::InputSource::Mic, 1000),
         amon::setInputMute(usb, false, 1000));
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  printLevel("unmuted mic", measure(usb, 800));

  printf("mute on=%d\n", amon::setInputMute(usb, true, 1000));
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  printLevel("muted mic", measure(usb, 800));

  printf("mute off=%d\n", amon::setInputMute(usb, false, 1000));
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  printLevel("unmuted again", measure(usb, 800));

  usb.stopStreaming();
  usb.close();
  return 0;
}
