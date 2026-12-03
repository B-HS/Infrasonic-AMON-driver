#include "usb/amon_usb.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>
#include <map>

int main(int argc, char** argv) {
  uint32_t rate = argc > 1 ? (uint32_t)strtoul(argv[1], nullptr, 0) : 48000;
  size_t requestBytes = argc > 2 ? (size_t)strtoul(argv[2], nullptr, 0) : 0;
  auto devices = amon::USBDevice::scan();
  if (devices.empty()) { printf("not found\n"); return 1; }
  amon::USBDevice usb;
  if (!usb.openFirst()) { printf("open failed\n"); return 1; }
  uint32_t before = 0;
  usb.getSampleRate(before);
  if (before != rate) usb.setSampleRate(rate);
  if (requestBytes) usb.setIsoRequestBytes(requestBytes);
  if (!usb.startStreaming(rate, 32, 4)) { printf("start failed: %s\n", usb.lastError().c_str()); return 1; }
  std::map<int, int> histogram;
  uint64_t lastFrame = 0;
  auto lastTime = std::chrono::steady_clock::now();
  usb.setFrameListener([&](const IOUSBIsocFrame* frames, size_t count) {
    uint64_t nowFrame = usb.busFrame();
    auto nowTime = std::chrono::steady_clock::now();
    lastFrame = nowFrame;
    lastTime = nowTime;
    for (size_t i = 0; i < count; i++) histogram[frames[i].frActCount]++;
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(700));
  std::vector<int32_t> buffer(512 * 2);
  while (usb.inputRing().read(buffer.data(), 512)) {
  }
  for (int i = 0; i < 10; i++) {
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    printf("t=%dms ring=%zu reads=%llu bytes=%llu errors=%llu writes=%llu\n", (i + 1) * 300,
           usb.inputRing().availableFrames(), (unsigned long long)usb.readCompletionCount(),
           (unsigned long long)usb.readByteCount(), (unsigned long long)usb.readErrorCount(),
           (unsigned long long)usb.writeCompletionCount());
    printf("   submitFail read=%llu write=%llu lastWrite=0x%08X\n",
           (unsigned long long)usb.readSubmitFailures(),
           (unsigned long long)usb.writeSubmitFailures(), usb.lastWriteStatus());
    while (usb.inputRing().read(buffer.data(), 512)) {
    }
  }
  size_t total = 0;
  double sum = 0;
  int peak = 0, minv = 0, maxv = 0;
  while (true) {
    size_t got = usb.inputRing().read(buffer.data(), 512);
    if (!got) break;
    for (size_t i = 0; i < got * 2; i++) {
      int v = buffer[i];
      if (v < minv) minv = v;
      if (v > maxv) maxv = v;
      if (std::abs(v) > peak) peak = std::abs(v);
      double f = v / 8388608.0;
      sum += f * f;
    }
    total += got;
  }
  for (auto& entry : histogram) printf("actCount %d -> %d frames\n", entry.first, entry.second);
  printf("rate=%u frames=%zu rms=%.6f peak=%d min=%d max=%d (%.2f dBFS peak)\n", rate, total,
         total ? std::sqrt(sum / (total * 2)) : 0.0, peak, minv, maxv,
         peak ? 20.0 * std::log10(peak / 8388608.0) : -999.0);
  usb.stopStreaming();
  usb.close();
  return 0;
}
