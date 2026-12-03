#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOUSBHost/IOUSBHost.h>

static id property(io_service_t service, NSString *key) {
  CFTypeRef value = IORegistryEntryCreateCFProperty(service, (__bridge CFStringRef)key, kCFAllocatorDefault, 0);
  return value ? (__bridge_transfer id)value : nil;
}

int main(int argc, char *argv[]) {
  @autoreleasepool {
    const int targetVendor = 0x1A4E;
    const int targetProduct = 0x7021;
    io_iterator_t iterator = 0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostDevice"), &iterator) != KERN_SUCCESS) {
      fprintf(stderr, "matching failed\n");
      return 1;
    }
    bool found = false;
    io_service_t service = 0;
    while ((service = IOIteratorNext(iterator)) != 0) {
      NSNumber *vendor = property(service, @"idVendor");
      NSNumber *product = property(service, @"idProduct");
      if (vendor.intValue != targetVendor || product.intValue != targetProduct) {
        IOObjectRelease(service);
        continue;
      }
      found = true;
      printf("device idVendor=0x%04X idProduct=0x%04X\n", vendor.intValue, product.intValue);
      printf("name=%s serial=%s\n",
             [(NSString *)property(service, @"USB Product Name") UTF8String],
             [(NSString *)property(service, @"kUSBSerialNumberString") UTF8String]);

      NSError *error = nil;
      IOUSBHostDevice *device = [[IOUSBHostDevice alloc] initWithIOService:service options:0 queue:nil error:&error interestHandler:nil];
      if (!device) {
        printf("open failed: %s\n", error.localizedDescription.UTF8String);
        IOObjectRelease(service);
        continue;
      }
      printf("opened\n");

      const IOUSBConfigurationDescriptor *config = device.configurationDescriptor;
      if (!config) {
        printf("no configuration descriptor\n");
        [device destroy];
        IOObjectRelease(service);
        continue;
      }
      uint16_t totalLength = config->wTotalLength;
      const uint8_t *bytes = (const uint8_t *)config;
      printf("configuration totalLength=%u\n", totalLength);
      uint32_t offset = 0;
      while (offset + 2 <= totalLength) {
        uint8_t length = bytes[offset];
        uint8_t type = bytes[offset + 1];
        if (length == 0 || offset + length > totalLength) break;
        const uint8_t *p = bytes + offset;
        if (type == 0x02 && length >= 9) {
          printf("CONFIG total=%u interfaces=%u value=%u attributes=0x%02X maxPower=%umA\n",
                 (unsigned)(p[2] | (p[3] << 8)), p[4], p[5], p[7], p[8] * 2);
        } else if (type == 0x04 && length >= 9) {
          printf("  IFACE num=%u alt=%u endpoints=%u class=0x%02X subclass=0x%02X protocol=0x%02X\n",
                 p[2], p[3], p[4], p[5], p[6], p[7]);
        } else if (type == 0x05 && length >= 7) {
          unsigned maxPacket = p[4] | (p[5] << 8);
          printf("    ENDPOINT addr=0x%02X attr=0x%02X maxPacket=%u interval=%u\n", p[2], p[3], maxPacket, p[6]);
        } else if (type == 0x24 || type == 0x25) {
          printf("    CS_INTERFACE");
          for (int i = 2; i < length; i++) printf(" %02X", p[i]);
          printf("\n");
        } else if (type == 0x81) {
          printf("    CS_ENDPOINT");
          for (int i = 2; i < length; i++) printf(" %02X", p[i]);
          printf("\n");
        } else {
          printf("  descriptor type=0x%02X length=%u\n", type, length);
        }
        offset += length;
      }

      [device destroy];
      IOObjectRelease(service);
      break;
    }
    if (!found) printf("device not found\n");
  }
  return 0;
}
