#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <IOKit/usb/USBSpec.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static io_service_t findDevice(void) {
  CFMutableDictionaryRef match = IOServiceMatching("IOUSBHostDevice");
  io_iterator_t iterator = 0;
  if (!match || IOServiceGetMatchingServices(kIOMainPortDefault, match, &iterator) != KERN_SUCCESS) return 0;
  io_service_t found = 0, service = 0;
  while ((service = IOIteratorNext(iterator)) != 0) {
    CFTypeRef v = IORegistryEntryCreateCFProperty(service, CFSTR("idVendor"), kCFAllocatorDefault, 0);
    CFTypeRef p = IORegistryEntryCreateCFProperty(service, CFSTR("idProduct"), kCFAllocatorDefault, 0);
    int vv = 0, pv = 0;
    if (v) CFNumberGetValue((CFNumberRef)v, kCFNumberIntType, &vv);
    if (p) CFNumberGetValue((CFNumberRef)p, kCFNumberIntType, &pv);
    if (v) CFRelease(v);
    if (p) CFRelease(p);
    if (vv == 0x1A4E && pv == 0x7021) { found = service; break; }
    IOObjectRelease(service);
  }
  IOObjectRelease(iterator);
  return found;
}

static volatile int gReadDone = 0, gWriteDone = 0;
static IOReturn gReadResult = 0, gWriteResult = 0;
static void readCallback(void *refcon, IOReturn result, void *arg0) { gReadResult = result; gReadDone = 1; }
static void writeCallback(void *refcon, IOReturn result, void *arg0) { gWriteResult = result; gWriteDone = 1; }

