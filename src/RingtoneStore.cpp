#include "RingtoneStore.h"
#include "DeviceStore.h"
#include "SdArbiter.h"
#include <SD.h>
#include <cstdio>

namespace ringtone {
namespace {
Catalog cached;
bool mounted = false;
char selected[65]{};
char active[64] = "/clock/audio/alarm.wav";
void slotPath(char (&path)[64], unsigned slot, const char* extension) {
  snprintf(path,sizeof(path),"/clock/audio/tones/%u.%s",slot,extension);
}
bool validSlot(unsigned slot) { return slot < kSlots; }
bool fileSize(const char* path, uint32_t expected) {
  File f=SD.open(path,FILE_READ);
  bool ok=f && !f.isDirectory() && f.size()==expected;
  f.close();
  return ok;
}
void activate(const char* hash) {
  const int slot=cached.find(hash);
  if (slot<0) {
    selected[0]=0;
    strcpy(active,kDefaultPath);
  } else {
    strcpy(selected,cached.slots[slot].hash);
    slotPath(active,unsigned(slot),"wav");
  }
}
bool readMeta(unsigned slot, Entry& entry) {
  char p[64], wav[64];
  slotPath(p,slot,"meta"); slotPath(wav,slot,"wav");
  File f=SD.open(p,FILE_READ);
  bool ok=f && f.size()==sizeof(entry) &&
          f.read(reinterpret_cast<uint8_t*>(&entry),sizeof(entry))==sizeof(entry);
  f.close();
  return ok && entry.valid() && fileSize(wav,entry.size);
}
bool ensureDir(const char* path) {
  if (SD.exists(path)) { File f=SD.open(path); bool ok=f && f.isDirectory(); f.close(); return ok; }
  return SD.mkdir(path);
}
}
void begin(bool present) {
  mounted=present;
  cached=Catalog{};
  activate("");
  if (!mounted) return;
  SdArbiter::Guard guard;
  if (!guard) { mounted=false; return; }
  for(unsigned i=0;i<kSlots;++i) {
    Entry entry;
    if (readMeta(i,entry) && cached.find(entry.hash)<0) cached.slots[i]=entry;
  }
  char hash[65]{};
  if (storage::loadRingtone(hash,sizeof(hash))) activate(hash);
}
const Catalog& local() { return cached; }
const char* selectedHash() { return selected; }
const char* selectedName() {
  int slot=cached.find(selected);
  return slot>=0 ? cached.slots[slot].name : "Prvotna melodija";
}
const char* activePath() { return active; }
bool available() { return mounted; }
bool select(const char* hash) {
  if (!hash || (!*hash ? false : !validHash(hash))) return false;
  if (*hash) {
    int slot=cached.find(hash);
    if (!mounted || slot<0) return false;
    char path[64]; slotPath(path,unsigned(slot),"wav");
    SdArbiter::Guard guard;
    if (!guard || !fileSize(path,cached.slots[slot].size)) return false;
  }
  if (!strcmp(hash,selected)) return true;
  if (!storage::saveRingtone(hash)) return false;
  activate(hash);
  return true;
}
bool publish(unsigned slot,const Entry& entry) {
  if (!mounted || !validSlot(slot) || !entry.valid() ||
      cached.slots[slot].valid() || cached.find(entry.hash)>=0) return false;
  SdArbiter::Guard guard;
  if (!guard) return false;
  char meta[64],wav[64]; slotPath(meta,slot,"meta"); slotPath(wav,slot,"wav");
  if (!fileSize(wav,entry.size)) return false;
  if (SD.exists(meta) && !SD.remove(meta)) return false;
  File f=SD.open(meta,FILE_WRITE);
  bool ok=f && f.write(reinterpret_cast<const uint8_t*>(&entry),sizeof(entry))==sizeof(entry);
  f.close();
  Entry verified;
  if (!ok || !readMeta(slot,verified) || strcmp(verified.hash,entry.hash) ||
      strcmp(verified.name,entry.name) || verified.size!=entry.size) return false;
  cached.slots[slot]=verified;
  return true;
}
// Worker exclusively owns its reserved unused slot. Do not retain open File
// objects between chunks: alarm playback may acquire SD for its entire life.
bool prepare(unsigned slot) {
  if (!validSlot(slot)) return false;
  SdArbiter::Guard guard;
  if (!guard || !ensureDir("/clock") || !ensureDir("/clock/audio") ||
      !ensureDir("/clock/audio/tones")) return false;
  char p[64],m[64],w[64]; slotPath(p,slot,"part");slotPath(m,slot,"meta");slotPath(w,slot,"wav");
  // Only a slot proven unused by the main loop is passed here. Clear invalid
  // or interrupted leftovers before reusing that slot, never a published tone.
  for(const char* path : {m,p,w}) if(SD.exists(path) && !SD.remove(path)) return false;
  File f=SD.open(p,FILE_WRITE);
  bool ok=bool(f);
  f.close();
  return ok;
}
bool append(unsigned slot,uint32_t offset,const uint8_t* data,size_t bytes) {
  if (!validSlot(slot) || !data || !bytes || offset>kMaxBytes || bytes>kMaxBytes-offset) return false;
  SdArbiter::Guard guard;
  if (!guard) return false;
  char p[64];slotPath(p,slot,"part");
  File f=SD.open(p,FILE_APPEND);
  bool ok=f && f.size()==offset && f.write(data,bytes)==bytes;
  f.close();
  return ok;
}
bool readStage(unsigned slot,uint32_t offset,uint8_t* data,size_t bytes) {
  if (!validSlot(slot) || !data || !bytes || offset>kMaxBytes || bytes>kMaxBytes-offset) return false;
  SdArbiter::Guard guard;
  if (!guard) return false;
  char p[64];slotPath(p,slot,"part");
  File f=SD.open(p,FILE_READ);
  bool ok=f && f.seek(offset) && f.read(data,bytes)==bytes;
  f.close();
  return ok;
}
bool finish(unsigned slot,uint32_t bytes) {
  if (!validSlot(slot)) return false;
  SdArbiter::Guard guard;
  if (!guard) return false;
  char p[64],w[64];slotPath(p,slot,"part");slotPath(w,slot,"wav");
  return fileSize(p,bytes) && !SD.exists(w) && SD.rename(p,w) && fileSize(w,bytes);
}
}
