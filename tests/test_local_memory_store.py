"""Actual local SD store logic with synthetic JPEG and faulting filesystem (no real photos/network)."""
from pathlib import Path
import subprocess
from PIL import Image
ROOT=Path(__file__).resolve().parents[1]

def test_local_store_offline_power_loss_and_month_gating(tmp_path):
    src=(ROOT/'src/LocalMemoryStore.cpp').read_text()
    logic=src[src.index('namespace localmem'):]
    frame=tmp_path/'synthetic.jpg';Image.new('RGB',(320,240),(85,125,170)).save(frame,'JPEG',quality=85,progressive=False)
    code=tmp_path/'local.cpp'
    code.write_text(r'''
#include "LocalMemoryStore.h"
#include "JpegValidation.h"
#include <cassert>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <fstream>
#include <iterator>
#include <algorithm>
#include <openssl/sha.h>
using mbedtls_sha256_context=SHA256_CTX;
void mbedtls_sha256_init(SHA256_CTX*){}void mbedtls_sha256_free(SHA256_CTX*){}
int mbedtls_sha256_starts_ret(SHA256_CTX* s,int){return SHA256_Init(s)==1?0:-1;}
int mbedtls_sha256_update_ret(SHA256_CTX* s,const uint8_t* d,size_t n){return SHA256_Update(s,d,n)==1?0:-1;}
int mbedtls_sha256_finish_ret(SHA256_CTX* s,uint8_t* h){return SHA256_Final(h,s)==1?0:-1;}
void delay(unsigned){}
unsigned guardFailures=0;
struct SdArbiter{struct Guard{bool acquired;Guard(unsigned):acquired(!guardFailures){if(guardFailures)--guardFailures;}explicit operator bool(){return acquired;}};};
std::map<std::string,std::string> files;std::set<std::string> directories;bool failRename=false,tear=false;std::string removeFail,tearPath;unsigned opens=0;
struct File{std::string path;size_t off=0;bool valid=false;bool directory=false;size_t iter=0;explicit operator bool(){return valid;}
 bool isDirectory(){return directory;}const char* name(){return path.c_str();}
 File openNextFile(){if(!directory)return {};size_t n=0;for(auto& x:files)if(x.first.rfind(path+"/",0)==0&&n++==iter){++iter;return {x.first,0,true};}return {};}
 size_t size(){return files[path].size();}bool available(){return off<size();}
 size_t read(uint8_t* d,size_t n){auto& v=files[path];n=std::min(n,v.size()-off);memcpy(d,v.data()+off,n);off+=n;return n;}
 int read(){uint8_t v;return read(&v,1)==1?v:-1;}bool seek(size_t at){off=at;return at<=size();}
 size_t write(const uint8_t* d,size_t n){if(tear||path==tearPath)n/=2;files[path].append(reinterpret_cast<const char*>(d),n);return n;}
 void flush(){}void close(){valid=false;}};
constexpr int FILE_READ=0,FILE_WRITE=1;
struct SDT{File open(const char* p,int mode){++opens;if(mode==FILE_WRITE)files[p]="";if(directories.count(p))return {p,0,true,true};return {p,0,files.count(p)!=0};}bool exists(const char* p){return files.count(p)||directories.count(p);}bool mkdir(const char* p){directories.insert(p);return true;}bool remove(const char* p){if(removeFail==p)return false;return files.erase(p);}bool rename(const char* a,const char* b){if(failRename||!files.count(a)||files.count(b))return false;files[b]=files[a];files.erase(a);return true;}}SD;
struct PhotoService{static bool validateLocalFrame(const char*){return true;}};
''' +logic+r'''
int main(int argc,char** argv){using namespace localmem;assert(argc==2);std::ifstream in(argv[1],std::ios::binary);std::string jpg((std::istreambuf_iterator<char>(in)),{});assert(jpg.size()>46);
 assert(begin(true)&&summary().valid&&summary().ready==0&&opens==1);assert(nextDueMonth(2026,12,28,true)==202701);assert(nextDueMonth(2027,1,1,true)==202701);assert(nextDueMonth(1970,1,1,false)==0);
 const char sha1[]="0000000000000000000000000000000000000000";char digest[65]{};unsigned slot;bool needs;
 opens=0;files[kOriginalStage]=jpg;assert(hashFile(kOriginalStage,jpg.size(),digest));assert(stageOriginal(jpg.size(),"jpg",digest,sha1,202701,slot,needs)&&slot==0&&needs&&opens<12);
 assert(summary().incomplete==1&&files["/clock/localmem/m00.jpg"]==jpg);
 opens=0;files[kFrameStage]=jpg;assert(stageFrame(slot,jpg.size())&&summary().ready==1&&opens<20);
 char ids[64][40]{};assert(eligible(202612,ids,64)==0);assert(eligible(202701,ids,64)==1);char path[64];assert(pathForId(ids[0],path,sizeof(path))&&files[path]==jpg);assert(!pathForId("../remote",path,sizeof(path)));
 // Cold offline boot retains originals and frame; finishing gallery marks only this local ID.
 assert(begin(true)&&summary().ready==1&&eligible(202701,ids,64)==1);assert(markViewed(ids[0])&&eligible(202702,ids,64)==0);
 // New original interrupted after durable intent, before file move.
 std::string other=jpg;other[other.size()-3]^=1;files[kOriginalStage]=other;assert(hashFile(kOriginalStage,other.size(),digest));failRename=true;assert(!stageOriginal(other.size(),"jpg",digest,sha1,0,slot,needs));failRename=false;
 assert(begin(true)&&recover()&&summary().incomplete==1&&files["/clock/localmem/m01.jpg"]==other);
 files[kOriginalStage]=other;assert(stageOriginal(other.size(),"jpg",digest,sha1,0,slot,needs)&&slot==1&&needs);
 files[kFrameStage]=jpg;failRename=true;assert(!stageFrame(slot,jpg.size()));failRename=false;assert(begin(true)&&recover()&&summary().ready==2&&eligible(202701,ids,64)==1);
 assert(files["/clock/localmem/m00.jpg"]==jpg&&files["/clock/localmem/m01.jpg"]==other);
 // Background retry metadata has a separate durable generation, leaves
 // local originals/frames intact, and does not retry an uncertain POST
 // before backoff. The next eligible slot may progress independently.
 char dest[65];memset(dest,'c',64);dest[64]=0;SyncItem item{};const uint32_t epoch=1798549000;
 assert(pendingRemote()&&nextRemote(epoch,dest,item)&&item.slot==0);
 assert(remoteAdmission(64016,38900,2828));assert(!remoteAdmission(59000,38900,2828));assert(!remoteAdmission(64016,32000,2828));assert(!remoteAdmission(64016,38900,2047));
 assert(!backgroundPaused()&&beginRemoteRun(0)&&backgroundPaused());assert(!beginRemoteRun(1));
 // A watchdog/power reset before any network mutation must preserve the latch.
 assert(begin(true)&&backgroundPaused()&&!beginRemoteRun(0));assert(acknowledgeRemotePause()&&!backgroundPaused());
 tear=true;assert(!beginRemoteRun(0)&&backgroundPaused());tear=false;
 assert(begin(true)&&backgroundPaused());assert(acknowledgeRemotePause());
 failRename=true;assert(!beginRemoteRun(0)&&backgroundPaused());failRename=false;
 assert(begin(true)&&backgroundPaused());assert(acknowledgeRemotePause());
 assert(beginRemoteRun(0));
 // Failure before any HTTP mutation: attempts stay zero, retry time survives reboot.
 assert(deferRemote(item.slot,item.meta,epoch)&&item.meta.state==0&&item.meta.attempts==0&&item.meta.nextEpoch==epoch+300);
 assert(remoteStateDurable(item.slot,item.meta));
 // The old whole-struct comparison rejected irrelevant padding in the
 // in-memory expectation despite the exact CRC-validated stored fields.
 SyncMeta padded=item.meta;constexpr size_t endAsset=offsetof(SyncMeta,asset)+sizeof(padded.asset);
 static_assert(endAsset<offsetof(SyncMeta,crc),"fixture needs padding");reinterpret_cast<uint8_t*>(&padded)[endAsset]^=0x5a;
 assert(memcmp(&padded,&item.meta,sizeof(padded))!=0&&sameSync(padded,item.meta)&&remoteStateDurable(item.slot,padded));
 // Bounded retry only reads: temporary lock failure recovers, persistent
 // lock failure is explicitly diagnosed and leaves run latch intact.
 auto unchanged=files;guardFailures=2;assert(verifyRemoteStateWithRetry(item.slot,item.meta)==RemoteVerify::Ok&&files==unchanged);
 guardFailures=3;assert(verifyRemoteStateWithRetry(item.slot,item.meta)==RemoteVerify::Lock&&files==unchanged&&backgroundPaused());
 SyncMeta wrongMeta=item.meta;wrongMeta.nextEpoch++;assert(verifyRemoteStateWithRetry(item.slot,wrongMeta)==RemoteVerify::SyncMismatch&&files==unchanged);
 assert(finishRemoteRun());assert(begin(true)&&!backgroundPaused());
 SyncItem ready{};assert(nextRemote(epoch,dest,ready)&&ready.slot==1);assert(nextRemote(epoch+300,dest,item)&&item.slot==0&&item.meta.attempts==0);
 assert(beginRemoteRun(0));
 assert(updateRemote(item.slot,item.meta,1,nullptr,true)&&item.meta.attempts==1);
 assert(deferRemote(item.slot,item.meta,epoch+300)&&item.meta.nextEpoch==epoch+2100);
 assert(remoteStateDurable(item.slot,item.meta)&&finishRemoteRun()&&!backgroundPaused());assert(begin(true)&&!backgroundPaused());
 // Actual retained latch and exact metadata survive a terminal cleanup failure.
 assert(beginRemoteRun(0));removeFail="/clock/localmem/.remote-run";
 assert(!finishRemoteRun()&&backgroundPaused());assert(begin(true)&&backgroundPaused());assert(!acknowledgeRemotePause()&&backgroundPaused());
 removeFail.clear();assert(acknowledgeRemotePause()&&!backgroundPaused());SyncItem retry{};assert(nextRemote(epoch,dest,retry,false,true)&&retry.slot==0&&retry.meta.state==1&&retry.meta.attempts==1);
 // Isolated fixture snapshot: HTTP asset accepted, sync journal saved, but
 // local record write torn. Real durable-state check fails and latch survives.
 auto fixtureFiles=files;assert(beginRemoteRun(0));Record oldRecord{};const int oldCopy=load(0,oldRecord);assert(oldCopy>=0);char tornRecord[64];recordPath(0,oldCopy==0?1:0,tornRecord);tearPath=tornRecord;
 const char accepted[]="aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa";
 assert(!updateRemote(0,retry.meta,2,accepted,false)&&retry.meta.state==2&&verifyRemoteStateWithRetry(0,retry.meta)==RemoteVerify::RecordState);tearPath.clear();
 assert(begin(true)&&backgroundPaused());assert(acknowledgeRemotePause());SyncItem reconcile{};assert(nextRemote(epoch,dest,reconcile,false,true)&&reconcile.slot==0&&reconcile.meta.state==2&&!strcmp(reconcile.meta.asset,accepted)&&reconcile.meta.attempts==1);assert(files["/clock/localmem/m00.jpg"]==jpg);
 // Restore only the synthetic in-memory test fixture for the earlier cases.
 files=fixtureFiles;assert(begin(true)&&!backgroundPaused());

 SyncItem second{};assert(nextRemote(epoch,dest,second)&&second.slot==1);
 const char id[]="11111111-1111-1111-1111-111111111111";
 assert(updateRemote(second.slot,second.meta,2,id,false));assert(updateRemote(second.slot,second.meta,3,id,false));assert(remoteStateDurable(second.slot,second.meta));
 // Each terminal failure identifies the exact condition without modifying files.
 auto intact=files;for(unsigned c=0;c<2;++c){char name[64];syncPath(1,c,name);files.erase(name);}assert(verifyRemoteStateWithRetry(1,second.meta)==RemoteVerify::SyncRead);files=intact;
 for(unsigned c=0;c<2;++c){char name[64];recordPath(1,c,name);files.erase(name);}assert(verifyRemoteStateWithRetry(1,second.meta)==RemoteVerify::RecordRead);files=intact;
 Record mismatch{};assert(load(1,mismatch)>=0);strcpy(mismatch.remoteAsset,"bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb");assert(save(1,mismatch)&&verifyRemoteStateWithRetry(1,second.meta)==RemoteVerify::RecordAsset);files=intact;assert(begin(true));
 assert(remoteStateDurable(second.slot,second.meta));
 char mapped[64][37];assert(remoteMappings(mapped,64)==1&&!strcmp(mapped[0],id));assert(!nextRemote(epoch,dest,item));
 assert(begin(true)&&nextRemote(epoch+2100,dest,item)&&item.slot==0&&item.meta.attempts==1&&item.meta.state==1);
 assert(!nextRemote(epoch+2100,dest,item,true)); // natural expiry cannot retry uncertainty
 assert(!nextRemote(epoch,dest,item,false,false));assert(nextRemote(epoch,dest,item,false,true)&&item.meta.state==1); // explicit close can recheck via checksum, no change to nextEpoch
 assert(pendingRemoteCount()==1);
 assert(files["/clock/localmem/m00.jpg"]==jpg&&files["/clock/localmem/m01.jpg"]==other&&files.count("/clock/localmem/m01-frame.jpg"));
 assert(galleryCount(false)==1&&galleryCount(true)==1);const char* status=nullptr;char localId[40]{};assert(galleryItem(0,true,localId,status)&&!strcmp(status,"V albumu"));assert(galleryItem(0,false,localId,status)&&!strcmp(status,"Shranjeno na uri"));
 MaintenanceRow a{},b{};assert(maintenanceRecord(0,a)&&maintenanceRecord(1,b)&&!strcmp(b.asset,id));assert(!maintenanceDelete("L-01-000000000000000000000000"));
 const char album[]="22222222-2222-2222-2222-222222222222",wrong[]="33333333-3333-3333-3333-333333333333";char otherDest[65];memset(otherDest,'d',64);otherDest[64]=0;
 // A legacy confirmed asset absent from a complete snapshot has no binding:
 // never guess which album it belonged to. Bind only on observed presence.
 assert(!reconcileMembership(1,dest,album,id,false,epoch+3000)&&summary().ready==2);
 assert(reconcileMembership(1,dest,album,id,true,epoch+3000));
 assert(!reconcileMembership(1,otherDest,album,id,false,epoch+3300));assert(!reconcileMembership(1,dest,wrong,id,false,epoch+3300));
 assert(reconcileMembership(1,dest,album,id,false,epoch+3300)&&summary().ready==2);
 assert(reconcileMembership(1,dest,album,id,true,epoch+3600)&&summary().ready==2);
 assert(reconcileMembership(1,dest,album,id,false,epoch+4000)&&summary().ready==2);
 assert(begin(true)&&reconcileMembership(1,dest,album,id,false,epoch+4299)&&summary().ready==2);
 // Simulate failed physical cleanup after mirrored durable tombstone; the
 // original is still present but hidden and cannot be requeued.
 removeFail="/clock/localmem/m01.jpg";
 assert(reconcileMembership(1,dest,album,id,false,epoch+4300)&&summary().ready==1&&files.count("/clock/localmem/m01.jpg"));
 assert(!pathForId(b.id,path,sizeof(path))&&!maintenanceRecord(1,b)&&remoteMappings(mapped,64)==0);
 removeFail.clear();assert(begin(true)&&summary().ready==1&&!files.count("/clock/localmem/m01.jpg")&&!files.count("/clock/localmem/m01-frame.jpg"));
 assert(maintenanceDelete(a.id)&&summary().ready==0&&!pendingRemote());assert(!maintenanceDelete(a.id));
 // Reuse a fully cleaned tombstoned slot only for a new explicit upload.
 files[kOriginalStage]=jpg;assert(hashFile(kOriginalStage,jpg.size(),digest));assert(stageOriginal(jpg.size(),"jpg",digest,sha1,202702,slot,needs)&&slot==0&&needs);files[kFrameStage]=jpg;assert(stageFrame(slot,jpg.size())&&summary().ready==1&&pendingRemote());


 // Explicit local-only removal is immediate and does not enqueue a network mutation.
 MaintenanceRow local{};assert(maintenanceRecord(0,local));bool queued=true;assert(requestLocalDeletion(local.id,"","",queued)&&!queued&&!pendingDeletions()&&summary().ready==0);
 // Unsure whether an upload succeeded: persist exact checksum and album before hiding; reboot preserves.
 files[kOriginalStage]=jpg;assert(hashFile(kOriginalStage,jpg.size(),digest));assert(stageOriginal(jpg.size(),"jpg",digest,sha1,202702,slot,needs));files[kFrameStage]=jpg;assert(stageFrame(slot,jpg.size()));assert(maintenanceRecord(slot,local));
 assert(nextRemote(epoch,dest,item)&&updateRemote(slot,item.meta,1,nullptr,true));assert(summary().ready==1);
 tear=true;assert(!requestLocalDeletion(local.id,dest,album,queued)&&summary().ready==1);tear=false;assert(begin(true));
 tearPath="/clock/localmem/d01.b";assert(requestLocalDeletion(local.id,otherDest,"",queued)&&queued&&summary().ready==0&&deletionHidden(local.id));assert(files.count("/clock/localmem/m00.jpg"));tearPath.clear();assert(begin(true)&&!files.count("/clock/localmem/m00.jpg")&&pendingDeletions()==1&&!pendingRemote());
 DeleteMeta del{};unsigned ds=99;assert(!nextDeletion(epoch,otherDest,ds,del));assert(nextDeletion(epoch,dest,ds,del)&&!del.asset[0]&&!del.album[0]&&!strcmp(del.sha1,sha1));assert(bindDeletionAlbum(ds,del,album)&&!strcmp(del.album,album));assert(!bindDeletionAlbum(ds,del,wrong));
 assert(updateDeletion(ds,del,1,id,0,false)&&deletionHidden(id));assert(updateDeletion(ds,del,1,nullptr,epoch,true)&&del.nextEpoch==epoch+300);assert(begin(true)&&!nextDeletion(epoch,dest,ds,del)&&nextDeletion(epoch+300,dest,ds,del));
 // Beyond five failed offline attempts, the deletion remains durable and
 // daily-capped until connectivity returns; no automatic reactivation of blocked state.
 uint32_t due=del.nextEpoch;for(unsigned failure=2;failure<=8;++failure){assert(updateDeletion(ds,del,1,nullptr,due,true)&&del.state==1&&del.failures==std::min(failure,5U)&&del.nextEpoch==due+backoff(failure));due=del.nextEpoch;assert(begin(true)&&!nextDeletion(due-1,dest,ds,del)&&nextDeletion(due,dest,ds,del));}
 assert(updateDeletion(ds,del,2,nullptr,0,false)&&deletionDurable(ds,del)&&!pendingDeletions()&&deletionHidden(id));
 assert(!clearConfirmedDeletion(ds,otherDest,album,id));assert(!clearConfirmedDeletion(ds,dest,wrong,id));assert(clearConfirmedDeletion(ds,dest,album,id)&&!deletionHidden(id));assert(begin(true)&&!deletionHidden(id));
 // Remote-only cache member: precise UUID suppression, blocked permission retained, no other asset hidden.
 assert(requestRemoteDeletion(id,dest,album)&&deletionHidden(id)&&!deletionHidden(wrong));assert(!requestRemoteDeletion(id,dest,album));assert(begin(true)&&nextDeletion(epoch,dest,ds,del));assert(updateDeletion(ds,del,3,nullptr,0,false)&&blockedDeletions()>=1&&!pendingDeletions()&&deletionHidden(id));
 // Fill the normal remote-only journal; local uncertain deletions may spill into reserved capacity.
 for(unsigned k=0;k<kDeletePrimary;++k){char assetId[37];snprintf(assetId,sizeof(assetId),"%08x-aaaa-bbbb-cccc-123456789abc",k+100);if(!requestRemoteDeletion(assetId,dest,album))break;}
 // Previous torn intent may be unreadable: never automatically upload while target is unknown.
 assert(deletionSpaceAvailable());assert(begin(true));
 bool hadCorrupt=false;for(unsigned i=0;i<kDeleteSlots;i++)if(deletions[i].state==255){hadCorrupt=true;char p[64];for(unsigned c=0;c<2;c++){deletionPath(i,c,p);files.erase(p);}}
 assert(hadCorrupt);assert(!nextRemote(epoch,dest,item));assert(begin(true));
 for(unsigned k=0;k<kDeletePrimary;++k){char assetId[37];snprintf(assetId,sizeof(assetId),"%08x-aaaa-bbbb-cccc-123456789abc",k+1000);if(!requestRemoteDeletion(assetId,dest,album))break;}
 std::string unique=jpg+"synthetic unique";files[kOriginalStage]=unique;assert(hashFile(kOriginalStage,unique.size(),digest));assert(stageOriginal(unique.size(),"jpg",digest,sha1,202702,slot,needs));files[kFrameStage]=jpg;assert(stageFrame(slot,jpg.size()));assert(maintenanceRecord(slot,local));assert(nextRemote(epoch,dest,item)&&updateRemote(slot,item.meta,1,nullptr,true));assert(requestLocalDeletion(local.id,dest,"",queued)&&queued&&summary().ready==0);assert(files.count("/clock/localmem/d64.a"));assert(begin(true)&&deletionHidden(local.id)&&!pendingRemote());
 char decoded[41]{};assert(checksumHex("AAAAAAAAAAAAAAAAAAAAAAAAAAA=",decoded)&&!strcmp(decoded,sha1));assert(!checksumHex("AAAAAAAAAAAAAAAAAAAAAAAAAAB=",decoded));assert(!checksumHex("not-a-checksum",decoded));
 char recoveredAsset[]="eeeeeeee-ffff-aaaa-bbbb-cccccccccccc";assert(resolveDeletionChecksum(otherDest,album,recoveredAsset,sha1)&&!deletionHidden(recoveredAsset));assert(resolveDeletionChecksum(dest,album,recoveredAsset,sha1)&&deletionHidden(recoveredAsset));assert(begin(true)&&deletionHidden(recoveredAsset));
 // 128-entry durable bound including three-digit filenames; never-sent local delete remains available.
 for(unsigned k=0;k<kDeleteSlots;++k){DeleteMeta d{};d.state=1;snprintf(d.localId,sizeof(d.localId),"L-00-%024x",k+10000);strcpy(d.destination,dest);strcpy(d.sha1,sha1);if(!freshDeletion(d))break;}
 assert(!deletionSpaceAvailable()&&!deletionSpaceAvailable(false));assert(begin(true)&&!deletionSpaceAvailable());assert(files.count("/clock/localmem/d127.a"));
 std::string last=jpg+"last never sent";files[kOriginalStage]=last;assert(hashFile(kOriginalStage,last.size(),digest));assert(stageOriginal(last.size(),"jpg",digest,sha1,202702,slot,needs));files[kFrameStage]=jpg;assert(stageFrame(slot,jpg.size())&&maintenanceRecord(slot,local));assert(requestLocalDeletion(local.id,"","",queued)&&!queued);
 std::string uncertain=jpg+"reserved full uncertain";files[kOriginalStage]=uncertain;assert(hashFile(kOriginalStage,uncertain.size(),digest));assert(stageOriginal(uncertain.size(),"jpg",digest,sha1,202702,slot,needs));files[kFrameStage]=jpg;assert(stageFrame(slot,jpg.size())&&maintenanceRecord(slot,local));assert(recordRemoteAlbum(slot,dest,album));assert(!recordRemoteAlbum(slot,dest,wrong));assert(begin(true)&&nextRemote(epoch,dest,item)&&updateRemote(slot,item.meta,1,nullptr,true));assert(!requestLocalDeletion(local.id,dest,"",queued)&&summary().ready==1&&files.count("/clock/localmem/m00.jpg"));
 // Durable exhausted classification and exact one-round renewal.
 files.clear();directories.clear();assert(begin(true));
 files[kOriginalStage]=jpg;assert(hashFile(kOriginalStage,jpg.size(),digest));assert(stageOriginal(jpg.size(),"jpg",digest,sha1,202702,slot,needs));files[kFrameStage]=jpg;assert(stageFrame(slot,jpg.size()));
 assert(recordRemoteAlbum(slot,dest,album)&&nextRemote(epoch,dest,item));
 for(unsigned i=0;i<5;++i)assert(updateRemote(slot,item.meta,1,nullptr,true));
 assert(!updateRemote(slot,item.meta,1,nullptr,true));assert(updateRemote(slot,item.meta,4,nullptr,false,RemoteBlock::RetryExhausted));assert(begin(true)&&remoteSummary().blocked==1&&!pendingRemote());
 assert(!nextRemote(epoch,dest,item));assert(nextRemote(epoch,dest,item,false,true));assert(exhaustedBlocked(item.meta));
 assert(!updateRemote(slot,item.meta,1,nullptr,true));assert(updateRemote(slot,item.meta,1,nullptr,true,RemoteBlock::Hard,true));assert(item.meta.attempts==1&&item.meta.state==1&&remoteStateDurable(slot,item.meta));
 assert(updateRemote(slot,item.meta,4,nullptr,false,RemoteBlock::Hard,true));assert(!nextRemote(epoch,dest,item,false,true));assert(remoteSummary().blocked==1);
 // Review is exact, owner initiated and destination-bound. No hard or automated legacy reset.
 assert(maintenanceRecord(slot,local)&&local.block==uint8_t(RemoteBlock::Hard));
 assert(retryReviewedLegacy(local.id,dest,album)==ReviewRetry::NotLegacy);
 assert(loadSync(slot,item.meta)>=0&&updateRemote(slot,item.meta,4,nullptr,false,RemoteBlock::LegacyOrNone));
 assert(maintenanceRecord(slot,local)&&local.block==0&&local.syncState==4&&local.bindingCopy>=0&&local.originalPresent);
 assert(!nextRemote(epoch,dest,item));
 assert(retryReviewedLegacy("L-00-000000000000000000000000",dest,album)==ReviewRetry::NotFound);
 assert(retryReviewedLegacy(local.id,otherDest,album)==ReviewRetry::Destination);
 assert(retryReviewedLegacy(local.id,dest,wrong)==ReviewRetry::Destination);
 assert(beginRemoteRun(slot));assert(retryReviewedLegacy(local.id,dest,album)==ReviewRetry::Busy);assert(finishRemoteRun());
 // An interrupted record-first reset is repaired back to blocked by the ordinary selector.
 assert(loadSync(slot,item.meta)>=0);char syncTarget[64];syncPath(slot,loadSync(slot,item.meta)==0?1:0,syncTarget);tearPath=syncTarget;
 assert(retryReviewedLegacy(local.id,dest,album)==ReviewRetry::Storage);tearPath.clear();
 assert(begin(true)&&!nextRemote(epoch,dest,item));assert(maintenanceRecord(slot,local)&&local.remote==4);
 assert(retryReviewedLegacy(local.id,dest,album)==ReviewRetry::Queued);
 assert(begin(true)&&nextRemote(epoch,dest,item)&&item.meta.state==1&&item.meta.attempts==0&&item.meta.nextEpoch==0&&item.meta.failures==0);
 assert(files["/clock/localmem/m00.jpg"]==jpg&&files.count("/clock/localmem/m00-frame.jpg"));
 assert(retryReviewedLegacy(local.id,dest,album)==ReviewRetry::NotLegacy);
 // Deliberately force 16-bit fingerprint collisions, then prove exact
 // SD identities decide visibility and no unrelated photograph is hidden.
 files.clear();directories.clear();assert(begin(true));
 char first[37]="12345678-2222-3333-4444-555555555555",collision[37]{};bool found=false;for(unsigned i=0;i<1000000&&!found;++i){snprintf(collision,sizeof(collision),"%08x-2222-3333-4444-555555555555",i);found=strcmp(first,collision)&&idHash(first,36)==idHash(collision,36);}assert(found);assert(requestRemoteDeletion(first,dest,album)&&deletionHidden(first)&&!deletionHidden(collision));
 files[kOriginalStage]=jpg;assert(hashFile(kOriginalStage,jpg.size(),digest));assert(stageOriginal(jpg.size(),"jpg",digest,sha1,202702,slot,needs));files[kFrameStage]=jpg;assert(stageFrame(slot,jpg.size())&&maintenanceRecord(slot,local));
 char prefix[25]{};found=false;for(unsigned i=0;i<1000000&&!found;++i){snprintf(prefix,sizeof(prefix),"%016x%08x",i,9);found=memcmp(prefix,digest,24)&&idHash(prefix,16)==idHash(digest,16);}assert(found);DeleteMeta fake{};fake.state=1;snprintf(fake.localId,sizeof(fake.localId),"L-%02u-%.24s",slot,prefix);strcpy(fake.destination,dest);strcpy(fake.sha1,sha1);assert(freshDeletion(fake)&&summary().ready==1&&!deletionHidden(local.id)&&galleryCount(true)==1);assert(begin(true)&&summary().ready==1&&!deletionHidden(local.id));
 Summary full{};full.valid=true;full.used=kSlots;assert(!admit(full,46,1000000000));Summary huge{};huge.valid=true;huge.bytes=kMaxTotal;assert(!admit(huge,46,1000000000));Summary empty{};empty.valid=true;assert(!admit(empty,46,kReserve));
}
''')
    subprocess.run(['g++','-std=c++17','-Wno-deprecated-declarations','-I',str(ROOT/'include'),str(code),str(ROOT/'src/JpegValidation.cpp'),'-lcrypto','-o',str(tmp_path/'local')],check=True)
    subprocess.run([str(tmp_path/'local'),str(frame)],check=True)
