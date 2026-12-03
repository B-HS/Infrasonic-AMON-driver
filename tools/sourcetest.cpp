#include "usb/amon_usb.h"
#include "control/amon_control.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

static void measure(amon::USBDevice& usb, const char* label) {
  std::vector<int32_t> buffer(2048 * 2);
  double sum = 0; int peak = 0; size_t total = 0;
  auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(600);
  while (std::chrono::steady_clock::now() < end) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    while (true) {
      size_t got = usb.inputRing().read(buffer.data(), 2048);
      if (!got) break;
      for (size_t i = 0; i < got * 2; i++) {
        int v = buffer[i];
        if (std::abs(v) > peak) peak = std::abs(v);
        double f = v / 8388608.0; sum += f * f;
      }
      total += got;
    }
  }
  printf("%s: frames=%zu rms=%.6f peak=%d\n", label, total, total ? std::sqrt(sum/(total*2)) : 0.0, peak);
}

int main() {
  auto devices = amon::USBDevice::scan();
  if (devices.empty()) { printf("not found\n"); return 1; }
  amon::USBDevice usb;
  if (!usb.openFirst()) { printf("open failed\n"); return 1; }
  uint32_t rate = 0; usb.getSampleRate(rate);
  if (!usb.startStreaming(rate, 32, 4)) { printf("start failed\n"); return 1; }
  std::this_thread::sleep_for(std::chrono::milliseconds(400));
  struct { amon::InputSource source; const char* name; } sources[] = {
    {amon::InputSource::Mic, "mic"}, {amon::InputSource::Line, "line"}, {amon::InputSource::Aux, "aux"},
  };
  for (auto& s : sources) {
    printf("set %s=%d\n", s.name, amon::setInputSource(usb, s.source, 1000));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    measure(usb, s.name);
  }
  usb.stopStreaming();
  usb.close();
  return 0;
}
