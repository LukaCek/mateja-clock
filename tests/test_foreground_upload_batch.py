from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_foreground_batch_policy_and_scheduler(tmp_path):
 src=(ROOT/'src/PortalServices.cpp').read_text();methods=src[src.index('void PortalServices::requestUploadBatch('):src.index('void PortalServices::prepareLocal()')]
 unit=tmp_path/'batch.cpp';unit.write_text(r'''
#include <cassert>
#include <cstring>
#include <cstdio>
#include <memory>
#include <atomic>
#include "PortalServices.h"
#include "LocalMemoryStore.h"
#include "LocalUploadBatch.h"
#include "DiagnosticLog.h"
uint32_t t=10;uint32_t millis(){return t;}
struct SerialT{template<class... A>void printf(const char*,A...){ }void println(const char*){}}Serial;
struct TimeService{struct Snapshot{bool valid=true;uint32_t epochSeconds=1800000000U;} s;const Snapshot& snapshot(){return s;}bool connected=true;bool wifiConnected(){return connected;}} testClock;
enum class NetworkOwner{None,LocalMemory};struct Lease{NetworkOwner n=NetworkOwner::None;NetworkOwner owner(){return n;}bool acquire(NetworkOwner x){if(n!=NetworkOwner::None)return false;n=x;return true;}void release(NetworkOwner){n=NetworkOwner::None;}} lease;Lease& networkLease(){return lease;}
struct Photos{bool valid=true;};Photos storedPhotos(){return {};};void destinationDigest(const Photos&,char (&d)[65]){memset(d,'0',64);d[64]=0;}void mbedtls_platform_zeroize(void* p,size_t n){memset(p,0,n);}
namespace localmem{bool paused=false;unsigned available=2,deletionAvailable=1;bool itemEligible=true,doneOk=true;bool usedForeground=false,usedBypass=false;bool backgroundPaused(){return paused;}bool pendingRemote(){return available>0;}unsigned pendingRemoteCount(){return available;}RemoteSummary remoteSummary(){return {available,0};}unsigned pendingDeletions(){return deletionAvailable;}bool nextDeletion(uint32_t,const char*,unsigned& slot,DeleteMeta& d){if(!deletionAvailable)return false;--deletionAvailable;slot=2;d.state=1;return true;}bool nextRemote(uint32_t,const char*,SyncItem& item,bool avoidUncertain,bool bypass,uint64_t skipped){usedForeground=avoidUncertain;usedBypass=bypass;if(!itemEligible||!available||skipped)return false;item.slot=0;item.memory.originalBytes=1000;item.memory.kind=1;strcpy(item.path,"/mock/photo.jpg");return true;}bool beginRemoteRun(unsigned){paused=true;return true;}bool finishRemoteRun(){if(!doneOk)return false;paused=false;return true;}}
enum class MediaPhase{Ready,Receiving,Connecting,Album,Upload,Associate};
struct Job{localmem::RemoteVerify localVerify=localmem::RemoteVerify::Ok;std::atomic<bool> cancel{false};bool done=false,success=false,localPersisted=false,foregroundHardFailure=false,retryRound=false,retryRenewAllowed=false,retryRenewed=false,media=false,localSync=false,received=false,launched=false;localupload::Reason foregroundReason=localupload::Reason::None;unsigned slot=0;uint32_t networkStart=0,localEpoch=0;size_t bytes=0;std::atomic<size_t> uploaded{0};std::atomic<MediaPhase> phase{MediaPhase::Ready};Photos photos;localmem::SyncMeta syncMeta{};bool removeMemory=false;localmem::DeleteMeta deletion{};char digest[65]{},sha1Hex[41]{},extension[5]{},path[48]{};};
Job* pending=nullptr;Job* background=nullptr;uint32_t backgroundNext=60000;localupload::Batch uploadBatch;bool backgroundBatch=false,backgroundDeferred=false,backgroundLinkCancelled=false;
constexpr uint32_t MALLOC_CAP_INTERNAL=1,MALLOC_CAP_8BIT=2;size_t heapAvailable=100000;size_t heap_caps_get_free_size(uint32_t){return heapAvailable;}size_t heap_caps_get_largest_free_block(uint32_t){return heapAvailable;}
constexpr int tskIDLE_PRIORITY=0,pdPASS=1;void worker(void*){};int xTaskCreatePinnedToCore(void(*)(void*),const char*,unsigned,void*,int,void*,int){return pdPASS;}
'''+methods+r'''
void complete(bool good,bool hard=false,bool allowed=true){assert(background);if(good&&!background->removeMemory)--localmem::available;background->done=true;background->success=good;background->localPersisted=true;background->foregroundHardFailure=hard;PortalServices::backgroundTick(testClock,allowed,true);}
int main(){using namespace localupload;Batch b;const uint32_t near=0xfffffff0;assert(b.request(near,2,true));assert(b.canStart(near+1000));assert(!b.canStart(near+kWaitMs));b.launched(near+1000);b.finish(near+2000,true,false);assert(b.completed==1&&b.canStart(near+2001));assert(b.expired(near+kTotalMs));Batch summary;assert(summary.request(near,1,true));summary.launched(near+1);summary.finish(near+3,true,false);assert(summary.summary(near+3)&&summary.completed==1&&summary.reason==Reason::Success);assert(summary.summary(near+15002)&&!summary.summary(near+15003));summary.stop();assert(!summary.summary(near+9));assert(summary.request(near,2,false));summary.finish(near+1,false,false,Reason::Memory);assert(!summary.summary(near+1));assert(summary.request(near,2,true));summary.end(near+1,Reason::Memory);assert(summary.summary(near+1)&&summary.completed==0&&summary.total==2);summary.stop();assert(!summary.summary(near+1));assert(percentage(500,1000)==50&&percentage(2000,1000)==100&&percentage(1,0)==0);
 // Explicit close rechecks stale resource cooldown, parks worker, and shows true n/total.
 backgroundDeferred=true;backgroundNext=100000;PortalServices::requestUploadBatch(false);assert(!uploadBatch.active);PortalServices::requestUploadBatch(true);assert(PortalServices::uploadBatchProgress().active&&PortalServices::uploadBatchProgress().explicitClose);assert(PortalServices::backgroundDemand(true));PortalServices::backgroundTick(testClock,true,false);assert(!background);PortalServices::backgroundTick(testClock,true,true);assert(background&&backgroundBatch&&localmem::usedBypass&&!localmem::usedForeground);background->phase=MediaPhase::Upload;background->uploaded=321;auto p=PortalServices::uploadBatchProgress();assert(p.item==1&&p.total==2&&p.attempt==1&&p.completed==0&&p.bytes==1000&&p.uploaded==321&&p.stage==Stage::Upload);
 complete(false);assert(!background&&uploadBatch.active&&uploadBatch.failures==1&&backgroundNext==t+2000);p=PortalServices::uploadBatchProgress();assert(p.item==1&&p.attempt==2&&p.stage==Stage::RetryWait);assert(PortalServices::backgroundDemand(true));PortalServices::backgroundTick(testClock,true,true);assert(!background);t=backgroundNext;PortalServices::backgroundTick(testClock,true,true);assert(background&&uploadBatch.attempt==2);
 // STA drop cancels this worker safely, but recovered link can retry the same exact record.
 PortalServices::backgroundTick(testClock,false,true);assert(background->cancel&&backgroundLinkCancelled&&uploadBatch.active);complete(false,false,true);assert(uploadBatch.active&&uploadBatch.failures==2&&backgroundNext==t+4000);t=backgroundNext;PortalServices::backgroundTick(testClock,true,true);assert(background&&uploadBatch.attempt==3);complete(true);assert(!background&&uploadBatch.active&&uploadBatch.completed==1&&backgroundNext==t);PortalServices::backgroundTick(testClock,true,true);assert(background&&uploadBatch.attempt==1&&PortalServices::uploadBatchProgress().item==2);
 for(unsigned failures=3;failures<=7;++failures){complete(false);assert(uploadBatch.failures==failures);if(failures<7){assert(uploadBatch.active);t=backgroundNext;PortalServices::backgroundTick(testClock,true,true);assert(background);}}
 assert(PortalServices::uploadBatchProgress().summary&&PortalServices::uploadBatchProgress().reason==Reason::Network);assert(!uploadBatch.active&&!background&&uploadBatch.completed==1&&localmem::available==1&&localmem::deletionAvailable==1);PortalServices::backgroundTick(testClock,true,true);assert(!background);
 // Natural expiry never bypasses durable/volatile backoff; hard failures stop immediately.
 PortalServices::requestUploadBatch(false);assert(!uploadBatch.active);t=backgroundNext;PortalServices::requestUploadBatch(false);assert(uploadBatch.active);PortalServices::backgroundTick(testClock,true,true);assert(background&&localmem::usedForeground&&!localmem::usedBypass);complete(false);assert(!uploadBatch.active&&backgroundDeferred);PortalServices::requestUploadBatch(true);assert(uploadBatch.active);PortalServices::backgroundTick(testClock,true,true);assert(background);complete(false,true);assert(!uploadBatch.active&&uploadBatch.failures==0&&PortalServices::uploadBatchProgress().reason==Reason::Rejected);
 // Real cancellation, memory refusal and stale latch cannot be overridden.
 PortalServices::requestUploadBatch(true);assert(uploadBatch.active);PortalServices::cancelUploadBatch();assert(!uploadBatch.active&&backgroundNext>t);PortalServices::backgroundTick(testClock,true,true);assert(!background);PortalServices::requestUploadBatch(true);heapAvailable=100;PortalServices::backgroundTick(testClock,true,true);assert(!uploadBatch.active&&!background&&backgroundDeferred&&PortalServices::uploadBatchProgress().reason==Reason::Memory);heapAvailable=100000;PortalServices::requestUploadBatch(true);PortalServices::backgroundTick(testClock,true,true);assert(background);PortalServices::cancelUploadBatch();assert(background->cancel&&!uploadBatch.active);complete(false);assert(!uploadBatch.active);
 localmem::paused=true;PortalServices::requestUploadBatch(true);assert(!uploadBatch.active&&PortalServices::uploadBatchProgress().summary&&PortalServices::uploadBatchProgress().reason==Reason::Pending&&localmem::paused);localmem::paused=false;PortalServices::requestUploadBatch(true);assert(uploadBatch.active);t+=kWaitMs;PortalServices::backgroundTick(testClock,true,true);assert(!uploadBatch.active&&!background&&PortalServices::uploadBatchProgress().reason==Reason::Timeout);
 // Deletion obligations continue only through ordinary scheduling, not counted as images.
 t=backgroundNext;PortalServices::backgroundTick(testClock,true,true);assert(background&&background->removeMemory&&!backgroundBatch);complete(true);assert(localmem::available==1);
 // Successful terminal confirmation and latch failure have distinct results.
 t=backgroundNext;PortalServices::requestUploadBatch(true);PortalServices::backgroundTick(testClock,true,true);assert(background);complete(true);p=PortalServices::uploadBatchProgress();assert(p.summary&&p.reason==Reason::Success&&p.completed==1&&p.total==1);t+=kSummaryMs;assert(!PortalServices::uploadBatchProgress().summary);
 localmem::available=1;PortalServices::requestUploadBatch(true);PortalServices::backgroundTick(testClock,true,true);assert(background);localmem::doneOk=false;complete(false);p=PortalServices::uploadBatchProgress();assert(p.summary&&p.reason==Reason::Pending&&p.detail==Detail::LatchClear&&p.completed==0&&localmem::paused);
 PortalServices::cancelUploadBatch();assert(!PortalServices::uploadBatchProgress().summary&&localmem::paused);
 assert(workerDetail(false,false,true,Stage::Associate,1000,1000)==Detail::Journal);
 assert(workerDetail(true,false,true,Stage::Associate,1000,1000)==Detail::LatchClear);
 assert(workerDetail(true,true,false,Stage::Upload,1000,1000)==Detail::AssetAck);
 assert(workerDetail(true,true,false,Stage::Associate,1000,1000)==Detail::Association);
 assert(workerDetail(true,true,false,Stage::Upload,999,1000)==Detail::None);
 assert(workerDetail(true,true,true,Stage::Associate,1000,1000)==Detail::None);
 localmem::paused=false;localmem::doneOk=true;localmem::available=1;PortalServices::requestUploadBatch(true);PortalServices::backgroundTick(testClock,true,true);assert(background);background->uploaded=background->bytes;background->phase=MediaPhase::Upload;background->done=true;background->success=false;background->localPersisted=false;background->localVerify=localmem::RemoteVerify::RecordState;PortalServices::backgroundTick(testClock,true,true);p=PortalServices::uploadBatchProgress();assert(p.summary&&p.reason==Reason::Pending&&p.detail==Detail::JournalRecordState&&p.completed==0&&localmem::paused);
 PortalServices::requestUploadBatch(true);p=PortalServices::uploadBatchProgress();assert(p.summary&&p.detail==Detail::Paused&&p.completed==0&&localmem::paused);
}

''');exe=tmp_path/'batch';subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(unit),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)

