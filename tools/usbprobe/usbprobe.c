#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <IOKit/usb/USBSpec.h>

#include <stdio.h>
#include <stdlib.h>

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
    int vv = 0;
    int pv = 0;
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

static void printReturn(const char *what, IOReturn result) {
  printf("%s: 0x%08X %s\n", what, result, result == kIOReturnSuccess ? "ok" : "");
}

int main(int argc, char **argv) {
  int doIso = argc > 1 && atoi(argv[1]) != 0;
  io_service_t service = findDevice(0x1A4E, 0x7021);
  if (!service) {
    fprintf(stderr, "device not found\n");
    return 1;
  }
  IOCFPlugInInterface **plugIn = NULL;
  SInt32 score = 0;
  IOReturn result = IOCreatePlugInInterfaceForService(service, kIOUSBDeviceUserClientTypeID, kIOCFPlugInInterfaceID, &plugIn, &score);
  printReturn("plugin", result);
  if (result != kIOReturnSuccess) return 1;
  IOUSBDeviceInterface **device = NULL;
  HRESULT hr = (*plugIn)->QueryInterface(plugIn, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID), (LPVOID *)&device);
  printf("QueryInterface device: 0x%08X\n", (unsigned)hr);
  if (!device) return 1;

  result = (*device)->USBDeviceOpen(device);
  printReturn("USBDeviceOpen", result);
  if (result != kIOReturnSuccess) {
    printf("try running with sudo\n");
    return 2;
  }

  UInt8 configValue = 0;
  result = (*device)->GetConfiguration(device, &configValue);
  printReturn("GetConfiguration", result);
  printf("current configuration=%u\n", configValue);

  IOUSBFindInterfaceRequest request;
  request.bInterfaceClass = kIOUSBFindInterfaceDontCare;
  request.bInterfaceSubClass = kIOUSBFindInterfaceDontCare;
  request.bInterfaceProtocol = kIOUSBFindInterfaceDontCare;
  request.bAlternateSetting = kIOUSBFindInterfaceDontCare;

  io_iterator_t interfaceIterator = 0;
  result = (*device)->CreateInterfaceIterator(device, &request, &interfaceIterator);
  printReturn("CreateInterfaceIterator", result);

  io_service_t interfaceService = 0;
  while ((interfaceService = IOIteratorNext(interfaceIterator)) != 0) {
    IOCFPlugInInterface **ifacePlugIn = NULL;
    result = IOCreatePlugInInterfaceForService(interfaceService, kIOUSBInterfaceUserClientTypeID, kIOCFPlugInInterfaceID, &ifacePlugIn, &score);
    printReturn("interface plugin", result);
    if (result == kIOReturnSuccess) {
      IOUSBInterfaceInterface **interface = NULL;
      hr = (*ifacePlugIn)->QueryInterface(ifacePlugIn, CFUUIDGetUUIDBytes(kIOUSBInterfaceInterfaceID), (LPVOID *)&interface);
      printf("QueryInterface interface: 0x%08X\n", (unsigned)hr);
      if (interface) {
        result = (*interface)->USBInterfaceOpen(interface);
        printReturn("USBInterfaceOpen", result);
        if (result == kIOReturnSuccess) {
          UInt8 number = 0;
          (*interface)->GetInterfaceNumber(interface, &number);
          UInt8 alt = 0;
          (*interface)->GetAlternateSetting(interface, &alt);
          printf("interface number=%u alt=%u\n", number, alt);
          if (number != 1) {
            (*interface)->USBInterfaceClose(interface);
            (*interface)->Release(interface);
            (*ifacePlugIn)->Release(ifacePlugIn);
            IOObjectRelease(interfaceService);
            continue;
          }

          result = (*interface)->SetAlternateInterface(interface, 1);
          printReturn("SetAlternateInterface(1)", result);
          if (result == kIOReturnSuccess) {
            (*interface)->GetAlternateSetting(interface, &alt);
            UInt8 endpointCount = 0;
            (*interface)->GetNumEndpoints(interface, &endpointCount);
            printf("alt=%u endpoints=%u\n", alt, endpointCount);
            for (UInt8 pipeRef = 1; pipeRef <= endpointCount; pipeRef++) {
              UInt8 direction = 0, number2 = 0, transferType = 0, interval = 0;
              UInt16 maxPacketSize = 0;
              IOReturn pipeResult = (*interface)->GetPipeProperties(interface, pipeRef, &direction, &number2, &transferType, &maxPacketSize, &interval);
              printf("pipe %u: result=0x%08X dir=%u number=%u type=%u maxPacket=%u interval=%u\n",
                     pipeRef, pipeResult, direction, number2, transferType, maxPacketSize, interval);
            }

            if (doIso && endpointCount > 0) {
              UInt8 pipeRef = 0;
              for (UInt8 i = 1; i <= endpointCount; i++) {
                UInt8 direction = 0, number2 = 0, transferType = 0, interval = 0;
                UInt16 maxPacketSize = 0;
                (*interface)->GetPipeProperties(interface, i, &direction, &number2, &transferType, &maxPacketSize, &interval);
                if (direction == 1 && number2 == 1) { pipeRef = i; break; }
              }
              if (pipeRef) {
                const UInt32 frames = 8;
                IOUSBIsocFrame *frameList = calloc(frames, sizeof(IOUSBIsocFrame));
                UInt8 *buffer = calloc(frames, 78);
                for (UInt32 i = 0; i < frames; i++) frameList[i].frReqCount = 0;
                UInt64 frameStart = 0;
                AbsoluteTime time;
                (*interface)->GetBusFrameNumber(interface, &frameStart, &time);
                result = (*interface)->ReadIsochPipeAsync(interface, pipeRef, buffer, frameStart + 10, frames, frameList, NULL, NULL);
                printf("ReadIsochPipeAsync pipe=%u: 0x%08X\n", pipeRef, result);
                free(buffer);
                free(frameList);
              } else {
                printf("endpoint 0x81 pipe not found\n");
              }
            }

            (*interface)->SetAlternateInterface(interface, 0);
          }
          (*interface)->USBInterfaceClose(interface);
        }
        (*interface)->Release(interface);
      }
      (*ifacePlugIn)->Release(ifacePlugIn);
    }
    IOObjectRelease(interfaceService);
  }

  (*device)->USBDeviceClose(device);
  (*device)->Release(device);
  (*plugIn)->Release(plugIn);
  IOObjectRelease(service);
  return 0;
}
