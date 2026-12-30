#include "LocalMemoryStore.h"
#include "SdArbiter.h"
#include "JpegValidation.h"
#include <SD.h>
#include <TJpg_Decoder.h>
#include "PhotoService.h"
#include <cstdio>
#include <mbedtls/sha256.h>
namespace localmem { namespace {
Summary cached;bool mounted=false;bool latchPaused=true;
constexpr char kRunLatch[]="/clock/localmem/.remote-run",kRunTemp[]="/clock/localmem/.remote-run.part";
struct RunLatch {uint32_t magic,version,slot,crc;};
bool readRun(const char* path,const RunLatch& expected){File f=SD.open(path,FILE_READ);RunLatch check{};return f&&f.size()==sizeof(check)&&f.read(reinterpret_cast<uint8_t*>(&check),sizeof(check))==sizeof(check)&&!memcmp(&check,&expected,sizeof(check))&&check.crc==crc32(&check,offsetof(RunLatch,crc));}
bool clearRun(){if(SD.exists(kRunTemp)&&!SD.remove(kRunTemp))return false;if(SD.exists(kRunLatch)&&!SD.remove(kRunLatch))return false;return !SD.exists(kRunTemp)&&!SD.exists(kRunLatch);}
// Nonzero 16-bit fingerprints are hints only; all matches are checked on SD.
uint16_t idHash(const char* x,size_t n){uint32_t h=2166136261U;for(size_t i=0;i<n;++i){h^=uint8_t(x[i]);h*=16777619U;}const uint16_t folded=uint16_t(h^(h>>16));return folded?folded:1;}
// One compact metadata index, built only by enumerating directory entries at
// mount. Missing slots never cause repeated FAT open/exists probes.
struct Index {uint32_t original=0,frame=0,dueMonth=0;uint16_t prefixHash=0;int8_t status=-1;uint8_t state=0,viewed=0,remote=0;};
static_assert(sizeof(Index)<=20,"local index RAM budget");
bool hiddenLocalIndex(unsigned i);
Index index_[kSlots];uint8_t copyMask[kSlots]{};bool dirty[kSlots]{},reclaimed[kSlots]{};
void summarize(){cached={};cached.valid=mounted;for(unsigned i=0;i<kSlots;++i){const auto& e=index_[i];if(e.status==-2){++cached.damaged;++cached.used;continue;}if(e.status<0||e.state==unsigned(State::Deleted))continue;++cached.used;cached.bytes+=e.original+e.frame;if(e.state==unsigned(State::Ready)){if(!hiddenLocalIndex(i))++cached.ready;}else ++cached.incomplete;}}
void cacheRecord(unsigned slot,int status,const Record& r){auto& e=index_[slot];e={};reclaimed[slot]=false;e.status=status;if(status>=0){e.state=unsigned(r.state);e.viewed=r.viewed;e.remote=r.remoteState;e.original=r.originalBytes;e.frame=r.frameBytes;e.dueMonth=r.dueMonth;e.prefixHash=idHash(r.digest,16);}summarize();}

void recordPath(unsigned slot,unsigned copy,char (&p)[64]){snprintf(p,sizeof(p),"/clock/localmem/m%02u.%c",slot,copy?'b':'a');}
void originalPath(unsigned slot,uint8_t kind,char (&p)[64]){snprintf(p,sizeof(p),"/clock/localmem/m%02u.%s",slot,kind==1?"jpg":"png");}
void framePath(unsigned slot,char (&p)[64]){snprintf(p,sizeof(p),"/clock/localmem/m%02u-frame.jpg",slot);}
bool readCopy(unsigned slot,unsigned copy,Record& r){char path[64];recordPath(slot,copy,path);File f=SD.open(path,FILE_READ);return f&&f.size()==sizeof(r)&&f.read(reinterpret_cast<uint8_t*>(&r),sizeof(r))==sizeof(r)&&valid(r);}
// -1 empty, -2 damaged, 0/1 newest verified copy.
int load(unsigned slot,Record& out){if(!copyMask[slot])return -1;Record a{},b{};bool av=(copyMask[slot]&1)&&readCopy(slot,0,a),bv=(copyMask[slot]&2)&&readCopy(slot,1,b);if(av||bv){const int newest=av&&bv?(a.generation>b.generation?0:1):av?0:1;out=newest?b:a;return newest;}return -2;}
bool save(unsigned slot,Record& next){Record old{};int previous=load(slot,old);if(previous==-2||old.generation==UINT32_MAX)return false;seal(next,old.generation+1);if(!valid(next))return false;const unsigned target=previous==0?1:0;char path[64];recordPath(slot,target,path);SD.remove(path);copyMask[slot]&=~(1U<<target);File f=SD.open(path,FILE_WRITE);if(!f){dirty[slot]=true;return false;}copyMask[slot]|=1U<<target;const bool ok=f.write(reinterpret_cast<const uint8_t*>(&next),sizeof(next))==sizeof(next);f.flush();f.close();Record check{};if(!ok||!readCopy(slot,target,check)||memcmp(&next,&check,sizeof(next))){dirty[slot]=true;return false;}dirty[slot]=false;cacheRecord(slot,target,next);return true;}
void syncPath(unsigned slot,unsigned copy,char (&p)[64]){snprintf(p,sizeof(p),"/clock/localmem/m%02u.s%c",slot,copy?'b':'a');}
bool readSyncCopy(unsigned slot,unsigned copy,SyncMeta& m){char path[64];syncPath(slot,copy,path);File f=SD.open(path,FILE_READ);return f&&f.size()==sizeof(m)&&f.read(reinterpret_cast<uint8_t*>(&m),sizeof(m))==sizeof(m)&&validSync(m);}
int loadSync(unsigned slot,SyncMeta& m){SyncMeta a{},b{};bool av=readSyncCopy(slot,0,a),bv=readSyncCopy(slot,1,b);if(av||bv){const int n=av&&bv?(a.generation>b.generation?0:1):av?0:1;memcpy(&m,n?&b:&a,sizeof(m));return n;}char x[64],y[64];syncPath(slot,0,x);syncPath(slot,1,y);return SD.exists(x)||SD.exists(y)?-2:-1;}
bool saveSync(unsigned slot,SyncMeta& m){SyncMeta old{};const int n=loadSync(slot,old);if(n==-2||old.generation==UINT32_MAX)return false;sealSync(m,old.generation+1);if(!validSync(m))return false;char path[64];const unsigned target=n==0?1:0;syncPath(slot,target,path);SD.remove(path);File f=SD.open(path,FILE_WRITE);if(!f)return false;const bool ok=f.write(reinterpret_cast<const uint8_t*>(&m),sizeof(m))==sizeof(m);f.flush();f.close();SyncMeta check{};return ok&&readSyncCopy(slot,target,check)&&!memcmp(&m,&check,sizeof(m));}
// Separate dual-copy album binding; never change the deployed SyncMeta schema.
struct Member {uint32_t magic,version,generation,missingSince;char destination[65],album[37],asset[37];uint32_t crc;};
void memberPath(unsigned slot,unsigned copy,char (&p)[64]){snprintf(p,sizeof(p),"/clock/localmem/m%02u.m%c",slot,copy?'b':'a');}
bool validMember(const Member& m){return m.magic==0x4c4d4d31U&&m.version==1&&m.generation&&m.crc==crc32(&m,offsetof(Member,crc))&&hex(m.destination,64)&&uuid(m.album)&&(!m.asset[0]||uuid(m.asset));}
bool readMember(unsigned slot,unsigned copy,Member& m){char p[64];memberPath(slot,copy,p);File f=SD.open(p,FILE_READ);return f&&f.size()==sizeof(m)&&f.read(reinterpret_cast<uint8_t*>(&m),sizeof(m))==sizeof(m)&&validMember(m);}
int loadMember(unsigned slot,Member& m){Member a{},b{};bool av=readMember(slot,0,a),bv=readMember(slot,1,b);if(av||bv){const int n=av&&bv?(a.generation>b.generation?0:1):av?0:1;m=n?b:a;return n;}char x[64],y[64];memberPath(slot,0,x);memberPath(slot,1,y);return SD.exists(x)||SD.exists(y)?-2:-1;}
bool saveMember(unsigned slot,Member& m){Member old{};int n=loadMember(slot,old);if(n==-2||old.generation==UINT32_MAX)return false;m.magic=0x4c4d4d31U;m.version=1;m.generation=old.generation+1;m.crc=crc32(&m,offsetof(Member,crc));if(!validMember(m))return false;char path[64];unsigned target=n==0?1:0;memberPath(slot,target,path);SD.remove(path);File f=SD.open(path,FILE_WRITE);if(!f)return false;bool ok=f.write(reinterpret_cast<const uint8_t*>(&m),sizeof(m))==sizeof(m);f.flush();f.close();Member check{};return ok&&readMember(slot,target,check)&&!memcmp(&m,&check,sizeof(m));}
// Cached only suppression identity/state; full records read on demand.
// Hashes accelerate lookup only. Exact matching is checked against the CRC-validated journal.

struct DeleteIndex {uint32_t nextEpoch=0;uint16_t assetHash=0,prefixHash=0,destHash=0,checksumHash=0;uint8_t state=0,localSlot=255;};
static_assert(sizeof(DeleteIndex)<=16,"deletion index RAM budget");
DeleteIndex deletions[kDeleteSlots];uint8_t deletionMask[kDeleteSlots]{};
int loadDeletion(unsigned slot,DeleteMeta& d);
bool hiddenLocalIndex(unsigned i){for(unsigned n=0;n<kDeleteSlots;++n){const auto& d=deletions[n];if(d.state&&d.state<4&&d.localSlot==i&&d.prefixHash==index_[i].prefixHash){SdArbiter::Guard guard(30);DeleteMeta exact{};Record r{};if(!guard||loadDeletion(n,exact)<0||load(i,r)<0||!memcmp(exact.localId+5,r.digest,24))return true;}}return false;}
void deletionPath(unsigned slot,unsigned copy,char (&p)[64]){snprintf(p,sizeof(p),"/clock/localmem/d%02u.%c",slot,copy?'b':'a');}
bool readDeletion(unsigned slot,unsigned copy,DeleteMeta& d){char p[64];deletionPath(slot,copy,p);File f=SD.open(p,FILE_READ);return f&&f.size()==sizeof(d)&&f.read(reinterpret_cast<uint8_t*>(&d),sizeof(d))==sizeof(d)&&validDeletion(d);}
int loadDeletion(unsigned slot,DeleteMeta& d){DeleteMeta a{},b{};if(!deletionMask[slot])return -1;bool av=(deletionMask[slot]&1)&&readDeletion(slot,0,a),bv=(deletionMask[slot]&2)&&readDeletion(slot,1,b);if(av||bv){int n=av&&bv?(a.generation>b.generation?0:1):av?0:1;d=n?b:a;return n;}return -2;}
void cacheDeletion(unsigned slot,const DeleteMeta& d){auto& e=deletions[slot];e={};e.state=d.state;e.nextEpoch=d.nextEpoch;e.destHash=idHash(d.destination,64);if(!d.asset[0]&&d.sha1[0])e.checksumHash=idHash(d.sha1,40);if(d.asset[0]){e.assetHash=idHash(d.asset,36);}if(d.localId[0]){e.localSlot=uint8_t((d.localId[2]-'0')*10+d.localId[3]-'0');e.prefixHash=idHash(d.localId+5,16);}summarize();}
bool saveDeletion(unsigned slot,DeleteMeta& d){DeleteMeta old{};int n=loadDeletion(slot,old);if(n==-2||old.generation==UINT32_MAX)return false;sealDeletion(d,old.generation+1);if(!validDeletion(d))return false;char path[64];unsigned target=n==0?1:0;deletionPath(slot,target,path);SD.remove(path);deletionMask[slot]&=~(1U<<target);File f=SD.open(path,FILE_WRITE);if(!f)return false;deletionMask[slot]|=1U<<target;bool ok=f.write(reinterpret_cast<const uint8_t*>(&d),sizeof(d))==sizeof(d);f.flush();f.close();DeleteMeta check{};if(!ok||!readDeletion(slot,target,check)||memcmp(&d,&check,sizeof(d)))return false;cacheDeletion(slot,d);return true;}
bool sameDeleteIntent(const DeleteMeta& a,const DeleteMeta& b){return a.state==b.state&&!strcmp(a.localId,b.localId)&&!strcmp(a.destination,b.destination)&&!strcmp(a.album,b.album)&&!strcmp(a.asset,b.asset)&&!strcmp(a.sha1,b.sha1);}
bool mirrorDeletion(unsigned slot,DeleteMeta& d){DeleteMeta a{},b{};if(readDeletion(slot,0,a)&&readDeletion(slot,1,b)&&sameDeleteIntent(a,d)&&sameDeleteIntent(b,d))return true;return saveDeletion(slot,d);}
bool freshDeletion(DeleteMeta& d){const unsigned limit=d.localId[0]?kDeleteSlots:kDeletePrimary;for(unsigned i=0;i<limit;i++)if(!deletions[i].state||deletions[i].state==4){if(saveDeletion(i,d)){mirrorDeletion(i,d);return true;}deletions[i].state=255;return false;}return false;}
bool removeKnown(const char* p){return !SD.exists(p)||(SD.remove(p)&&!SD.exists(p));}
bool cleanupDeleted(unsigned slot,const Record& r){
  // Mirror the tombstone before removing bytes. A torn write or rollback
  // must not expose an old Ready record with its sync metadata erased.
  Record a{},b{};if(!(readCopy(slot,0,a)&&a.state==State::Deleted&&readCopy(slot,1,b)&&b.state==State::Deleted)){Record next=r;if(!save(slot,next))return false;}
  char p[64];originalPath(slot,r.kind,p);if(!removeKnown(p))return false;framePath(slot,p);if(!removeKnown(p))return false;
  bool ok=true;for(unsigned i=0;i<2;i++){syncPath(slot,i,p);ok=removeKnown(p)&&ok;memberPath(slot,i,p);ok=removeKnown(p)&&ok;}reclaimed[slot]=ok;return ok;
}
bool deleteRecord(unsigned slot,Record& r){if(r.state!=State::Ready)return false;r.state=State::Deleted;if(!save(slot,r))return false;cleanupDeleted(slot,r);return true;}
bool actualSize(const char* path,uint32_t bytes){File f=SD.open(path,FILE_READ);return f&&f.size()==bytes;}
bool hashFile(const char* path,uint32_t bytes,char (&out)[65]){File f=SD.open(path,FILE_READ);if(!f||f.size()!=bytes)return false;mbedtls_sha256_context sha;mbedtls_sha256_init(&sha);bool ok=!mbedtls_sha256_starts_ret(&sha,0);uint8_t buf[1024],hash[32];size_t off=0;while(ok&&off<bytes){size_t n=f.read(buf,sizeof(buf));if(!n||mbedtls_sha256_update_ret(&sha,buf,n)){ok=false;break;}off+=n;delay(1);}ok=ok&&off==bytes&&!mbedtls_sha256_finish_ret(&sha,hash);mbedtls_sha256_free(&sha);if(ok)for(unsigned i=0;i<32;i++)snprintf(out+i*2,3,"%02x",hash[i]);return ok;}
bool matchesHash(const char* path,uint32_t bytes,const char* hash){char actual[65]{};return hashFile(path,bytes,actual)&&!strcmp(actual,hash);}
bool validFrame(const char* path,uint32_t bytes){if(!actualSize(path,bytes)||bytes>kMaxFrame)return false;File f=SD.open(path,FILE_READ);if(!f)return false;jpegvalidation::Validator v;uint8_t buf[256];while(f.available()&&v.result()==jpegvalidation::Result::kNeedMoreData){size_t n=f.read(buf,sizeof(buf));if(!n)break;v.consume(buf,n);}const auto result=v.result()==jpegvalidation::Result::kNeedMoreData?v.finish():v.result();const bool end=bytes>=2&&f.seek(bytes-2)&&f.read()==255&&f.read()==217;f.close();return result==jpegvalidation::Result::kValid&&v.info().width==320&&v.info().height==240&&end&&PhotoService::validateLocalFrame(path);}
void idFor(unsigned slot,const Record& r,char (&id)[40]){snprintf(id,sizeof(id),"L-%02u-%.24s",slot,r.digest);}
bool parseId(const char* id,unsigned& slot){if(!id||strlen(id)!=29||memcmp(id,"L-",2)||id[2]<'0'||id[2]>'9'||id[3]<'0'||id[3]>'9'||id[4]!='-')return false;slot=(id[2]-'0')*10+id[3]-'0';return slot<kSlots&&hex(id+5,24);}
bool matchingId(const char* id,unsigned& slot,Record& r){if(!parseId(id,slot)||load(slot,r)<0||r.state!=State::Ready)return false;char expected[40];idFor(slot,r,expected);return !strcmp(id,expected);}
bool finishLocalIntent(const DeleteMeta& d){if(!d.localId[0])return true;unsigned slot;Record r{};if(!parseId(d.localId,slot))return false;int n=load(slot,r);if(n==-2)return false;if(n<0)return true;char exact[40];idFor(slot,r,exact);if(strcmp(exact,d.localId))return true;if(r.state==State::Deleted)return true;return r.state==State::Ready&&deleteRecord(slot,r);}
bool rebuildIndex(){
  memset(copyMask,0,sizeof(copyMask));memset(deletionMask,0,sizeof(deletionMask));for(auto& d:deletions)d={};memset(dirty,0,sizeof(dirty));memset(reclaimed,0,sizeof(reclaimed));for(auto& e:index_)e={};
  File dir=SD.open("/clock/localmem",FILE_READ);if(!dir||!dir.isDirectory())return false;
  for(File f=dir.openNextFile();f;f=dir.openNextFile()){
    const char* name=f.name();const char* base=strrchr(name,'/');base=base?base+1:name;
    if(strlen(base)==5&&base[0]=='m'&&base[1]>='0'&&base[1]<='9'&&base[2]>='0'&&base[2]<='9'&&base[3]=='.'&&(base[4]=='a'||base[4]=='b')){
      const unsigned slot=(base[1]-'0')*10+base[2]-'0';if(slot<kSlots)copyMask[slot]|=base[4]=='a'?1:2;
    }else if(base[0]=='d'&&(strlen(base)==5||strlen(base)==6)){
      const unsigned len=strlen(base);unsigned slot=0;bool validName=base[len-2]=='.'&&(base[len-1]=='a'||base[len-1]=='b');for(unsigned k=1;k<len-2;++k){if(base[k]<'0'||base[k]>'9'){validName=false;break;}slot=slot*10+base[k]-'0';}if(validName&&slot<kDeleteSlots&&((slot<100&&len==5)||(slot>=100&&len==6)))deletionMask[slot]|=base[len-1]=='a'?1:2;
    }f.close();
  }dir.close();
  for(unsigned i=0;i<kSlots;i++)if(copyMask[i]){Record r{};const int n=load(i,r);cacheRecord(i,n,r);if(n>=0&&r.state==State::Deleted)cleanupDeleted(i,r);}for(unsigned i=0;i<kDeleteSlots;i++){deletions[i]={};DeleteMeta d{};int n=loadDeletion(i,d);if(n>=0){cacheDeletion(i,d);if(d.state!=4&&mirrorDeletion(i,d))finishLocalIntent(d);}else if(n==-2)deletions[i].state=255;}summarize();return true;
}
bool recoverSlot(unsigned slot,Record& r){char path[64];if(r.state==State::OriginalIntent){originalPath(slot,r.kind,path);if(!SD.exists(path)&&matchesHash(kOriginalStage,r.originalBytes,r.digest))SD.rename(kOriginalStage,path);if(!matchesHash(path,r.originalBytes,r.digest))return false;r.state=State::AwaitFrame;return save(slot,r);}if(r.state==State::FrameIntent){framePath(slot,path);if(!SD.exists(path)&&matchesHash(kFrameStage,r.frameBytes,r.frameDigest))SD.rename(kFrameStage,path);if(!matchesHash(path,r.frameBytes,r.frameDigest)||!validFrame(path,r.frameBytes))return false;r.state=State::Ready;return save(slot,r);}return true;}
} // namespace
bool begin(bool sdMounted){latchPaused=true;mounted=sdMounted;if(!mounted){cached={};return false;}SdArbiter::Guard guard(30);if(!guard)return false;if(!SD.exists("/clock/localmem")&&!SD.mkdir("/clock/localmem")){mounted=false;cached={};return false;}if(!rebuildIndex()){mounted=false;cached={};return false;}latchPaused=SD.exists(kRunLatch)||SD.exists(kRunTemp);return true;}
bool recover(){SdArbiter::Guard guard(30);if(!guard||!mounted)return false;for(unsigned i=0;i<kDeleteSlots;i++){if(deletions[i].state&&deletions[i].state<4&&deletions[i].localSlot!=255){DeleteMeta d{};if(loadDeletion(i,d)>=0&&mirrorDeletion(i,d))finishLocalIntent(d);}}for(unsigned i=0;i<kSlots;i++){const auto& e=index_[i];if(e.state==unsigned(State::Deleted)){if(!reclaimed[i]){Record r{};if(load(i,r)>=0)cleanupDeleted(i,r);}continue;}if(!dirty[i]&&e.state!=unsigned(State::OriginalIntent)&&e.state!=unsigned(State::FrameIntent))continue;Record r{};const int n=load(i,r);cacheRecord(i,n,r);dirty[i]=false;if(n>=0)recoverSlot(i,r);}return true;}
Summary summary(){return cached;}
bool stageOriginal(uint32_t bytes,const char* extension,const char* digest,const char* sha1,int dueMonth,unsigned& slot,bool& needsFrame){SdArbiter::Guard guard(30);if(!guard||!mounted||!hex(digest,64)||!hex(sha1,40))return false;for(unsigned n=0;n<kDeleteSlots;++n){const auto& d=deletions[n];if(d.state&&d.state<4&&d.localSlot!=255&&d.prefixHash==idHash(digest,16)){DeleteMeta exact{};if(loadDeletion(n,exact)<0||!memcmp(exact.localId+5,digest,24))return false;}}int empty=-1;for(unsigned i=0;i<kSlots;i++){const auto& e=index_[i];if((e.status==-1||reclaimed[i])&&!dirty[i]&&empty<0)empty=i;if(e.status<0||e.state==unsigned(State::Deleted)||e.original!=bytes||e.prefixHash!=idHash(digest,16))continue;Record r{};int n=load(i,r);if(n>=0&&!strcmp(r.digest,digest)&&r.originalBytes==bytes){if(r.state==State::OriginalIntent&&!recoverSlot(i,r))return false;slot=i;needsFrame=r.state!=State::Ready;SD.remove(kOriginalStage);return true;}}if(empty<0)return false;slot=unsigned(empty);Record r{};r.state=State::OriginalIntent;r.originalBytes=bytes;r.kind=!strcmp(extension,"jpg")?1:2;r.dueMonth=dueMonth;strcpy(r.digest,digest);strcpy(r.sha1,sha1);char path[64];originalPath(slot,r.kind,path);if(SD.exists(path)||!save(slot,r))return false;if(!SD.rename(kOriginalStage,path))return false;r.state=State::AwaitFrame;if(!save(slot,r))return false;needsFrame=true;return true;}
bool awaitingFrame(unsigned slot){if(slot>=kSlots||!mounted)return false;SdArbiter::Guard guard(30);Record r{};return guard&&load(slot,r)>=0&&r.state==State::AwaitFrame;}
bool stageFrame(unsigned slot,uint32_t bytes){if(slot>=kSlots||!mounted)return false;SdArbiter::Guard guard(30);Record r{};if(!guard||load(slot,r)<0||r.state!=State::AwaitFrame||!validFrame(kFrameStage,bytes))return false;char path[64];framePath(slot,path);if(SD.exists(path))return false;r.state=State::FrameIntent;r.frameBytes=bytes;if(!hashFile(kFrameStage,bytes,r.frameDigest))return false;if(!save(slot,r)||!SD.rename(kFrameStage,path))return false;r.state=State::Ready;if(!save(slot,r))return false;return true;}
bool isLocalId(const char* id){unsigned slot;return parseId(id,slot);}
bool pathForId(const char* id,char* path,size_t capacity){SdArbiter::Guard guard(30);Record r{};unsigned slot;if(!guard||!mounted||!matchingId(id,slot,r)||deletionHidden(id))return false;char p[64];framePath(slot,p);if(strlen(p)>=capacity||!actualSize(p,r.frameBytes))return false;strcpy(path,p);return true;}
unsigned eligible(int month,char ids[][40],unsigned capacity){SdArbiter::Guard guard(30);if(!guard||!mounted)return 0;unsigned n=0;for(unsigned i=0;i<kSlots&&n<capacity;i++){const auto& e=index_[i];if(e.state!=unsigned(State::Ready)||e.viewed||(e.dueMonth&&e.dueMonth>uint32_t(month)))continue;Record r{};if(load(i,r)>=0&&due(r,month)){char id[40];idFor(i,r,id);if(!deletionHidden(id))strcpy(ids[n++],id);}}return n;}
bool galleryItem(unsigned ordinal,char (&id)[40],const char*& status){SdArbiter::Guard guard(30);if(!guard||!mounted)return false;unsigned seen=0;for(unsigned i=0;i<kSlots;i++){if(index_[i].state!=unsigned(State::Ready)||hiddenLocalIndex(i))continue;if(seen++!=ordinal)continue;Record r{};if(load(i,r)<0||r.state!=State::Ready)return false;idFor(i,r,id);status=r.remoteState==3?"V albumu":r.remoteState==4?"Potreben je pregled":"Shranjeno na uri";return true;}return false;}
unsigned galleryCount(bool prepared){unsigned n=0;for(unsigned i=0;i<kSlots;++i){const auto& e=index_[i];if(e.state==unsigned(State::Ready)&&!hiddenLocalIndex(i)&&(e.viewed==0)==prepared)++n;}return n;}
bool galleryItem(unsigned ordinal,bool prepared,char (&id)[40],const char*& status){SdArbiter::Guard guard(30);if(!guard||!mounted)return false;unsigned seen=0;for(unsigned i=0;i<kSlots;i++){const auto& e=index_[i];if(e.state!=unsigned(State::Ready)||hiddenLocalIndex(i)||(e.viewed==0)!=prepared)continue;if(seen++!=ordinal)continue;Record r{};if(load(i,r)<0||r.state!=State::Ready)return false;idFor(i,r,id);status=r.remoteState==3?"V albumu":r.remoteState==4?"Potreben je pregled":"Shranjeno na uri";return true;}return false;}
unsigned remoteMappings(char ids[][37],unsigned capacity){SdArbiter::Guard guard(30);if(!guard||!mounted)return 0;unsigned n=0;for(unsigned i=0;i<kSlots&&n<capacity;i++)if(index_[i].state==unsigned(State::Ready)&&(index_[i].remote==2||index_[i].remote==3)){Record r{};if(load(i,r)>=0&&strlen(r.remoteAsset)==36){strcpy(ids[n++],r.remoteAsset);}}return n;}
bool backgroundPaused(){return latchPaused;}
bool beginRemoteRun(unsigned slot){SdArbiter::Guard guard(30);if(!guard||!mounted||latchPaused||slot>=kDeleteSlots||SD.exists(kRunLatch)||SD.exists(kRunTemp))return false;
  latchPaused=true;RunLatch latch{0x4c4d5231U,1,slot,0};latch.crc=crc32(&latch,offsetof(RunLatch,crc));File f=SD.open(kRunTemp,FILE_WRITE);if(!f)return false;const bool ok=f.write(reinterpret_cast<const uint8_t*>(&latch),sizeof(latch))==sizeof(latch);f.flush();f.close();
  return ok&&readRun(kRunTemp,latch)&&SD.rename(kRunTemp,kRunLatch)&&readRun(kRunLatch,latch)&&!SD.exists(kRunTemp);
}
bool finishRemoteRun(){SdArbiter::Guard guard(30);if(!guard||!mounted||!clearRun())return false;latchPaused=false;return true;}
bool acknowledgeRemotePause(){return finishRemoteRun();}
RemoteVerify verifyRemoteState(unsigned slot,const SyncMeta& meta){
  SdArbiter::Guard guard(30);if(!guard)return RemoteVerify::Lock;
  if(!mounted||slot>=kSlots)return RemoteVerify::Unavailable;
  SyncMeta saved{};if(loadSync(slot,saved)<0)return RemoteVerify::SyncRead;
  if(!sameSync(saved,meta))return RemoteVerify::SyncMismatch;
  Record r{};if(load(slot,r)<0)return RemoteVerify::RecordRead;
  if(r.state!=State::Ready||(meta.state>=2&&r.remoteState!=meta.state))return RemoteVerify::RecordState;
  if((meta.state==2||meta.state==3)&&strcmp(r.remoteAsset,meta.asset))return RemoteVerify::RecordAsset;
  return RemoteVerify::Ok;
}
RemoteVerify verifyRemoteStateWithRetry(unsigned slot,const SyncMeta& meta){
  RemoteVerify result=RemoteVerify::Unavailable;for(unsigned read=0;read<3;++read){result=verifyRemoteState(slot,meta);if(result==RemoteVerify::Ok)break;if(read<2)delay(20);}return result;
}
bool remoteStateDurable(unsigned slot,const SyncMeta& meta){return verifyRemoteState(slot,meta)==RemoteVerify::Ok;}
unsigned pendingRemoteCount(){unsigned n=0;for(unsigned i=0;i<kSlots;i++)if(index_[i].state==unsigned(State::Ready)&&index_[i].remote<3&&!hiddenLocalIndex(i))++n;return n;}
bool pendingRemote(){for(unsigned i=0;i<kSlots;i++)if(index_[i].state==unsigned(State::Ready)&&index_[i].remote<3&&!hiddenLocalIndex(i))return true;return false;}
RemoteSummary remoteSummary(){RemoteSummary out;for(unsigned i=0;i<kSlots;i++)if(index_[i].state==unsigned(State::Ready)&&index_[i].remote!=3&&!hiddenLocalIndex(i)){++out.unconfirmed;if(index_[i].remote==4)++out.blocked;}return out;}
bool nextRemote(uint32_t epoch,const char* destination,SyncItem& item,bool avoidUncertain,bool bypassBackoff,uint64_t skipped){
  SdArbiter::Guard guard(30);if(!guard||!mounted||!hex(destination,64)||epoch<1700000000U)return false;
  // With a corrupt deletion record its target is unknown. Never resurrect it.
  for(const auto& d:deletions)if(d.state==255)return false;
  for(unsigned i=0;i<kSlots;i++){
    if(skipped&(uint64_t(1)<<i))continue;
    if(index_[i].state!=unsigned(State::Ready)||index_[i].remote==3||(!bypassBackoff&&index_[i].remote==4))continue;
    Record r{};if(load(i,r)<0||r.state!=State::Ready)continue;char exact[40];idFor(i,r,exact);if(deletionHidden(exact))continue;
    SyncMeta m{};const int n=loadSync(i,m);
    // A blocked record with no corresponding blocked metadata may be the
    // previous destination/corrupt-file guard. Never turn it back into queued.
    if(r.remoteState==4&&(n<0||m.state!=4))continue;
    if(n==-2||(n>=0&&(strcmp(m.destination,destination)||(r.remoteAsset[0]&&strcmp(r.remoteAsset,m.asset))))||(n==-1&&r.remoteState!=0)){
      r.remoteState=4;save(i,r);continue;
    }
    if(n<0)strcpy(m.destination,destination);
    if(m.state==3){r.remoteState=3;strcpy(r.remoteAsset,m.asset);save(i,r);continue;}
    if(m.state==4){
      if(r.remoteState!=4){r.remoteState=4;if(!save(i,r))continue;}
      if(!bypassBackoff||(!legacyBlocked(m)&&!exhaustedBlocked(m)))continue;
      // Old blocked records are only read-only reconcilable; both categories
      // must already have an exact authenticated album binding on disk.
      Member binding{};if(loadMember(i,binding)<0||strcmp(binding.destination,destination)||
          (binding.asset[0]&&m.asset[0]&&strcmp(binding.asset,m.asset)))continue;
    }
    if((!bypassBackoff&&m.nextEpoch>epoch)||(avoidUncertain&&m.state==1))continue;
    char path[64];originalPath(i,r.kind,path);if(!actualSize(path,r.originalBytes)){r.remoteState=4;save(i,r);continue;}
    item.slot=i;item.memory=r;item.meta=m;strcpy(item.path,path);return true;
  }return false;
}
bool updateRemote(unsigned slot,SyncMeta& meta,uint8_t state,const char* asset,bool attempt,RemoteBlock block,bool explicitRound,bool legacyConfirmed){
  SdArbiter::Guard guard(30);Record r{};if(!guard||slot>=kSlots||load(slot,r)<0||r.state!=State::Ready||state>4)return false;
  char exact[40];idFor(slot,r,exact);if(deletionHidden(exact))return false;
  for(const auto& d:deletions)if(d.state==255)return false;
  if(meta.state==4&&state!=4){
    if(!explicitRound||(!exhaustedBlocked(meta)&&!(legacyBlocked(meta)&&legacyConfirmed&&state==3&&asset&&!attempt)))return false;
  }
  auto next=meta;next.state=state;next.reserved=state==4?uint8_t(block):0;
  if(attempt){
    if(next.attempts>=kRemoteAttempts){
      // The worker calls this only after a fresh checksum Accept and exact
      // album verification, before sending any bytes of the new POST.
      SyncMeta prior{};if(!explicitRound||!explicitBudgetRenewable(meta)||state!=1||loadSync(slot,prior)<0||!sameSync(prior,meta)||r.remoteState!=meta.state)return false;
      next.attempts=0;
    }
    ++next.attempts;
  }
  if(asset){if(!uuid(asset)||(meta.asset[0]&&strcmp(meta.asset,asset)))return false;strcpy(next.asset,asset);}
  if(state==3){next.nextEpoch=0;next.failures=0;}
  if(!saveSync(slot,next))return false;memcpy(&meta,&next,sizeof(meta));r.remoteState=state;if((state==2||state==3)&&asset)strcpy(r.remoteAsset,asset);return save(slot,r);
}
bool deferRemote(unsigned slot,SyncMeta& meta,uint32_t epoch){SdArbiter::Guard guard(30);if(!guard||slot>=kSlots||meta.state>=3)return false;auto next=meta;if(next.failures<16)++next.failures;next.nextEpoch=epoch+backoff(next.failures);if(!saveSync(slot,next))return false;memcpy(&meta,&next,sizeof(meta));return true;}
bool membershipCandidate(unsigned slot,const char* destination,char (&asset)[37]){SdArbiter::Guard guard(30);if(!guard||!mounted||slot>=kSlots||index_[slot].state!=unsigned(State::Ready)||index_[slot].remote!=3||!hex(destination,64))return false;Record r{};SyncMeta m{};if(load(slot,r)<0||loadSync(slot,m)<0||r.remoteState!=3||m.state!=3||strcmp(m.destination,destination)||strcmp(r.remoteAsset,m.asset)||!uuid(m.asset))return false;strcpy(asset,m.asset);return true;}
bool recordRemoteAlbum(unsigned slot,const char* destination,const char* album){SdArbiter::Guard guard(30);Record r{};if(!guard||!mounted||slot>=kSlots||!hex(destination,64)||!uuid(album)||load(slot,r)<0||r.state!=State::Ready)return false;Member m{};int n=loadMember(slot,m);if(n==-2)return false;if(n>=0)return !strcmp(m.destination,destination)&&!strcmp(m.album,album);strcpy(m.destination,destination);strcpy(m.album,album);return saveMember(slot,m);}
bool bindAlbumMembership(unsigned slot,const char* destination,const char* album,const char* asset){SdArbiter::Guard guard(30);if(!guard||!mounted||slot>=kSlots||!hex(destination,64)||!uuid(album)||!uuid(asset))return false;char matched[37];if(!membershipCandidate(slot,destination,matched)||strcmp(matched,asset))return false;Member m{};int n=loadMember(slot,m);if(n==-2)return false;if(n>=0){if(strcmp(m.destination,destination)||strcmp(m.album,album)||(m.asset[0]&&strcmp(m.asset,asset)))return false;if(m.asset[0])return true;}strcpy(m.destination,destination);strcpy(m.album,album);strcpy(m.asset,asset);return saveMember(slot,m);}
bool reconcileMembership(unsigned slot,const char* destination,const char* album,const char* asset,bool present,uint32_t epoch){SdArbiter::Guard guard(30);if(!guard||!mounted||epoch<1700000000U||!uuid(album)||!uuid(asset))return false;char matched[37];if(!membershipCandidate(slot,destination,matched)||strcmp(matched,asset))return false;Member m{};int n=loadMember(slot,m);if(n==-2)return false;if(n<0)return present&&bindAlbumMembership(slot,destination,album,asset);if(strcmp(m.destination,destination)||strcmp(m.album,album)||(m.asset[0]&&strcmp(m.asset,asset)))return false;if(!m.asset[0])return present&&bindAlbumMembership(slot,destination,album,asset);if(present){if(!m.missingSince)return true;m.missingSince=0;return saveMember(slot,m);}if(!m.missingSince){m.missingSince=epoch;return saveMember(slot,m);}if(epoch<m.missingSince||epoch-m.missingSince<kMissingConfirmSeconds)return true;Record r{};return load(slot,r)>=0&&deleteRecord(slot,r);}
bool deletionHidden(const char* id){if(!id||!*id)return false;SdArbiter::Guard guard(30);if(!guard)return true;const size_t len=strlen(id);const uint16_t hash=idHash(id,len);unsigned slot=255;const bool local=parseId(id,slot);const uint16_t prefix=local?idHash(id+5,16):0;for(unsigned n=0;n<kDeleteSlots;++n){const auto& e=deletions[n];if(e.state&&e.state<4&&((len==36&&e.assetHash&&e.assetHash==hash)||(local&&e.localSlot==slot&&e.prefixHash==prefix))){DeleteMeta d{};if(loadDeletion(n,d)<0||!strcmp(id,d.asset)||!strcmp(id,d.localId))return true;}}return false;}
bool remoteMapped(const char* asset){SdArbiter::Guard guard(30);if(!guard||!mounted)return true;for(unsigned i=0;i<kSlots;i++)if(index_[i].state==unsigned(State::Ready)&&(index_[i].remote==2||index_[i].remote==3)){Record r{};if(load(i,r)<0)return true;if(!strcmp(r.remoteAsset,asset))return true;}return false;}
bool hasHiddenRemote(){SdArbiter::Guard guard(30);if(!guard)return true;for(const auto& e:deletions)if(e.state&&e.state<4&&e.assetHash)return true;return false;}
unsigned pendingDeletions(){unsigned n=0;for(const auto& e:deletions)if(e.state==1)++n;return n;}
unsigned blockedDeletions(){unsigned n=0;for(const auto& e:deletions)if(e.state==3||e.state==255)++n;return n;}
bool requestRemoteDeletion(const char* asset,const char* dest,const char* album){SdArbiter::Guard guard(30);if(!guard||!mounted||!uuid(asset)||!hex(dest,64)||(album[0]&&!uuid(album))||deletionHidden(asset))return false;DeleteMeta d{};d.state=1;strcpy(d.asset,asset);strcpy(d.destination,dest);strcpy(d.album,album);return freshDeletion(d);}
bool deletionSpaceAvailable(bool local){for(unsigned n=0;n<(local?kDeleteSlots:kDeletePrimary);++n)if(!deletions[n].state||deletions[n].state==4)return true;return false;}
bool requestLocalDeletion(const char* id,const char* dest,const char* album,bool& queued){SdArbiter::Guard guard(30);unsigned slot;Record r{};queued=false;if(!guard||!mounted||!matchingId(id,slot,r)||deletionHidden(id))return false;SyncMeta m{};int n=loadSync(slot,m);
  if((n==-1&&r.remoteState==0)||(n>=0&&m.state==0&&!m.attempts&&!r.remoteState))return deleteRecord(slot,r);
  // Preserve the historical destination, never substitute a changed account.
  // A corrupt/unknown destination is permanently blocked; local removal still works.
  DeleteMeta d{};d.state=1;strcpy(d.localId,id);strcpy(d.sha1,r.sha1);
  if(n<0){d.state=3;memset(d.destination,'0',64);if(r.remoteAsset[0]&&uuid(r.remoteAsset))strcpy(d.asset,r.remoteAsset);}
  else{strcpy(d.destination,m.destination);if(m.asset[0]&&uuid(m.asset))strcpy(d.asset,m.asset);}
  Member b{};int member=loadMember(slot,b);
  if(member==-2)d.state=3;
  if(member>=0){if(n<0||strcmp(b.destination,d.destination)||(b.asset[0]&&m.asset[0]&&strcmp(b.asset,m.asset)))d.state=3;else{strcpy(d.album,b.album);if(b.asset[0])strcpy(d.asset,b.asset);}}
  else if(n>=0&&strlen(dest)==64&&hex(dest,64)&&!strcmp(dest,d.destination)&&album[0]&&uuid(album))strcpy(d.album,album);
  // Empty album is an unresolved intent. It is not a wildcard; the worker
  // must resolve the exact configured name under the same destination digest.
  if(!freshDeletion(d))return false;queued=true;
  for(unsigned i=0;i<kDeleteSlots;i++)if(deletions[i].state&&deletions[i].state<4&&deletions[i].localSlot==slot&&deletions[i].prefixHash==idHash(id+5,16)){DeleteMeta durable{};if(loadDeletion(i,durable)>=0&&!strcmp(durable.localId,id)&&mirrorDeletion(i,durable))finishLocalIntent(durable);break;}return true;
}
bool nextDeletion(uint32_t epoch,const char* dest,unsigned& slot,DeleteMeta& d){SdArbiter::Guard guard(30);if(!guard||!mounted||!hex(dest,64))return false;for(unsigned i=0;i<kDeleteSlots;i++){if(deletions[i].state!=1||deletions[i].nextEpoch>epoch||deletions[i].destHash!=idHash(dest,64))continue;DeleteMeta r{};if(loadDeletion(i,r)<0||strcmp(r.destination,dest)||!mirrorDeletion(i,r)||!finishLocalIntent(r))continue;slot=i;d=r;return true;}return false;}
bool updateDeletion(unsigned slot,DeleteMeta& d,uint8_t state,const char* asset,uint32_t epoch,bool failed){SdArbiter::Guard guard(30);DeleteMeta old{};if(!guard||slot>=kDeleteSlots||loadDeletion(slot,old)<0||memcmp(&old,&d,sizeof(d))||state<1||state>4)return false;auto next=d;if(asset){if(!uuid(asset)||(d.asset[0]&&strcmp(d.asset,asset)))return false;strcpy(next.asset,asset);}next.state=state;if(state==3&&!failed){next.failures=0;next.nextEpoch=0;}if(failed){if(next.failures<5)++next.failures;next.nextEpoch=epoch+backoff(next.failures); // transient failures stay pending; capped at one retry/day per intent
  }if(!saveDeletion(slot,next))return false;d=next;return true;}
bool bindDeletionAlbum(unsigned slot,DeleteMeta& d,const char* album){SdArbiter::Guard guard(30);DeleteMeta old{};if(!guard||slot>=kDeleteSlots||!uuid(album)||d.state!=1||d.album[0]||loadDeletion(slot,old)<0||memcmp(&old,&d,sizeof(d)))return false;auto next=d;strcpy(next.album,album);if(!saveDeletion(slot,next)||!mirrorDeletion(slot,next))return false;d=next;return true;}
bool resolveDeletionChecksum(const char* dest,const char* album,const char* asset,const char* sha1){SdArbiter::Guard guard(30);if(!guard||!mounted||!hex(dest,64)||!uuid(album)||!uuid(asset)||!hex(sha1,40))return false;const uint16_t hash=idHash(sha1,40),dh=idHash(dest,64);for(unsigned n=0;n<kDeleteSlots;++n){const auto& e=deletions[n];if((e.state!=1&&e.state!=3)||e.assetHash||e.checksumHash!=hash||e.destHash!=dh)continue;DeleteMeta d{};if(loadDeletion(n,d)<0)return false;if(strcmp(d.sha1,sha1)||strcmp(d.destination,dest)||(d.album[0]&&strcmp(d.album,album)))continue;strcpy(d.asset,asset);strcpy(d.album,album);if(!saveDeletion(n,d)||!mirrorDeletion(n,d))return false;}return true;}
bool deletionDurable(unsigned slot,const DeleteMeta& d){SdArbiter::Guard guard(30);DeleteMeta old{};return guard&&slot<kDeleteSlots&&loadDeletion(slot,old)>=0&&!memcmp(&old,&d,sizeof(d));}
bool deletionCacheCandidate(unsigned slot,const char* dest,const char* album,char (&asset)[37]){SdArbiter::Guard guard(30);DeleteMeta d{};if(!guard||slot>=kDeleteSlots||deletions[slot].state!=2||loadDeletion(slot,d)<0||strcmp(d.destination,dest)||strcmp(d.album,album)||!d.asset[0])return false;strcpy(asset,d.asset);return true;}
bool clearConfirmedDeletion(unsigned slot,const char* dest,const char* album,const char* asset){SdArbiter::Guard guard(30);DeleteMeta d{};if(!guard||slot>=kDeleteSlots||loadDeletion(slot,d)<0||d.state!=2||strcmp(dest,d.destination)||strcmp(album,d.album)||strcmp(asset,d.asset))return false;return updateDeletion(slot,d,4,nullptr,0,false);}
bool maintenanceRecord(unsigned slot,MaintenanceRow& row){
  SdArbiter::Guard guard(30);if(!guard||!mounted||slot>=kSlots||index_[slot].status<0||index_[slot].state==unsigned(State::Deleted))return false;
  Record r{};if(load(slot,r)<0)return false;row={};idFor(slot,r,row.id);row.state=unsigned(r.state);row.remote=r.remoteState;
  if((r.remoteState==2||r.remoteState==3)&&uuid(r.remoteAsset))strcpy(row.asset,r.remoteAsset);
  SyncMeta m{};row.syncCopy=loadSync(slot,m);if(row.syncCopy>=0){row.syncState=m.state;row.block=m.reserved;row.attempts=m.attempts;row.failures=m.failures;row.nextEpoch=m.nextEpoch;}
  Member member{};row.bindingCopy=loadMember(slot,member);char path[64];originalPath(slot,r.kind,path);row.originalPresent=actualSize(path,r.originalBytes);return true;
}
const char* reviewRetryReason(ReviewRetry result){
  switch(result){
    case ReviewRetry::Queued:return "queued-new-verification";
    case ReviewRetry::Busy:return "busy-or-crash-latch";
    case ReviewRetry::NotFound:return "not-found";
    case ReviewRetry::NotLegacy:return "not-legacy-block";
    case ReviewRetry::Destination:return "destination-or-album-binding";
    case ReviewRetry::Integrity:return "original-or-metadata-integrity";
    case ReviewRetry::Suppressed:return "deletion-intent-present";
    default:return "durable-write-not-confirmed";
  }
}
// An owner-selected exact local record may receive a new bounded attempt
// budget. We keep the original, checksum, known asset and prior album binding.
// The ordinary worker still verifies full SHA-1/SHA-256 and authenticates the
// exact album and checksum before any POST/PUT. No legacy record is
// automatically renewed, and hard blocks are not overridden here.
ReviewRetry retryReviewedLegacy(const char* exactId,const char* destination,const char* configuredAlbum){
  SdArbiter::Guard guard(30);if(!guard||!mounted||backgroundPaused())return ReviewRetry::Busy;
  unsigned slot=0;Record r{};if(!matchingId(exactId,slot,r))return ReviewRetry::NotFound;
  SyncMeta m{};if(loadSync(slot,m)<0)return ReviewRetry::Integrity;
  if(r.remoteState!=4||!legacyBlocked(m))return ReviewRetry::NotLegacy;
  if(deletionHidden(exactId))return ReviewRetry::Suppressed;
  for(const auto& d:deletions)if(d.state==255)return ReviewRetry::Suppressed;
  if(!destination||!hex(destination,64)||strcmp(destination,m.destination))return ReviewRetry::Destination;
  Member member{};if(loadMember(slot,member)<0||strcmp(member.destination,destination)||
      (configuredAlbum&&*configuredAlbum&&strcmp(member.album,configuredAlbum))||
      (member.asset[0]&&strcmp(member.asset,m.asset)))return ReviewRetry::Destination;
  if((r.remoteAsset[0]&&strcmp(r.remoteAsset,m.asset))||(m.asset[0]&&(!uuid(m.asset)||deletionHidden(m.asset))))return ReviewRetry::Suppressed;
  char path[64];originalPath(slot,r.kind,path);if(!actualSize(path,r.originalBytes))return ReviewRetry::Integrity;
  // Record first; if sync publication fails or power is lost between writes,
  // existing nextRemote() repairs the still-blocked metadata into state 4.
  // Never claim success on an uncertain durable write.
  r.remoteState=1;if(!save(slot,r))return ReviewRetry::Storage;
  auto next=m;next.state=1;next.reserved=0;next.attempts=0;next.failures=0;next.nextEpoch=0;
  if(!saveSync(slot,next))return ReviewRetry::Storage;
  return remoteStateDurable(slot,next)?ReviewRetry::Queued:ReviewRetry::Storage;
}
bool maintenanceDelete(const char* exactId){SdArbiter::Guard guard(30);unsigned slot;Record r{};return guard&&mounted&&matchingId(exactId,slot,r)&&deleteRecord(slot,r);}
bool markViewed(const char* id){SdArbiter::Guard guard(30);Record r{};unsigned slot;if(!guard||!matchingId(id,slot,r))return false;if(r.viewed)return true;r.viewed=1;return save(slot,r);}
} // namespace localmem
