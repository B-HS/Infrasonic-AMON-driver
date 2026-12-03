#include "usb/amon_usb.h"
#include "control/amon_control.h"

#include <chrono>
#include <cstdio>
#include <thread>

int main(int argc, char** argv) {
  uint32_t rate = argc > 1 ? (uint32_t)strtoul(argv[1], nullptr, 0) : 48000;
  auto devices = amon::USBDevice::scan();
  if (devices.empty()) { printf("not found\n"); return 1; }
  amon::USBDevice usb;
  if (!usb.openFirst()) { printf("open failed: %s\n", usb.lastError().c_str()); return 1; }
  uint32_t before = 0;
  usb.getSampleRate(before);
  printf("rate before=%u\n", before);
  if (before != rate) {
    printf("set rate %u: %d\n", rate, usb.setSampleRate(rate));
    usb.getSampleRate(before);
    printf("rate now=%u\n", before);
  }
  if (!usb.startStreaming(rate, 32, 4)) { printf("start failed: %s\n", usb.lastError().c_str()); return 1; }
  printf("streaming, pipes: %s\n", usb.pipeInfo().c_str());
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  printf("input frames=%zu\n", usb.inputRing().availableFrames());

  bool ok = amon::initializeCodec(usb, 1000);
  printf("init codec while streaming: %d err=%s\n", ok, usb.lastError().c_str());
  ok = amon::setMonitor(usb, false, 1000);
  printf("monitor off while streaming: %d err=%s\n", ok, usb.lastError().c_str());

  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  printf("input frames after=%zu\n", usb.inputRing().availableFrames());
  usb.stopStreaming();
  uint32_t after = 0;
  printf("get rate after stop: %d rate=%u err=%s\n", usb.getSampleRate(after), after, usb.lastError().c_str());
  usb.close();
  return 0;
}
