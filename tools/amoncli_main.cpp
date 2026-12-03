#include "src/usb/amon_usb.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>

int main(int argc, char** argv) {
  auto devices = amon::USBDevice::scan();
  if (devices.empty()) {
    printf("AMON not found\n");
    return 1;
  }
  printf("found %zu device(s)\n", devices.size());
  amon::USBDevice usb;
  if (!usb.openFirst()) {
    printf("open failed: %s\n", usb.lastError().c_str());
    return 1;
  }
  uint32_t rate = 0;
  if (usb.getSampleRate(rate)) {
    printf("current sample rate: %u\n", rate);
  } else {
    printf("getSampleRate failed: %s\n", usb.lastError().c_str());
  }
  uint32_t requested = argc > 1 ? (uint32_t)strtoul(argv[1], nullptr, 0) : 0;
  if (requested && requested != rate) {
    if (usb.setSampleRate(requested)) {
      printf("set sample rate: %u\n", requested);
      rate = requested;
    } else {
      printf("setSampleRate failed: %s\n", usb.lastError().c_str());
    }
  }
  if (!usb.startStreaming(rate ? rate : 48000, 8, 4)) {
    printf("start streaming failed: %s\n", usb.lastError().c_str());
    return 1;
  }
  printf("streaming at %u\n", rate ? rate : 48000);
  std::atomic<uint64_t> bytes{0};
  usb.setInputListener([&](size_t count) { bytes.fetch_add(count); });
  const auto start = std::chrono::steady_clock::now();
  while (std::chrono::steady_clock::now() - start < std::chrono::seconds(3)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    size_t available = usb.inputRing().availableFrames();
    printf("input available=%zu frames, usb bytes=%llu\n", available, (unsigned long long)bytes.load());
  }
  int32_t buffer[512 * 2];
  size_t total = 0;
  double sum = 0;
  int peak = 0;
  while (true) {
    size_t got = usb.inputRing().read(buffer, 512);
    if (!got) break;
    for (size_t i = 0; i < got * 2; i++) {
      int v = buffer[i] >> 8;
      sum += (double)v * v;
      if (std::abs(v) > peak) peak = std::abs(v);
    }
    total += got;
  }
  if (total) {
    double rms = std::sqrt(sum / (total * 2));
    printf("captured %zu frames, rms=%.1f peak=%d\n", total, rms, peak);
  }
  usb.stopStreaming();
  usb.close();
  return 0;
}
