#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <IOKit/usb/USBSpec.h>
#include <mach/mach_time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static io_service_t findDevice(void) {
  io_iterator_t it = 0;
  IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostDevice"), &it);
  io_service_t s = 0, found = 0;
  while ((s = IOIteratorNext(it))) {
    int v = 0, p = 0;
    CFTypeRef vv = IORegistryEntryCreateCFProperty(s, CFSTR("idVendor"), kCFAllocatorDefault, 0);
    CFTypeRef pp = IORegistryEntryCreateCFProperty(s, CFSTR("idProduct"), kCFAllocatorDefault, 0);
    if (vv) CFNumberGetValue((CFNumberRef)vv, kCFNumberIntType, &v);
    if (pp) CFNumberGetValue((CFNumberRef)pp, kCFNumberIntType, &p);
    if (vv) CFRelease(vv);
    if (pp) CFRelease(pp);
    if (v == 0x1A4E && p == 0x7021) { found = s; break; }
    IOObjectRelease(s);
  }
  IOObjectRelease(it);
  return found;
}

static uint64_t gStart = 0, gEnd = 0;
static volatile int gDone = 0;
static uint64_t gFrameStart = 0;
static uint64_t gFrameEnd = 0;

static void callback(void* refcon, IOReturn result, void* arg0) {
  gEnd = mach_absolute_time();
  gDone = 1;
}

int main(int argc, char** argv) {
  int frames = argc > 1 ? atoi(argv[1]) : 8;
  int request = argc > 2 ? atoi(argv[2]) : 36;
  io_service_t service = findDevice();
  if (!service) { printf("not found\n"); return 1; }
  IOCFPlugInInterface** plugin = NULL;
  SInt32 score = 0;
  IOReturn r = IOCreatePlugInInterfaceForService(service, kIOUSBDeviceUserClientTypeID, kIOCFPlugInInterfaceID, &plugin, &score);
  IOUSBDeviceInterface** device = NULL;
  (*plugin)->QueryInterface(plugin, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID), (LPVOID*)&device);
  r = (*device)->USBDeviceOpen(device);
  printf("device open %d\n", r);
  IOUSBFindInterfaceRequest req = {0, 0, 0, 0};
  req.bInterfaceClass = kIOUSBFindInterfaceDontCare;
  req.bInterfaceSubClass = kIOUSBFindInterfaceDontCare;
  req.bInterfaceProtocol = kIOUSBFindInterfaceDontCare;
  req.bAlternateSetting = kIOUSBFindInterfaceDontCare;
  io_iterator_t it = 0;
  (*device)->CreateInterfaceIterator(device, &req, &it);
  io_service_t is = 0;
  IOUSBInterfaceInterface** intf = NULL;
  while ((is = IOIteratorNext(it))) {
    IOCFPlugInInterface** ip = NULL;
    IOCreatePlugInInterfaceForService(is, kIOUSBInterfaceUserClientTypeID, kIOCFPlugInInterfaceID, &ip, &score);
    IOUSBInterfaceInterface** cand = NULL;
    (*ip)->QueryInterface(ip, CFUUIDGetUUIDBytes(kIOUSBInterfaceInterfaceID), (LPVOID*)&cand);
    UInt8 num = 0;
    (*cand)->GetInterfaceNumber(cand, &num);
    if (num == 1) { intf = cand; break; }
    (*cand)->Release(cand);
    IOObjectRelease(is);
  }
  if (!intf) { printf("no interface\n"); return 1; }
  r = (*intf)->USBInterfaceOpen(intf);
  printf("interface open %d\n", r);
  CFRunLoopSourceRef source = NULL;
  (*intf)->CreateInterfaceAsyncEventSource(intf, &source);
  CFRunLoopAddSource(CFRunLoopGetCurrent(), source, kCFRunLoopDefaultMode);
  r = (*intf)->SetAlternateInterface(intf, 1);
  printf("alt %d\n", r);
  UInt8 count = 0;
  (*intf)->GetNumEndpoints(intf, &count);
  UInt8 inRef = 0;
  for (UInt8 i = 1; i <= count; i++) {
    UInt8 dir = 0, num = 0, type = 0, interval = 0;
    UInt16 maxp = 0;
    (*intf)->GetPipeProperties(intf, i, &dir, &num, &type, &maxp, &interval);
    if (dir == 1 && num == 1) inRef = i;
  }
  printf("inRef=%u frames=%d request=%d\n", inRef, frames, request);

  IOUSBIsocFrame* fl = calloc(frames, sizeof(IOUSBIsocFrame));
  uint8_t* buffer = calloc(frames, request);
  for (int i = 0; i < frames; i++) fl[i].frReqCount = request;
  AbsoluteTime t;
  (*intf)->GetBusFrameNumber(intf, &gFrameStart, &t);
  gStart = mach_absolute_time();
  r = (*intf)->ReadIsochPipeAsync(intf, inRef, buffer, gFrameStart + 20, frames, fl, callback, NULL);
  printf("submit %d\n", r);
  int spins = 0;
  while (!gDone && spins++ < 500) CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
  (*intf)->GetBusFrameNumber(intf, &gFrameEnd, &t);
  mach_timebase_info_data_t tb;
  mach_timebase_info(&tb);
  double ms = (double)(gEnd - gStart) * tb.numer / tb.denom / 1e6;
  printf("done=%d host=%.2fms busDelta=%llu\n", gDone, ms, (unsigned long long)(gFrameEnd - gFrameStart));
  unsigned long long total = 0;
  int zeros = 0, full = 0, other = 0;
  for (int i = 0; i < frames; i++) {
    total += fl[i].frActCount;
    if (fl[i].frActCount == 0) zeros++;
    else if (fl[i].frActCount == request) full++;
    else other++;
  }
  printf("summary total=%llu zeros=%d full=%d other=%d\n", total, zeros, full, other);
  printf("first:");
  for (int i = 0; i < 48 && i < frames * request; i++) printf(" %02X", buffer[i]);
  printf("\n");
  (*intf)->SetAlternateInterface(intf, 0);
  (*intf)->USBInterfaceClose(intf);
  (*intf)->Release(intf);
  (*device)->USBDeviceClose(device);
  (*device)->Release(device);
  (*plugin)->Release(plugin);
  IOObjectRelease(service);
  return 0;
}
