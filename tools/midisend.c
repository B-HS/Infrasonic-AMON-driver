#include <CoreMIDI/CoreMIDI.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static MIDIEndpointRef findDestination(const char* needle) {
  ItemCount count = MIDIGetNumberOfDestinations();
  for (ItemCount i = 0; i < count; i++) {
    MIDIEndpointRef endpoint = MIDIGetDestination(i);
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

int main(void) {
  MIDIClientRef client = 0;
  MIDIPortRef port = 0;
  OSStatus status = MIDIClientCreate(CFSTR("amon-midisend"), NULL, NULL, &client);
  printf("client=%d\n", (int)status);
  if (status != noErr) return 1;
  status = MIDIOutputPortCreate(client, CFSTR("amon-out"), &port);
  printf("port=%d\n", (int)status);
  if (status != noErr) return 1;
  MIDIEndpointRef destination = findDestination("AMON MIDI In");
  printf("destination=%u\n", (unsigned)destination);
  if (!destination) return 1;

  Byte packetListStorage[256] = {0};
  MIDIPacketList* list = (MIDIPacketList*)packetListStorage;
  MIDIPacket* packet = MIDIPacketListInit(list);
  const Byte noteOn[] = {0x90, 60, 100};
  const Byte noteOff[] = {0x80, 60, 0};
  packet = MIDIPacketListAdd(list, sizeof(packetListStorage), packet, 0, sizeof(noteOn), noteOn);
  packet = MIDIPacketListAdd(list, sizeof(packetListStorage), packet, 0, sizeof(noteOff), noteOff);
  status = MIDISend(port, destination, list);
  printf("send=%d\n", (int)status);
  usleep(200000);
  MIDIPortDispose(port);
  MIDIClientDispose(client);
  return status == noErr ? 0 : 1;
}
