#include <CoreAudio/CoreAudio.h>
#include <CoreAudio/AudioHardware.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static AudioDeviceID findDevice(void) {
  AudioObjectPropertyAddress a={kAudioHardwarePropertyDevices,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
  UInt32 size=0; AudioObjectGetPropertyDataSize(kAudioObjectSystemObject,&a,0,NULL,&size);
  AudioDeviceID ids[64]; UInt32 n=size/4; if(n>64)n=64;
  AudioObjectGetPropertyData(kAudioObjectSystemObject,&a,0,NULL,&size,ids);
  for(UInt32 i=0;i<n;i++){CFStringRef name=NULL;UInt32 s=sizeof(name);AudioObjectPropertyAddress na={kAudioObjectPropertyName,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
    if(AudioObjectGetPropertyData(ids[i],&na,0,NULL,&s,&name)!=noErr)continue;char b[256]={0};if(name)CFStringGetCString(name,b,sizeof(b),kCFStringEncodingUTF8);int m=strstr(b,"AMON")!=NULL;if(name)CFRelease(name);if(m)return ids[i];}
  return 0;
}
static double phase=0;
static double rate=48000;
static OSStatus proc(AudioObjectID d,const AudioTimeStamp* now,const AudioBufferList* in,const AudioTimeStamp* it,AudioBufferList* out,const AudioTimeStamp* ot,void* ctx){
  if(!out||out->mNumberBuffers==0) return noErr;
  UInt32 frames=out->mBuffers[0].mDataByteSize/(sizeof(float)*2);
  float* p=(float*)out->mBuffers[0].mData;
  for(UInt32 i=0;i<frames;i++){float v=0.2f*sinf((float)phase);phase+=2*M_PI*440.0/rate;if(phase>2*M_PI)phase-=2*M_PI;p[i*2]=v;p[i*2+1]=v;}
  return noErr;
}
int main(void){
  AudioDeviceID d=findDevice(); if(!d){printf("no AMON\n");return 1;} printf("device=%u\n",d);
  AudioObjectPropertyAddress a={kAudioDevicePropertyNominalSampleRate,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
  Float64 r=0;UInt32 s=sizeof(r);if(AudioObjectGetPropertyData(d,&a,0,NULL,&s,&r)==noErr)rate=r;
  printf("rate=%.0f\n",rate);
  AudioDeviceIOProcID id=NULL; OSStatus st=AudioDeviceCreateIOProcID(d,proc,NULL,&id); printf("create=%d\n",st);
  if(st!=noErr)return 1;
  st=AudioDeviceStart(d,id); printf("start=%d\n",st); sleep(2);
  AudioDeviceStop(d,id); AudioDeviceDestroyIOProcID(d,id); printf("done\n"); return 0;
}
