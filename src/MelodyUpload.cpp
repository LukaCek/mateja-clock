#include "MelodyUpload.h"
#include <Arduino.h>
#include <SD.h>
#include <cstdio>
#include "SdArbiter.h"

namespace {
void temporary(uint8_t slot,char (&buf)[96]) {
  snprintf(buf,sizeof(buf),"%s.part",alarmmelody::path(slot));
}
bool directory(const char* path) {
  if(!SD.exists(path))return SD.mkdir(path);
  File f=SD.open(path,FILE_READ);
  return f && f.isDirectory();
}
bool validPath(const char* path,uint32_t expected=0) {
  File f=SD.open(path,FILE_READ);
  uint8_t h[44];
  if(!f || f.isDirectory() || f.size()>alarmmelody::maxBytes ||
     (expected && f.size()!=expected) || f.read(h,sizeof(h))!=sizeof(h))return false;
  return alarmmelody::headerOk(h,uint32_t(f.size()));
}
}
bool alarmmelody::validFile(uint8_t slot) {
  return slot>0 && slot<count && validPath(path(slot));
}
uint16_t alarmmelody::available() {
  SdArbiter::Guard guard;
  uint16_t mask=1;
  if(!guard)return mask;
  for(uint8_t i=1;i<count;++i)if(validFile(i))mask|=uint16_t(1u<<i);
  return mask;
}
bool MelodyUpload::begin(uint8_t slot,uint32_t bytes,uint32_t checksum,bool requireCrc) {
  if(active() || slot==0 || slot>=alarmmelody::count || !alarmmelody::sizeOk(bytes))return false;
  // Manual imports must not accidentally occupy an immutable catalog slot.
  // OTA instead verifies the release manifest's SHA-256 before finish().
  if(requireCrc && !alarmmelody::matchesCatalog(slot,checksum))return false;
  SdArbiter::Guard guard;
  if(!guard || SD.exists(alarmmelody::path(slot)))return false;
  if(!directory("/clock")||!directory("/clock/audio")||!directory("/clock/audio/melodies"))return false;
  char tmp[96];temporary(slot,tmp);
  if(SD.exists(tmp) && !SD.remove(tmp))return false;
  File f=SD.open(tmp,FILE_WRITE);
  if(!f || f.size()!=0)return false;
  f.close();
  slot_=slot;bytes_=bytes;offset_=0;expected_=checksum;crc_=0xffffffffu;requireCrc_=requireCrc;
  energy_=firstEnergy_=0; samples_=firstSamples_=0;sum_=0;
  return true;
}
bool MelodyUpload::levels(const uint8_t* data,size_t n,uint32_t offset) {
  size_t start=offset==0?44:0;
  for(size_t i=start;i<n;i+=2){
    const int32_t x=int16_t(alarmmelody::le16(data+i));
    // Digital guard only: limit custom file peaks, not a speaker power rating.
    if(x>9175 || x< -9175)return false;
    const uint64_t square=uint64_t(int64_t(x)*x);
    energy_+=square;sum_+=x;++samples_;
    if(samples_<=44100){firstEnergy_+=square;++firstSamples_;}
  }
  return true;
}
bool MelodyUpload::append(uint32_t offset,const char* hex) {
  if(!active() || offset!=offset_ || !hex)return false;
  const size_t n=strlen(hex)/2;
  if(!n || n>alarmmelody::chunkBytes || n>bytes_-offset_ || (n&1) ||
     (offset_==0 && n<44))return false;
  uint8_t buf[alarmmelody::chunkBytes];
  if(!alarmmelody::unhex(hex,buf,n)){cancel();return false;}
  return appendRaw(offset,buf,n);
}
bool MelodyUpload::appendRaw(uint32_t offset,const uint8_t* buf,size_t n) {
  if(!active() || offset!=offset_ || !buf || !n || n>alarmmelody::chunkBytes ||
     n>bytes_-offset_ || (n&1) || (offset_==0 && (n<44 || !alarmmelody::headerOk(buf,bytes_)))){
    cancel();return false;
  }
  SdArbiter::Guard guard;
  if(!guard){cancel();return false;}
  char tmp[96];temporary(slot_,tmp);
  if(SD.exists(alarmmelody::path(slot_)) || !levels(buf,n,offset_)){cancel();return false;}
  File f=SD.open(tmp,FILE_APPEND);
  if(!f || f.size()!=offset_ || f.write(buf,n)!=n){cancel();return false;}
  f.flush();f.close();
  // Read back this bounded chunk before acknowledging. Never hash an entire
  // multi-megabyte file synchronously in the clock scheduler.
  File check=SD.open(tmp,FILE_READ);
  if(!check || check.size()!=offset_+n || !check.seek(offset_)){cancel();return false;}
  uint8_t readback[128];
  for(size_t pos=0;pos<n;){
    const size_t k=(n-pos<sizeof(readback)?n-pos:sizeof(readback));
    if(check.read(readback,k)!=k || memcmp(readback,buf+pos,k)){cancel();return false;}
    pos+=k;
  }
  crc_=alarmmelody::crc32(crc_,buf,n);offset_+=n;
  return true;
}
bool MelodyUpload::finish() {
  if(!active())return false;
  const uint8_t slot=slot_;cancel();
  if(offset_!=bytes_ || (requireCrc_ && (crc_^0xffffffffu)!=expected_) || !samples_ || !firstSamples_)return false;
  // Reject silence, excessive source-level RMS and obvious DC offset.
  // Approximately -46 to -28 dBFS RMS; initial two seconds >= -50 dBFS.
  const uint64_t minSquare=uint64_t(164)*164,maxSquare=uint64_t(1300)*1300;
  if(energy_<minSquare*samples_ || energy_>maxSquare*samples_ ||
     firstEnergy_<uint64_t(104)*104*firstSamples_ ||
     sum_>int64_t(samples_)*100 || sum_< -int64_t(samples_)*100)return false;
  SdArbiter::Guard guard;
  char tmp[96];temporary(slot,tmp);
  if(!guard || SD.exists(alarmmelody::path(slot)) || !validPath(tmp,bytes_))return false;
  // Publish only a new complete file. Never replace an active/legacy file.
  return SD.rename(tmp,alarmmelody::path(slot));
}