int main(int argc, char **argv) {
  unsigned rate = argc > 1 ? (unsigned)strtoul(argv[1], NULL, 0) : 48000;
  unsigned bytesPerFrame = argc > 2 ? (unsigned)strtoul(argv[2], NULL, 0) : 72;
  io_service_t service = findDevice();
  if (!service) { fprintf(stderr, "not found\n"); return 1; }
  IOCFPlugInInterface **plugIn = NULL;
  SInt32 score = 0;
  IOReturn result = IOCreatePlugInInterfaceForService(service, kIOUSBDeviceUserClientTypeID, kIOCFPlugInInterfaceID, &plugIn, &score);
  if (result) return 1;
  IOUSBDeviceInterface **device = NULL;
  (*plugIn)->QueryInterface(plugIn, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID), (LPVOID *)&device);
  if (!device) return 1;
  result = (*device)->USBDeviceOpen(device);
  if (result) { fprintf(stderr, "open failed 0x%08X\n", result); return 2; }

  IOUSBFindInterfaceRequest request = {0, 0, 0, 0};
  request.bInterfaceClass = kIOUSBFindInterfaceDontCare;
  request.bInterfaceSubClass = kIOUSBFindInterfaceDontCare;
  request.bInterfaceProtocol = kIOUSBFindInterfaceDontCare;
  request.bAlternateSetting = kIOUSBFindInterfaceDontCare;
  io_iterator_t iterator = 0;
  (*device)->CreateInterfaceIterator(device, &request, &iterator);
  io_service_t interfaceService = 0;
  while ((interfaceService = IOIteratorNext(iterator)) != 0) {
    IOCFPlugInInterface **ifacePlugIn = NULL;
    IOCreatePlugInInterfaceForService(interfaceService, kIOUSBInterfaceUserClientTypeID, kIOCFPlugInInterfaceID, &ifacePlugIn, &score);
    IOUSBInterfaceInterface **intf = NULL;
    if (ifacePlugIn) (*ifacePlugIn)->QueryInterface(ifacePlugIn, CFUUIDGetUUIDBytes(kIOUSBInterfaceInterfaceID), (LPVOID *)&intf);
    if (intf && (*intf)->USBInterfaceOpen(intf) == kIOReturnSuccess) {
      UInt8 number = 0;
      (*intf)->GetInterfaceNumber(intf, &number);
      if (number != 1) {
        (*intf)->USBInterfaceClose(intf);
        (*intf)->Release(intf);
        (*ifacePlugIn)->Release(ifacePlugIn);
        IOObjectRelease(interfaceService);
        continue;
      }
      CFRunLoopSourceRef source = NULL;
      (*intf)->CreateInterfaceAsyncEventSource(intf, &source);
      if (source) CFRunLoopAddSource(CFRunLoopGetCurrent(), source, kCFRunLoopDefaultMode);

      IOUSBDevRequest req;
      UInt8 data[8] = {0};
      memset(&req, 0, sizeof(req));
      req.bmRequestType = 0xA2; req.bRequest = 0x81; req.wValue = 0x0100; req.wIndex = 0x0081; req.wLength = 3; req.pData = data;
      IOReturn cr = (*intf)->ControlRequest(intf, 0, &req);
      unsigned before = data[0] | (data[1] << 8) | (data[2] << 16);
      printf("GET_CUR before: 0x%08X rate=%u\n", cr, before);

      UInt8 payload[3] = { rate & 0xFF, (rate >> 8) & 0xFF, (rate >> 16) & 0xFF };
      memset(&req, 0, sizeof(req));
      req.bmRequestType = 0x22; req.bRequest = 0x01; req.wValue = 0x0100; req.wIndex = 0x0081; req.wLength = 3; req.pData = payload;
      cr = (*intf)->ControlRequest(intf, 0, &req);
      printf("SET_CUR %u: 0x%08X\n", rate, cr);

      memset(data, 0, sizeof(data));
      memset(&req, 0, sizeof(req));
      req.bmRequestType = 0xA2; req.bRequest = 0x81; req.wValue = 0x0100; req.wIndex = 0x0081; req.wLength = 3; req.pData = data;
      cr = (*intf)->ControlRequest(intf, 0, &req);
      unsigned after = data[0] | (data[1] << 8) | (data[2] << 16);
      printf("GET_CUR after: 0x%08X rate=%u\n", cr, after);

      cr = (*intf)->SetAlternateInterface(intf, 1);
      printf("alt 1: 0x%08X\n", cr);

      UInt8 endpoints = 0;
      (*intf)->GetNumEndpoints(intf, &endpoints);
      UInt8 inRef = 0, outRef = 0;
      for (UInt8 i = 1; i <= endpoints; i++) {
        UInt8 dir = 0, num = 0, type = 0, interval = 0;
        UInt16 maxPacket = 0;
        (*intf)->GetPipeProperties(intf, i, &dir, &num, &type, &maxPacket, &interval);
        if (type == 1) {
          if (dir == 1) inRef = i;
          if (dir == 0) outRef = i;
        }
        printf("pipe %u dir=%u num=%u type=%u maxPacket=%u\n", i, dir, num, type, maxPacket);
      }

      const UInt32 frames = 32;
      IOUSBIsocFrame *readFrames = calloc(frames, sizeof(IOUSBIsocFrame));
      IOUSBIsocFrame *writeFrames = calloc(frames, sizeof(IOUSBIsocFrame));
      UInt8 *readBuffer = calloc(frames, bytesPerFrame);
      UInt8 *writeBuffer = calloc(frames, bytesPerFrame);
      UInt64 frameStart = 0;
      AbsoluteTime atTime;
      (*intf)->GetBusFrameNumber(intf, &frameStart, &atTime);
      UInt64 start = frameStart + 100;
      if (outRef) {
        for (UInt32 i = 0; i < frames; i++) writeFrames[i].frReqCount = bytesPerFrame;
        gWriteDone = 0;
        IOReturn wr = (*intf)->WriteIsochPipeAsync(intf, outRef, writeBuffer, start, frames, writeFrames, writeCallback, NULL);
        printf("WriteIsoch: 0x%08X\n", wr);
      }
      if (inRef) {
        for (UInt32 i = 0; i < frames; i++) readFrames[i].frReqCount = bytesPerFrame;
        gReadDone = 0;
        IOReturn rr = (*intf)->ReadIsochPipeAsync(intf, inRef, readBuffer, start, frames, readFrames, readCallback, NULL);
        printf("ReadIsoch: 0x%08X\n", rr);
      }
      int spins = 0;
      while ((!gReadDone || !gWriteDone) && spins++ < 500) {
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
      }
      printf("readDone=%d 0x%08X writeDone=%d 0x%08X\n", gReadDone, gReadResult, gWriteDone, gWriteResult);
      unsigned inDone = 0, outDone = 0;
      for (UInt32 i = 0; i < frames; i++) {
        inDone += readFrames[i].frActCount;
        outDone += writeFrames[i].frActCount;
        printf("frame %u read status=0x%04X act=%u write status=0x%04X act=%u\n", i, readFrames[i].frStatus, readFrames[i].frActCount, writeFrames[i].frStatus, writeFrames[i].frActCount);
      }
      printf("total read bytes=%u write bytes=%u\n", inDone, outDone);
      printf("read data:");
      for (int i = 0; i < 32; i++) printf(" %02X", readBuffer[i]);
      printf("\n");

      free(readFrames); free(writeFrames); free(readBuffer); free(writeBuffer);
      (*intf)->SetAlternateInterface(intf, 0);
      if (source) { CFRunLoopRemoveSource(CFRunLoopGetCurrent(), source, kCFRunLoopDefaultMode); CFRelease(source); }
      (*intf)->USBInterfaceClose(intf);
      (*intf)->Release(intf);
    }
    if (ifacePlugIn) (*ifacePlugIn)->Release(ifacePlugIn);
    IOObjectRelease(interfaceService);
  }
  (*device)->USBDeviceClose(device);
  (*device)->Release(device);
  (*plugIn)->Release(plugIn);
  IOObjectRelease(service);
  return 0;
}
