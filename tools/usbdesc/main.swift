import Foundation
import IOKit
import IOUSBHost

let targetVendor = 0x1A4E
let targetProduct = 0x7021

func intProperty(_ service: io_service_t, _ key: String) -> Int? {
  guard let value = IORegistryEntryCreateCFProperty(service, key as CFString, kCFAllocatorDefault, 0)?.takeRetainedValue() else {
    return nil
  }
  return (value as? NSNumber)?.intValue
}

func stringProperty(_ service: io_service_t, _ key: String) -> String? {
  guard let value = IORegistryEntryCreateCFProperty(service, key as CFString, kCFAllocatorDefault, 0)?.takeRetainedValue() else {
    return nil
  }
  return value as? String
}

var iterator: io_iterator_t = 0
guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostDevice"), &iterator) == KERN_SUCCESS else {
  FileHandle.standardError.write("matching failed\n".data(using: .utf8)!)
  exit(1)
}

var found = false
while case let service = IOIteratorNext(iterator), service != 0 {
  defer { IOObjectRelease(service) }
  guard intProperty(service, "idVendor") == targetVendor, intProperty(service, "idProduct") == targetProduct else {
    continue
  }
  found = true
  print("service vendor=\(String(format: "0x%04X", targetVendor)) product=\(String(format: "0x%04X", targetProduct))")
  print("product=\(stringProperty(service, "USB Product Name") ?? "?") serial=\(stringProperty(service, "kUSBSerialNumberString") ?? "?")")

  var error: NSError?
  guard let device = IOUSBHostDevice(service: service, options: [], error: &error) else {
    print("open failed: \(error?.localizedDescription ?? "unknown")")
    continue
  }
  print("opened")

  guard let config = device.configurationDescriptor else {
    print("no configuration descriptor")
    continue
  }

  let totalLength = Int(config.pointee.wTotalLength)
  print("configuration totalLength=\(totalLength)")
  let bytes = UnsafeRawBufferPointer(start: UnsafeRawPointer(config), count: totalLength)
  let data = Data(bytes)
  var offset = 0
  var interfaceNumber = -1
  var currentAlt = -1
  while offset + 2 <= data.count {
    let length = Int(data[offset])
    let type = Int(data[offset + 1])
    if length == 0 { break }
    let end = min(offset + length, data.count)
    let payload = Array(data[offset..<end])
    switch type {
    case 0x02:
      if payload.count >= 9 {
        let total = UInt16(payload[2]) | (UInt16(payload[3]) << 8)
        let value = payload[5]
        print(String(format: "CONFIG length=%d total=%d interfaces=%d value=%d attributes=%02x maxPower=%dmA", length, total, payload[4], value, payload[7], Int(payload[8]) * 2))
      }
    case 0x04:
      if payload.count >= 9 {
        interfaceNumber = Int(payload[2])
        currentAlt = Int(payload[3])
        print(String(format: "  IFACE num=%d alt=%d endpoints=%d class=%02x subclass=%02x protocol=%02x", interfaceNumber, currentAlt, payload[4], payload[5], payload[6], payload[7]))
      }
    case 0x05:
      if payload.count >= 7 {
        let address = payload[2]
        let attributes = payload[3]
        let maxPacket = UInt16(payload[4]) | (UInt16(payload[5]) << 8)
        let interval = payload[6]
        let kind = String(format: "%02x", attributes & 0x03)
        print(String(format: "    ENDPOINT addr=%02x attr=%02x type=%@ maxPacket=%d interval=%d", address, attributes, kind, maxPacket, interval))
      }
    case 0x24, 0x25:
      print("    CS_INTERFACE id=" + Array(payload.dropFirst(2)).map { String(format: "%02x", $0) }.joined(separator: " "))
    case 0x81:
      print("    CS_ENDPOINT " + payload.dropFirst(2).map { String(format: "%02x", $0) }.joined(separator: " "))
    default:
      print(String(format: "  descriptor type=%02x length=%d", type, length))
    }
    offset = end
  }
}

if !found {
  print("device not found")
}
