#include <CoreAudio/CoreAudio.h>
#include <CoreAudio/AudioHardware.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

static AudioDeviceID findNamed(const char* needle) {
  AudioObjectPropertyAddress a={kAudioHardwarePropertyDevices,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
  UInt32 size=0; AudioObjectGetPropertyDataSize(kAudioObjectSystemObject,&a,0,NULL,&size);
  AudioDeviceID ids[64]; UInt32 n=size/4; if(n>64)n=64;
  AudioObjectGetPropertyData(kAudioObjectSystemObject,&a,0,NULL,&size,ids);
  for(UInt32 i=0;i<n;i++){CFStringRef name=NULL;UInt32 s=sizeof(name);AudioObjectPropertyAddress na={kAudioObjectPropertyName,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
    if(AudioObjectGetPropertyData(ids[i],&na,0,NULL,&s,&name)!=noErr)continue;char b[256]={0};if(name)CFStringGetCString(name,b,sizeof(b),kCFStringEncodingUTF8);int m=strstr(b,needle)!=NULL;if(name)CFRelease(name);if(m)return ids[i];}
  return 0;
}
static int getDefault(void){AudioDeviceID d=0;UInt32 s=sizeof(d);AudioObjectPropertyAddress a={kAudioHardwarePropertyDefaultOutputDevice,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};if(AudioObjectGetPropertyData(kAudioObjectSystemObject,&a,0,NULL,&s,&d)!=noErr)return 0;return d;}
static void setDefault(AudioDeviceID d){AudioObjectPropertyAddress a={kAudioHardwarePropertyDefaultOutputDevice,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};printf("set default %u -> %d\n",d,AudioObjectSetPropertyData(kAudioObjectSystemObject,&a,0,NULL,sizeof(d),&d));}
int main(int argc,char**argv){
  AudioDeviceID amon=findNamed("AMON"); if(!amon){printf("no AMON\n");return 1;}
  AudioDeviceID old=getDefault(); printf("old=%u amon=%u\n",old,amon);
  setDefault(amon); sleep(1);
  int rc=system("afplay /System/Library/Sounds/Glass.aiff"); printf("afplay rc=%d\n",rc);
  sleep(1); if(old) setDefault(old); printf("restored\n");
  return 0;
}
