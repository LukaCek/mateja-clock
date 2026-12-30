#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
namespace localmem {
constexpr unsigned kSlots=64;
constexpr uint32_t kMaxOriginal=12U*1024U*1024U,kMaxFrame=128U*1024U,kMaxTotal=256U*1024U*1024U,kReserve=16U*1024U*1024U;
constexpr char kOriginalStage[]="/clock/.local-original.part",kFrameStage[]="/clock/.local-frame.part";
enum class State:uint8_t { OriginalIntent=1, AwaitFrame, FrameIntent, Ready, Deleted };
struct Record {uint32_t magic,version,generation,originalBytes,frameBytes,dueMonth;State state;uint8_t kind,viewed,remoteState;char digest[65],sha1[41],frameDigest[65],remoteAsset[37];uint32_t crc;};
struct Summary {unsigned ready=0,incomplete=0,used=0,damaged=0;uint64_t bytes=0;bool valid=false;};
inline uint32_t crc32(const void* ptr,size_t n){uint32_t c=~0U;auto p=static_cast<const uint8_t*>(ptr);while(n--){c^=*p++;for(int i=0;i<8;i++)c=(c>>1)^((0U-(c&1U))&0xedb88320U);}return ~c;}
inline bool hex(const char* x,size_t len){if(x[len])return false;for(size_t i=0;i<len;i++)if(!((x[i]>='0'&&x[i]<='9')||(x[i]>='a'&&x[i]<='f')))return false;return true;}
inline bool uuid(const char* x){if(x[36])return false;for(unsigned i=0;i<36;i++){const char c=x[i];if(i==8||i==13||i==18||i==23){if(c!='-')return false;}else if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return false;}return true;}
// Immich metadata carries a Base64 SHA-1; accept canonical exact 20 bytes (or hex).
inline bool checksumHex(const char* x,char (&out)[41]){if(!x)return false;const size_t n=strlen(x);if(n==40&&hex(x,40)){memcpy(out,x,41);return true;}if(n!=28||x[27]!='=')return false;auto value=[](char c)->int{return c>='A'&&c<='Z'?c-'A':c>='a'&&c<='z'?c-'a'+26:c>='0'&&c<='9'?c-'0'+52:c=='+'?62:c=='/'?63:-1;};uint32_t acc=0;unsigned bits=0,bytes=0;constexpr char chars[]="0123456789abcdef";for(unsigned i=0;i<27;++i){int v=value(x[i]);if(v<0)return false;acc=(acc<<6)|unsigned(v);bits+=6;if(bits>=8){bits-=8;const unsigned b=(acc>>bits)&255U;if(bytes>=20)return false;out[bytes*2]=chars[b>>4];out[bytes*2+1]=chars[b&15];++bytes;}}out[40]=0;return bytes==20&&(acc&((1U<<bits)-1))==0;}
inline bool valid(const Record& r){const unsigned s=unsigned(r.state);return r.magic==0x4c4d4431U&&r.version==1&&r.generation&&r.crc==crc32(&r,offsetof(Record,crc))&&s>=1&&s<=5&&r.originalBytes>=46&&r.originalBytes<=kMaxOriginal&&r.frameBytes<=kMaxFrame&&(s<3||(r.frameBytes>=46&&hex(r.frameDigest,64)))&&(r.kind==1||r.kind==2)&&r.viewed<=1&&r.remoteState<=4&&((r.remoteState!=2&&r.remoteState!=3)||uuid(r.remoteAsset))&&hex(r.digest,64)&&hex(r.sha1,40)&&(r.dueMonth==0||(r.dueMonth>=200001&&r.dueMonth%100>=1&&r.dueMonth%100<=12));}
inline void seal(Record& r,uint32_t generation){r.magic=0x4c4d4431U;r.version=1;r.generation=generation;r.crc=crc32(&r,offsetof(Record,crc));}
inline int nextDueMonth(int year,int month,int day,bool validDate){if(!validDate||month<1||month>12||year<2000||day<1||day>31)return 0;if(day>=11){if(++month>12){month=1;++year;}}return year*100+month;}
inline bool due(const Record& r,int month){return r.state==State::Ready&&!r.viewed&&month>0&&(!r.dueMonth||r.dueMonth<=uint32_t(month));}
inline bool admit(const Summary& s,uint32_t n,uint64_t free){return s.valid&&s.used<kSlots&&n>=46&&n<=kMaxOriginal&&s.bytes+n+kMaxFrame<=kMaxTotal&&free>=s.bytes+n+kMaxFrame+kReserve;}
// Remote-copy metadata is separate from the immutable local-memory record
// format. State: 0 queued, 1 uncertain, 2 asset confirmed, 3 done, 4 blocked.
// The previously zero reserved byte is a backwards-compatible block reason.
// Older firmware still regards all state-4 records as blocked, safely.
enum class RemoteBlock:uint8_t { LegacyOrNone=0, RetryExhausted=1, Hard=2 };
constexpr unsigned kRemoteAttempts=5;
struct SyncMeta {uint32_t magic,version,generation,nextEpoch;uint8_t state,attempts,failures,reserved;char destination[65],asset[37];uint32_t crc;};
struct SyncItem {unsigned slot;Record memory;SyncMeta meta;char path[64];};
inline bool validSync(const SyncMeta& m){return m.magic==0x4c4d5331U&&m.version==1&&m.generation&&m.crc==crc32(&m,offsetof(SyncMeta,crc))&&m.state<=4&&m.reserved<=uint8_t(RemoteBlock::Hard)&&(m.state==4||m.reserved==0)&&m.attempts<=kRemoteAttempts&&m.failures<=16&&hex(m.destination,64)&&((m.state!=2&&m.state!=3)||uuid(m.asset));}
inline bool legacyBlocked(const SyncMeta& m){return m.state==4&&m.reserved==uint8_t(RemoteBlock::LegacyOrNone);}
inline bool exhaustedBlocked(const SyncMeta& m){return m.state==4&&m.reserved==uint8_t(RemoteBlock::RetryExhausted)&&m.attempts==kRemoteAttempts;}
inline bool explicitBudgetRenewable(const SyncMeta& m){return m.attempts==kRemoteAttempts&&(m.state<3||exhaustedBlocked(m));}
inline void sealSync(SyncMeta& m,uint32_t generation){m.magic=0x4c4d5331U;m.version=1;m.generation=generation;m.crc=crc32(&m,offsetof(SyncMeta,crc));}
inline uint32_t backoff(unsigned failures){return failures<=1?300:failures==2?1800:failures==3?7200:failures==4?21600:86400;}
// Fail-closed durable run latch. A stale/partial latch after any reset
// pauses autonomous network activity, preserving local data and queue state.
bool backgroundPaused();bool beginRemoteRun(unsigned slot);bool finishRemoteRun();bool acknowledgeRemotePause();
// Both copies are independently CRC-validated. Compare only serialized
// fields, not compiler padding, when comparing an in-memory expectation.
inline bool sameSync(const SyncMeta& a,const SyncMeta& b){return a.magic==b.magic&&a.version==b.version&&a.generation==b.generation&&a.nextEpoch==b.nextEpoch&&a.state==b.state&&a.attempts==b.attempts&&a.failures==b.failures&&a.reserved==b.reserved&&!memcmp(a.destination,b.destination,sizeof(a.destination))&&!memcmp(a.asset,b.asset,sizeof(a.asset))&&a.crc==b.crc;}
enum class RemoteVerify:uint8_t{Ok,Lock,Unavailable,SyncRead,SyncMismatch,RecordRead,RecordState,RecordAsset};
RemoteVerify verifyRemoteState(unsigned slot,const SyncMeta& meta);
RemoteVerify verifyRemoteStateWithRetry(unsigned slot,const SyncMeta& meta);
bool remoteStateDurable(unsigned slot,const SyncMeta& meta);
constexpr uint32_t kRemoteTlsFree=60U*1024U,kRemoteTlsLargest=34U*1024U;
constexpr uint32_t kRemoteStackFree=2048U;
inline bool remoteAdmission(uint32_t free,uint32_t largest,uint32_t stack){return free>=kRemoteTlsFree&&largest>=kRemoteTlsLargest&&stack>=kRemoteStackFree;}
bool pendingRemote();unsigned pendingRemoteCount();
struct RemoteSummary {unsigned unconfirmed=0,blocked=0;};
RemoteSummary remoteSummary();
bool nextRemote(uint32_t epoch,const char* destination,SyncItem& item,bool avoidUncertain=false,bool bypassBackoff=false,uint64_t skipped=0);
bool updateRemote(unsigned slot,SyncMeta& meta,uint8_t state,const char* asset,bool attempt,RemoteBlock block=RemoteBlock::Hard,bool explicitRound=false,bool legacyConfirmed=false);
bool deferRemote(unsigned slot,SyncMeta& meta,uint32_t epoch);
bool begin(bool mounted);bool recover();Summary summary();
bool stageOriginal(uint32_t bytes,const char* extension,const char* digest,const char* sha1,int dueMonth,unsigned& slot,bool& needsFrame);
bool stageFrame(unsigned slot,uint32_t bytes);
bool awaitingFrame(unsigned slot);
bool isLocalId(const char* id);
bool pathForId(const char* id,char* path,size_t capacity);
unsigned eligible(int month,char ids[][40],unsigned capacity);
bool galleryItem(unsigned ordinal,char (&id)[40],const char*& status); // legacy all
bool galleryItem(unsigned ordinal,bool prepared,char (&id)[40],const char*& status);
unsigned galleryCount(bool prepared);
// Membership is independently bound to the exact resolved album and account.
// A legacy confirmed record without a binding can bind only on observed presence.
constexpr uint32_t kMissingConfirmSeconds=300;
bool recordRemoteAlbum(unsigned slot,const char* destination,const char* album);
bool bindAlbumMembership(unsigned slot,const char* destination,const char* album,const char* asset);
bool membershipCandidate(unsigned slot,const char* destination,char (&asset)[37]);
bool reconcileMembership(unsigned slot,const char* destination,const char* album,const char* asset,bool present,uint32_t epoch);
// Explicit per-photo album removal. Independent dual-copy journal preserves
// exact identity after the local original/frame have been reclaimed.
constexpr unsigned kDeleteSlots=128; // 64 ordinary + 64 deferred local-intent slots
constexpr unsigned kDeletePrimary=64;
struct DeleteMeta {uint32_t magic,version,generation,nextEpoch;uint8_t state,failures;char localId[40],destination[65],album[37],asset[37],sha1[41];uint32_t crc;};
// 1 pending, 2 confirmed, 3 blocked, 4 cleared after authoritative cache refresh.
inline bool validDeletion(const DeleteMeta& d){return d.magic==0x4c4d4432U&&d.version==1&&d.generation&&d.crc==crc32(&d,offsetof(DeleteMeta,crc))&&d.state>=1&&d.state<=4&&d.failures<=5&&hex(d.destination,64)&&((d.album[0]&&uuid(d.album))||(!d.album[0]&&(d.state==1||d.state==3)))&&((d.asset[0]&&uuid(d.asset))||(!d.asset[0]&&hex(d.sha1,40)))&&(!d.localId[0]||(d.localId[29]==0&&!memcmp(d.localId,"L-",2)&&hex(d.localId+5,24)));}
inline void sealDeletion(DeleteMeta& d,uint32_t generation){d.magic=0x4c4d4432U;d.version=1;d.generation=generation;d.crc=crc32(&d,offsetof(DeleteMeta,crc));}
bool requestLocalDeletion(const char* exactId,const char* destination,const char* album,bool& queued);
bool requestRemoteDeletion(const char* asset,const char* destination,const char* album);
bool deletionHidden(const char* id);bool remoteMapped(const char* asset);bool hasHiddenRemote();unsigned pendingDeletions();unsigned blockedDeletions();
bool nextDeletion(uint32_t epoch,const char* destination,unsigned& slot,DeleteMeta& d);
bool updateDeletion(unsigned slot,DeleteMeta& d,uint8_t state,const char* asset,uint32_t epoch,bool failed);
bool bindDeletionAlbum(unsigned slot,DeleteMeta& d,const char* album);
bool deletionDurable(unsigned slot,const DeleteMeta& d);
bool deletionSpaceAvailable(bool local=true);
bool resolveDeletionChecksum(const char* destination,const char* album,const char* asset,const char* sha1);
bool deletionCacheCandidate(unsigned slot,const char* destination,const char* album,char (&asset)[37]);
bool clearConfirmedDeletion(unsigned slot,const char* destination,const char* album,const char* asset);
struct MaintenanceRow {char id[40],asset[37];uint8_t state,remote;
  int8_t syncCopy,bindingCopy;uint8_t syncState,block,attempts,failures;uint32_t nextEpoch;bool originalPresent;};
enum class ReviewRetry { Queued, Busy, NotFound, NotLegacy, Destination, Integrity, Suppressed, Storage };
const char* reviewRetryReason(ReviewRetry result);
ReviewRetry retryReviewedLegacy(const char* exactId,const char* destination,const char* configuredAlbum);
bool maintenanceRecord(unsigned slot,MaintenanceRow& row);
bool maintenanceDelete(const char* exactId);
unsigned remoteMappings(char ids[][37],unsigned capacity);
bool markViewed(const char* id);
}
