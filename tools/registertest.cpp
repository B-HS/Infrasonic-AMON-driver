#include "usb/amon_usb.h"
#include "control/amon_control.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

static double measure(amon::USBDevice& usb, int milliseconds, size_t* framesOut = nullptr) {
  std::vector<int32_t> buffer(2048 * 2);
  double sum = 0;
  size_t total = 0;
  auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
  while (std::chrono::steady_clock::now() < end) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    while (true) {
      size_t got = usb.inputRing().read(buffer.data(), 2048);
      if (!got) break;
      for (size_t i = 0; i < got * 2; i++) {
        double f = buffer[i] / 8388608.0;
        sum += f * f;
      }
      total += got;
    }
  }
  if (framesOut) *framesOut = total;
  return total ? std::sqrt(sum / (total * 2)) : 0.0;
}

int main(int argc, char** argv) {
  if (argc < 3) {
    printf("usage: registertest address value [address value ...]\n");
    return 1;
  }
  auto devices = amon::USBDevice::scan();
  if (devices.empty()) { printf("not found\n"); return 1; }
  amon::USBDevice usb;
  if (!usb.openFirst()) { printf("open failed\n"); return 1; }
  uint32_t rate = 0;
  usb.getSampleRate(rate);
  if (!usb.startStreaming(rate, 32, 4)) { printf("start failed\n"); return 1; }
  std::this_thread::sleep_for(std::chrono::milliseconds(400));
  amon::setInputSource(usb, amon::InputSource::Line, 1000);
  amon::setInputMute(usb, false, 1000);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  size_t frames = 0;
  double before = measure(usb, 500, &frames);
  printf("before: rms=%.6f frames=%zu\n", before, frames);
  for (int i = 1; i + 1 < argc; i += 2) {
    uint8_t address = (uint8_t)strtoul(argv[i], nullptr, 0);
    uint16_t value = (uint16_t)strtoul(argv[i + 1], nullptr, 0);
    bool ok = amon::sendRegister(usb, address, value, 1000);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    frames = 0;
    double after = measure(usb, 500, &frames);
    printf("reg 0x%02X=0x%03X ok=%d rms=%.6f frames=%zu\n", address, value, ok, after, frames);
  }
  usb.stopStreaming();
  usb.close();
  return 0;
}
