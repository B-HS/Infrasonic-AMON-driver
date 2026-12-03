#include "usb/amon_usb.h"
#include "control/amon_control.h"

#include <cstdio>
#include <cstring>

int main() {
  auto devices = amon::USBDevice::scan();
  if (devices.empty()) { printf("not found\n"); return 1; }
  amon::USBDevice usb;
  if (!usb.openFirst()) { printf("open failed: %s\n", usb.lastError().c_str()); return 1; }
  uint32_t rate = 0;
  if (!usb.getSampleRate(rate)) { printf("get rate failed: %s\n", usb.lastError().c_str()); return 1; }
  printf("rate=%u\n", rate);
  if (!usb.setAlternate(1)) { printf("alt 1 failed: %s\n", usb.lastError().c_str()); return 1; }
  printf("alt 1 ok %s\n", usb.pipeInfo().c_str());

  uint8_t buffer[64] = {0};
  size_t length = sizeof(buffer);
  bool got = usb.readInterrupt(buffer, length, 300);
  printf("interrupt read: %d len=%zu\n", got, length);
  if (got) {
    for (size_t i = 0; i < length && i < 32; i++) printf(" %02X", buffer[i]);
    printf("\n");
  }

  printf("init codec: %d err=%s\n", amon::initializeCodec(usb, 2000), usb.lastError().c_str());
  printf("monitor off: %d err=%s\n", amon::setMonitor(usb, false, 2000), usb.lastError().c_str());
  printf("input line: %d err=%s\n", amon::setInputSource(usb, amon::InputSource::Line, 2000), usb.lastError().c_str());

  uint32_t after = 0;
  bool ok = usb.getSampleRate(after);
  printf("get rate after: %d rate=%u err=%s\n", ok, after, usb.lastError().c_str());
  usb.setAlternate(0);
  usb.close();
  return 0;
}
