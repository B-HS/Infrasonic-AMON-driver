#include "usb/amon_usb.h"
#include "control/amon_control.h"

#include <chrono>
#include <cstdio>
#include <map>
#include <thread>

int main() {
  auto devices = amon::USBDevice::scan();
  if (devices.empty()) { printf("not found\n"); return 1; }
  amon::USBDevice usb;
  if (!usb.openFirst()) { printf("open failed: %s\n", usb.lastError().c_str()); return 1; }
  uint32_t rate = 0;
  usb.getSampleRate(rate);
  printf("rate=%u\n", rate);
  if (!usb.startStreaming(rate, 32, 4)) { printf("start failed: %s\n", usb.lastError().c_str()); return 1; }
  std::map<int, int> histogram;
  usb.setFrameListener([&](const IOUSBIsocFrame* frames, size_t count) {
    for (size_t i = 0; i < count; i++) histogram[frames[i].frActCount]++;
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  printf("baseline act histogram:\n");
  for (auto& e : histogram) printf("  %d -> %d\n", e.first, e.second);
  histogram.clear();

  printf("set mic: %d err=%s\n", amon::setInputSource(usb, amon::InputSource::Mic, 1000), usb.lastError().c_str());
  printf("unmute input: %d err=%s\n", amon::setInputMute(usb, false, 1000), usb.lastError().c_str());
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  printf("after mic act histogram:\n");
  for (auto& e : histogram) printf("  %d -> %d\n", e.first, e.second);
  histogram.clear();

  printf("set line: %d err=%s\n", amon::setInputSource(usb, amon::InputSource::Line, 1000), usb.lastError().c_str());
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  printf("after line act histogram:\n");
  for (auto& e : histogram) printf("  %d -> %d\n", e.first, e.second);

  usb.stopStreaming();
  usb.getSampleRate(rate);
  printf("rate after=%u\n", rate);
  usb.close();
  return 0;
}
