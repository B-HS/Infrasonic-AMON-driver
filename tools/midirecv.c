#include <CoreMIDI/CoreMIDI.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static MIDIEndpointRef findSource(const char* needle) {
  ItemCount count = MIDIGetNumberOfSources();
  for (ItemCount i = 0; i < count; i++) {
    MIDIEndpointRef endpoint = MIDIGetSource(i);
    CFStringRef name = NULL;
    if (MIDIObjectGetStringProperty(endpoint, kMIDIPropertyName, &name) != noErr || !name) {
      continue;
    }
    char buffer[256] = {0};
    CFStringGetCString(name, buffer, sizeof(buffer), kCFStringEncodingUTF8);
    CFRelease(name);
    if (strstr(buffer, needle)) return endpoint;
  }
  return 0;
}

static void readProc(const MIDIPacketList* list, void* refCon, void* connRefCon) {
  (void)refCon;
  (void)connRefCon;
  const MIDIPacket* packet = &list->packet[0];
  for (UInt32 i = 0; i < list->numPackets; i++) {
    printf("packet %u:", (unsigned)packet->length);
    for (UInt16 j = 0; j < packet->length; j++) printf(" %02X", packet->data[j]);
    printf("\n");
    fflush(stdout);
    packet = MIDIPacketNext(packet);
  }
}

int main(void) {
  MIDIClientRef client = 0;
  MIDIPortRef port = 0;
  OSStatus status = MIDIClientCreate(CFSTR("amon-midirecv"), NULL, NULL, &client);
  printf("client=%d\n", (int)status);
  if (status != noErr) return 1;
  status = MIDIInputPortCreate(client, CFSTR("amon-in"), readProc, NULL, &port);
  printf("port=%d\n", (int)status);
  if (status != noErr) return 1;
  MIDIEndpointRef source = findSource("AMON MIDI Out");
  printf("source=%u\n", (unsigned)source);
  if (!source) return 1;
  status = MIDIPortConnectSource(port, source, NULL);
  printf("connect=%d\n", (int)status);
  if (status != noErr) return 1;
  CFRunLoopRunInMode(kCFRunLoopDefaultMode, 3.0, false);
  MIDIPortDispose(port);
  MIDIClientDispose(client);
  return 0;
}
