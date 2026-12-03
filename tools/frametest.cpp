#include "usb/amon_usb.h"
#include <chrono>
#include <cstdio>
#include <thread>
int main() {
  auto devices = amon::USBDevice::scan();
  if (devices.empty()) { printf("not found\n"); return 1; }
  amon::USBDevice usb;
  if (!usb.openFirst()) { printf("open failed\n"); return 1; }
  uint64_t a = usb.busFrame();
  std::this_thread::sleep_for(std::chrono::milliseconds(1000));
  uint64_t b = usb.busFrame();
  printf("frame delta over 1s = %llu\n", (unsigned long long)(b - a));
  usb.close();
  return 0;
}
