#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <IOKit/usb/USBSpec.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static io_service_t findDevice(uint16_t vendor, uint16_t product) {
  CFMutableDictionaryRef match = IOServiceMatching("IOUSBHostDevice");
  if (!match) return 0;
  io_iterator_t iterator = 0;
  if (IOServiceGetMatchingServices(kIOMainPortDefault, match, &iterator) != KERN_SUCCESS) return 0;
  io_service_t found = 0;
  io_service_t service = 0;
  while ((service = IOIteratorNext(iterator)) != 0) {
    CFTypeRef v = IORegistryEntryCreateCFProperty(service, CFSTR("idVendor"), kCFAllocatorDefault, 0);
    CFTypeRef p = IORegistryEntryCreateCFProperty(service, CFSTR("idProduct"), kCFAllocatorDefault, 0);
    int vv = 0, pv = 0;
    if (v) CFNumberGetValue((CFNumberRef)v, kCFNumberIntType, &vv);
    if (p) CFNumberGetValue((CFNumberRef)p, kCFNumberIntType, &pv);
    if (v) CFRelease(v);
    if (p) CFRelease(p);
    if (vv == vendor && (product == 0 || pv == product)) {
      found = service;
      break;
    }
    IOObjectRelease(service);
  }
  IOObjectRelease(iterator);
  return found;
}

static volatile int gCompleted = 0;
static IOReturn gResult = 0;

static void isocCallback(void *refcon, IOReturn result, void *arg0) {
  gResult = result;
  gCompleted = 1;
}

