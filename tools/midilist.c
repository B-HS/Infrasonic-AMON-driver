#include <CoreMIDI/CoreMIDI.h>
#include <stdio.h>

static void printName(MIDIObjectRef object, const char* kind) {
  CFStringRef name = NULL;
  OSStatus status = MIDIObjectGetStringProperty(object, kMIDIPropertyName, &name);
  char buffer[256] = {0};
  if (name) {
    CFStringGetCString(name, buffer, sizeof(buffer), kCFStringEncodingUTF8);
    CFRelease(name);
  }
  printf("%s: %s (status %d)\n", kind, buffer, status);
}

int main(void) {
  ItemCount sources = MIDIGetNumberOfSources();
  ItemCount destinations = MIDIGetNumberOfDestinations();
  printf("sources=%lu destinations=%lu\n", (unsigned long)sources, (unsigned long)destinations);
  for (ItemCount i = 0; i < sources; i++) printName(MIDIGetSource(i), "source");
  for (ItemCount i = 0; i < destinations; i++) printName(MIDIGetDestination(i), "destination");
  return 0;
}