def test_progress_screen_uses_actual_bytes_and_explicit_cancel():
 main=(ROOT/'src/main.cpp').read_text();draw=main[main.index('void drawLocalUpload('):main.index('void showMessageDetail(')]
 assert 'Nalaganje spominov v album' in draw and 'p.total' in draw and 'p.attempt' in draw and 'p.completed' in draw and 'localupload::percentage(p.uploaded,p.bytes)' in draw
 assert 'p.stage==localupload::Stage::Upload&&p.bytes' in draw
 tap=main[main.index('void handleTap('):main.index('void drawVolumeOverlay(')]
 assert 'drawLocalUpload(p,true)' in tap and 'x>=94&&x<=226&&y>=199&&y<=233' in tap
 assert 'PortalServices::cancelUploadBatch();showHome();' in tap
 assert 'foregroundAfterPortal || otaExclusive' in main and 'foregroundUpload||PortalServices::backgroundDemand' in main and '(explicitForeground||minutesUntilNextScheduledAlarm()>15)' in main
 assert 'immichConditions.otaClear = !otaExclusive && !setupPortal.active() && !foregroundVisible' in main

def test_terminal_screen_nonblocking_and_alarm_priority():
 main=(ROOT/'src/main.cpp').read_text()
 draw=main[main.index('void drawLocalUploadSummary('):main.index('void showMessageDetail(')]
 assert 'p.completed,p.total' in draw and 'p.total-p.completed' in draw and 'Na uri ostaja' in draw
 assert 'Premalo pomnilnika' in draw and 'Čaka na potrditev prenosa' in draw and 'delay(' not in draw
 assert 'if(!p.active&&!p.summary)showHome();else if(p.summary)' in main
 assert 'PortalServices::uploadBatchProgress().summary){PortalServices::cancelUploadBatch();showHome();return;}' in main
 assert 'foregroundUpload||ringing||alarmAudio.isPlaying()||setupPortal.active()' in main
 assert 'foregroundAfterPortal=afterPortalProgress.active||afterPortalProgress.summary' in main