int main(int argc, char **argv) {
  int doIso = argc > 1 && atoi(argv[1]) != 0;
  int doControl = argc > 2 && atoi(argv[2]) != 0;
  io_service_t service = findDevice(0x1A4E, 0x7021);
  if (!service) {
    fprintf(stderr, "device not found\n");
    return 1;
  }
  IOCFPlugInInterface **plugIn = NULL;
  SInt32 score = 0;
  IOReturn result = IOCreatePlugInInterfaceForService(service, kIOUSBDeviceUserClientTypeID, kIOCFPlugInInterfaceID, &plugIn, &score);
  if (result != kIOReturnSuccess) return 1;
  IOUSBDeviceInterface **device = NULL;
  (*plugIn)->QueryInterface(plugIn, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID), (LPVOID *)&device);
  if (!device) return 1;

  result = (*device)->USBDeviceOpen(device);
  if (result != kIOReturnSuccess) {
    fprintf(stderr, "USBDeviceOpen failed 0x%08X\n", result);
    return 2;
  }

  IOUSBFindInterfaceRequest request;
  request.bInterfaceClass = kIOUSBFindInterfaceDontCare;
  request.bInterfaceSubClass = kIOUSBFindInterfaceDontCare;
  request.bInterfaceProtocol = kIOUSBFindInterfaceDontCare;
  request.bAlternateSetting = kIOUSBFindInterfaceDontCare;

  io_iterator_t interfaceIterator = 0;
  (*device)->CreateInterfaceIterator(device, &request, &interfaceIterator);
  io_service_t interfaceService = 0;
  while ((interfaceService = IOIteratorNext(interfaceIterator)) != 0) {
    IOCFPlugInInterface **ifacePlugIn = NULL;
    result = IOCreatePlugInInterfaceForService(interfaceService, kIOUSBInterfaceUserClientTypeID, kIOCFPlugInInterfaceID, &ifacePlugIn, &score);
    if (result != kIOReturnSuccess) {
      IOObjectRelease(interfaceService);
      continue;
    }
    IOUSBInterfaceInterface **interface = NULL;
    (*ifacePlugIn)->QueryInterface(ifacePlugIn, CFUUIDGetUUIDBytes(kIOUSBInterfaceInterfaceID), (LPVOID *)&interface);
    if (interface) {
      result = (*interface)->USBInterfaceOpen(interface);
      if (result == kIOReturnSuccess) {
        UInt8 number = 0;
        (*interface)->GetInterfaceNumber(interface, &number);
        if (number == 1) {
          CFRunLoopSourceRef source = NULL;
          (*interface)->CreateInterfaceAsyncEventSource(interface, &source);
          if (source) CFRunLoopAddSource(CFRunLoopGetCurrent(), source, kCFRunLoopDefaultMode);

          result = (*interface)->SetAlternateInterface(interface, 1);
          printf("SetAlternateInterface(1): 0x%08X\n", result);

          if (doControl) {
            UInt8 data[8] = {0};
            IOUSBDevRequest req;
            memset(&req, 0, sizeof(req));
            req.bmRequestType = 0xA2;
            req.bRequest = 0x81;
            req.wValue = 0x0100;
            req.wIndex = 0x0081;
            req.wLength = 3;
            req.pData = data;
            IOReturn cr = (*interface)->ControlRequest(interface, 0, &req);
            printf("ControlRequest GET_CUR 0x0100 ep0x81: 0x%08X wLenDone=%u data=%02X %02X %02X\n",
                   cr, req.wLenDone, data[0], data[1], data[2]);
            unsigned value = data[0] | (data[1] << 8) | (data[2] << 16);
            printf("sampling freq raw=%u (0x%06X)\n", value, value);
          }

          if (doIso) {
            UInt8 endpointCount = 0;
            (*interface)->GetNumEndpoints(interface, &endpointCount);
            UInt8 pipeRef = 0;
            for (UInt8 i = 1; i <= endpointCount; i++) {
              UInt8 direction = 0, num = 0, type = 0, interval = 0;
              UInt16 maxPacket = 0;
              (*interface)->GetPipeProperties(interface, i, &direction, &num, &type, &maxPacket, &interval);
              if (direction == 1 && num == 1) { pipeRef = i; break; }
            }
            if (pipeRef) {
              const UInt32 frames = 16;
              const UInt32 bytesPerFrame = 72;
              IOUSBIsocFrame *frameList = calloc(frames, sizeof(IOUSBIsocFrame));
              UInt8 *buffer = calloc(frames, bytesPerFrame);
              for (UInt32 i = 0; i < frames; i++) frameList[i].frReqCount = bytesPerFrame;
              UInt64 frameStart = 0;
              AbsoluteTime atTime;
              (*interface)->GetBusFrameNumber(interface, &frameStart, &atTime);
              gCompleted = 0;
              IOReturn r = (*interface)->ReadIsochPipeAsync(interface, pipeRef, buffer, frameStart + 20, frames, frameList, isocCallback, NULL);
              printf("ReadIsochPipeAsync: 0x%08X frameStart=%llu\n", r, frameStart);
              if ((int32_t)r >= 0) {
                int spins = 0;
                while (!gCompleted && spins++ < 200) {
                  CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
                }
                printf("completed=%d result=0x%08X\n", gCompleted, gResult);
                for (UInt32 i = 0; i < frames; i++) {
                  printf("frame %u status=0x%04X req=%u done=%u\n", i, frameList[i].frStatus, frameList[i].frReqCount, frameList[i].frActCount);
                }
                if (gCompleted) {
                  printf("first bytes:");
                  for (int i = 0; i < 24; i++) printf(" %02X", buffer[i]);
                  printf("\n");
                }
              }
              free(buffer);
              free(frameList);
            }
          }

          (*interface)->SetAlternateInterface(interface, 0);
          if (source) {
            CFRunLoopRemoveSource(CFRunLoopGetCurrent(), source, kCFRunLoopDefaultMode);
            CFRelease(source);
          }
        }
        (*interface)->USBInterfaceClose(interface);
      }
      (*interface)->Release(interface);
    }
    (*ifacePlugIn)->Release(ifacePlugIn);
    IOObjectRelease(interfaceService);
  }

  (*device)->USBDeviceClose(device);
  (*device)->Release(device);
  (*plugIn)->Release(plugIn);
  IOObjectRelease(service);
  return 0;
}
