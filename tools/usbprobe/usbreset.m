#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOUSBHost/IOUSBHost.h>

static id prop(io_service_t s, NSString *k) {
  CFTypeRef v = IORegistryEntryCreateCFProperty(s, (__bridge CFStringRef)k, kCFAllocatorDefault, 0);
  return v ? (__bridge_transfer id)v : nil;
}

int main(void) {
  @autoreleasepool {
    io_iterator_t it = 0;
    IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostDevice"), &it);
    io_service_t s = 0;
    while ((s = IOIteratorNext(it)) != 0) {
      NSNumber *v = prop(s, @"idVendor");
      NSNumber *p = prop(s, @"idProduct");
      if (v.intValue == 0x1A4E && p.intValue == 0x7021) {
        NSError *err = nil;
        IOUSBHostDevice *dev = [[IOUSBHostDevice alloc] initWithIOService:s options:0 queue:nil error:&err interestHandler:nil];
        if (!dev) {
          printf("open failed: %s\n", err.localizedDescription.UTF8String);
          return 1;
        }
        BOOL ok = [dev resetWithError:&err];
        printf("reset: %d %s\n", ok, err ? err.localizedDescription.UTF8String : "");
        [dev destroy];
        IOObjectRelease(s);
        break;
      }
      IOObjectRelease(s);
    }
  }
  return 0;
}
