#include "usb/amon_usb.h"
#include "control/amon_control.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

static void drain(amon::USBDevice& usb) {
  std::vector<int32_t> buffer(4096 * 2);
  while (usb.inputRing().read(buffer.data(), 4096)) {
  }
}

static double measure(amon::USBDevice& usb, int milliseconds, size_t* framesOut) {
  std::vector<int32_t> buffer(2048 * 2);
  double sum = 0;
  size_t total = 0;
  int peak = 0;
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
  *framesOut = total;
  double rms = total ? std::sqrt(sum / (total * 2)) : 0.0;
  return rms;
}

int main() {
  auto devices = amon::USBDevice::scan();
  if (devices.empty()) { printf("not found\n"); return 1; }
  amon::USBDevice usb;
  if (!usb.openFirst()) { printf("open failed\n"); return 1; }
  uint32_t rate = 0;
  usb.getSampleRate(rate);
  if (!usb.startStreaming(rate, 32, 4)) { printf("start failed\n"); return 1; }
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  amon::setInputSource(usb, amon::InputSource::Line, 1000);
  for (int cycle = 0; cycle < 3; cycle++) {
    amon::setInputMute(usb, false, 1000);
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    drain(usb);
    size_t f1 = 0;
    double r1 = measure(usb, 800, &f1);
    amon::setInputMute(usb, true, 1000);
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    drain(usb);
    size_t f2 = 0;
    double r2 = measure(usb, 800, &f2);
    printf("cycle %d: unmuted rms=%.6f frames=%zu | muted rms=%.6f frames=%zu\n", cycle, r1, f1, r2, f2);
  }
  amon::setInputMute(usb, false, 1000);
  usb.stopStreaming();
  usb.close();
  return 0;
}
