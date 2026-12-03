#include <CoreAudio/CoreAudio.h>
#include <CoreAudio/AudioHardware.h>
#include <stdio.h>
#include <string.h>

static AudioDeviceID findDevice(void) {
  AudioObjectPropertyAddress a = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
  UInt32 size=0; AudioObjectGetPropertyDataSize(kAudioObjectSystemObject,&a,0,NULL,&size);
  AudioDeviceID ids[64]; UInt32 n=size/sizeof(AudioDeviceID); if(n>64)n=64;
  AudioObjectGetPropertyData(kAudioObjectSystemObject,&a,0,NULL,&size,ids);
  for(UInt32 i=0;i<n;i++){CFStringRef name=NULL;UInt32 s=sizeof(name);AudioObjectPropertyAddress na={kAudioObjectPropertyName,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
    if(AudioObjectGetPropertyData(ids[i],&na,0,NULL,&s,&name)!=noErr)continue;char b[256]={0};if(name)CFStringGetCString(name,b,sizeof(b),kCFStringEncodingUTF8);int m=strstr(b,"AMON")!=NULL;if(name)CFRelease(name);if(m)return ids[i];}
  return 0;
}
int main(void){
  AudioDeviceID d=findDevice(); if(!d){printf("no device\n");return 1;} printf("device=%u\n",d);
  AudioObjectPropertyAddress a={kAudioObjectPropertyControlList,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
  UInt32 size=0; OSStatus st=AudioObjectGetPropertyDataSize(d,&a,0,NULL,&size); printf("control list size st=%d size=%u\n",st,size);
  AudioObjectID controls[8]; if(size<=sizeof(controls)&&size>0){st=AudioObjectGetPropertyData(d,&a,0,NULL,&size,controls);printf("control list get st=%d n=%u:",st,size/4);for(UInt32 i=0;i<size/4;i++)printf(" %u",controls[i]);printf("\n");}
  // control 147 details
  if (size >= 4) {
    AudioObjectID c = controls[0];
    AudioObjectPropertyAddress ca = {kAudioObjectPropertyClass, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 cls = 0; UInt32 cs = sizeof(cls);
    OSStatus cst = AudioObjectGetPropertyData(c, &ca, 0, NULL, &cs, &cls);
    printf("control %u class st=%d class=0x%x\n", c, cst, cls);
    { CFStringRef cn=NULL; UInt32 cns=sizeof(cn); AudioObjectPropertyAddress cna={kAudioObjectPropertyName,kAudioObjectPropertyScopeGlobal,kAudioObjectPropertyElementMain};
      OSStatus cnsst=AudioObjectGetPropertyData(c,&cna,0,NULL,&cns,&cn); char cb[128]={0}; if(cn)CFStringGetCString(cn,cb,sizeof(cb),kCFStringEncodingUTF8);
      printf("control name st=%d %s\n", cnsst, cb); if(cn)CFRelease(cn); }
    ca.mSelector = kAudioControlPropertyScope; cs=sizeof(cls); cst=AudioObjectGetPropertyData(c,&ca,0,NULL,&cs,&cls);
    printf("control scope st=%d scope=0x%x\n", cst, cls);
    ca.mSelector = kAudioControlPropertyElement; cs=sizeof(cls); cst=AudioObjectGetPropertyData(c,&ca,0,NULL,&cs,&cls);
    printf("control element st=%d elem=%u\n", cst, cls);
    ca.mSelector = kAudioLevelControlPropertyScalarValue; Float32 sv=0; cs=sizeof(sv); cst=AudioObjectGetPropertyData(c,&ca,0,NULL,&cs,&sv);
    printf("control scalar st=%d v=%.3f\n", cst, sv);
    ca.mSelector = kAudioLevelControlPropertyDecibelRange; AudioValueRange r={0}; cs=sizeof(r); cst=AudioObjectGetPropertyData(c,&ca,0,NULL,&cs,&r);
    printf("control db range st=%d %.1f..%.1f\n", cst, r.mMinimum, r.mMaximum);
  }
  a.mSelector=kAudioDevicePropertyVolumeScalar;a.mScope=kAudioObjectPropertyScopeOutput;a.mElement=1;
  Float32 e1=0; size=sizeof(e1); OSStatus st1=AudioObjectGetPropertyData(d,&a,0,NULL,&size,&e1);
  printf("volume elem1 get st=%d v=%.3f\n", st1, e1);
  a.mElement=kAudioObjectPropertyElementMain;
  Float32 v=0;size=sizeof(v);st=AudioObjectGetPropertyData(d,&a,0,NULL,&size,&v);printf("volume get st=%d v=%.3f size=%u\n",st,v,size);
  v=0.5f;st=AudioObjectSetPropertyData(d,&a,0,NULL,sizeof(v),&v);printf("volume set 0.5 st=%d\n",st);
  a.mSelector=kAudioDevicePropertyMute;a.mScope=kAudioObjectPropertyScopeOutput;a.mElement=kAudioObjectPropertyElementMain;
  UInt32 m=0;size=sizeof(m);st=AudioObjectGetPropertyData(d,&a,0,NULL,&size,&m);printf("mute out get st=%d v=%u\n",st,m);
  m=1;st=AudioObjectSetPropertyData(d,&a,0,NULL,sizeof(m),&m);printf("mute out set 1 st=%d\n",st);
  a.mScope=kAudioObjectPropertyScopeInput;size=sizeof(m);st=AudioObjectGetPropertyData(d,&a,0,NULL,&size,&m);printf("mute in get st=%d v=%u\n",st,m);
  m=0;st=AudioObjectSetPropertyData(d,&a,0,NULL,sizeof(m),&m);printf("mute in set 0 st=%d\n",st);
  a.mSelector=kAudioDevicePropertyPlayThru;a.mScope=kAudioObjectPropertyScopeOutput;a.mElement=kAudioObjectPropertyElementMain;
  m=0;size=sizeof(m);st=AudioObjectGetPropertyData(d,&a,0,NULL,&size,&m);printf("playthru get st=%d v=%u\n",st,m);
  m=1;st=AudioObjectSetPropertyData(d,&a,0,NULL,sizeof(m),&m);printf("playthru set 1 st=%d\n",st);
  a.mSelector=kAudioDevicePropertyDataSources;a.mScope=kAudioObjectPropertyScopeInput;size=0;st=AudioObjectGetPropertyDataSize(d,&a,0,NULL,&size);printf("datasources size st=%d size=%u\n",st,size);
  a.mSelector=kAudioDevicePropertyDataSource;a.mElement=0;m=0;size=sizeof(m);st=AudioObjectGetPropertyData(d,&a,0,NULL,&size,&m);printf("datasource get st=%d v=0x%x\n",st,m);
  return 0;
}
