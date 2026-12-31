"""Compile the actual PortalServices form submission and terminal worker logic.
Only the device IO/storage/validation adapters are mocked; no Wi-Fi or clock.
"""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_web_settings_service_lifecycle(tmp_path):
    source=(ROOT/"src/PortalServices.cpp").read_text()
    methods=source[source.index("void PortalServices::submit("):source.index("namespace {\nbool safeRemoteFrame(")]
    notifications=source[source.index("bool prepareNotifications("):source.index("bool saveNotifications(")]
    delete_gate=source[source.index("bool PortalServices::anniversaryPreviewAvailable() const"):source.index("bool PortalServices::soundPreviewPath(")]
    unit=tmp_path/"portal.cpp"
    unit.write_text(r'''
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <string>
#include <new>
#include "SetupEdit.h"
#include "SoundLogic.h"
#include "AlarmLogic.h"
#include "PortalServices.h"
#include "AnniversaryLogic.h"
#include "ImmichConfig.h"
#include "NtfyConfig.h"
#include "PhotoQueue.h"
#include "LocalMemoryStore.h"
#include "DiagnosticLog.h"
#include "NetworkLease.h"
unsigned fakeNow=100;
uint32_t millis(){return fakeNow;}
void mbedtls_platform_zeroize(void* p,size_t n){memset(p,0,n);}
struct SerialT {void println(const char*){}} Serial;
struct TimeService {
 struct Snapshot {bool valid=true;int year=2026,month=11,day=26;} now;
 const Snapshot& snapshot()const{return now;}
};
struct AnniversaryState {
 anniversary::RelationshipDate current{2026,4,11};
 bool fail=false,waiting=false,ready=false;unsigned saves=0;
 bool pending()const{return waiting;}bool invitationReady()const{return ready;}
 bool setStart(anniversary::RelationshipDate d){++saves;if(fail)return false;current=d;return true;}
};
struct OtaService {
 bool allow=true, fail=false; unsigned queued=0, changed=0;
 std::string repo="owner/project"; portalota::Action action=portalota::Action::None;
 bool canQueuePortalRequest(){return allow;}
 const char* repository(){return repo.c_str();}
 bool setRepository(const char* x){++changed;if(!x||fail)return false;repo=x;return true;}
 bool queuePortalRequest(portalota::Action a){++queued;action=a;return !fail;}
};
struct PortalWifi {
 bool connected=true, exhaustedNow=false;unsigned renews=0,resets=0;
 void renew(){++renews;}void resetAttempts(){++resets;}void releaseMediaStation(){connected=false;resetAttempts();}
 bool exhausted(const TimeService&,uint32_t){return exhaustedNow;}
 bool online(){return connected;}
};
struct NtfyClient { bool isParked=true; bool parked(){return isParked;} };
struct ImmichSyncService {
 bool running=false;unsigned reloads=0;
 bool active(){return running;}void reloadSettings(const immichconfig::Config&){++reloads;}
};
TimeService* timeService;AnniversaryState* anniversaryData;OtaService* ota;
NtfyClient* notificationsClient;ntfyconfig::Config* notificationsConfig;
ImmichSyncService* syncService;
const char invalid[]="invalid",saved[]="saved",failed[]="failed",storageError[]="storage";
template<size_t N> bool copyField(char(&out)[N],const char* v){
 if(!v||strlen(v)>=N)return false;strcpy(out,v);return true;
}
struct AlarmService {alarmclock::AlarmConfig config(){return {};};alarmclock::AlarmState st=alarmclock::AlarmState::Armed;alarmclock::AlarmState state(){return st;}bool applyConfig(alarmclock::AlarmConfig){return true;}};
struct AlarmAudio {bool playing=false;unsigned deletes=0;bool isPlaying(){return playing;}bool selectSound(const char*,const char*){return true;}enum class DeleteSoundResult:uint8_t {Removed,RemovedSelected,Rejected,Missing,SelectionFailed,RemoveFailed,RemoveFailedDefault};DeleteSoundResult next=DeleteSoundResult::Removed;DeleteSoundResult deleteOwnSound(const char* id,const char* version){++deletes;assert(soundlogic::ownUpload(id,version));return next;}};
struct BrightnessService {void set(unsigned){}};
namespace storage {bool autoEnabled=false;unsigned autoWrites=0;bool setAutoOtaEnabled(bool enabled){autoEnabled=enabled;++autoWrites;return true;}bool saveBrightness(unsigned){return true;}}
AlarmService* alarmSettingsService;AlarmAudio* audio;BrightnessService* brightness;
struct RtcLink {bool volumeKnown(){return false;} unsigned volumePercent(){return 0;}}; RtcLink* rtc;
bool safeMedia=true;bool mediaSafe(){return safeMedia;}
bool sdMounted=true;uint64_t freeBytes=99999999;
bool number(const char* x,unsigned min,unsigned max,unsigned& n){if(!x||!*x)return false;n=atoi(x);return n>=min&&n<=max;}
namespace localmem{Summary summary(){Summary s;s.valid=true;return s;}bool awaitingFrame(unsigned){return true;}bool paused=true;bool backgroundPaused(){return paused;}bool acknowledgeRemotePause(){paused=false;return true;}}
photoqueue::Manifest queueManifest{},queueScratch{};bool queueValid=true;
void destinationDigest(const immichconfig::Config&,char (&o)[65]){memset(o,'0',64);o[64]=0;}
bool saveQueue(photoqueue::Manifest& m){queueManifest=m;return true;}
void queuePath(unsigned,char (&p)[48]){strcpy(p,"/mock");}
struct SdArbiter{struct Guard{Guard(unsigned){}explicit operator bool(){return true;}};};
struct SDT{bool remove(const char*){return true;}}SD;
enum class MediaPhase{Connecting};
struct Job {
 bool cancel=false,done=false,launched=false,success=false,list=false,save=false;
 uint32_t started=millis(),networkStart=0,stagedAt=0;unsigned page=0;
 immichconfig::Config photos;
 std::unique_ptr<ntfyconfig::Config> ntfy;
 std::unique_ptr<char[]> albums;
 bool media=false,wav=false,received=false,receiving=false,mayHaveUploaded=false,queueStage=false,queueRun=false,localOriginal=false,localFrame=false;int slot=-1;char path[48]{};MediaPhase phase=MediaPhase::Connecting;
 size_t bytes=0;char extension[5]{},slug[19]{};const char* mediaResult=nullptr;const char* cancelReason=nullptr;
};
Job* pending;Job* background=nullptr;uint32_t backgroundNext=0;
bool encodeOk=true, saveOk=true;
unsigned photoCommits=0,ntfyCommits=0;
immichconfig::Config stored;
immichconfig::Config storedPhotos(){return stored;}
bool encodePhotos(const immichconfig::Config&,bool commit){if(commit)++photoCommits;return commit?saveOk:encodeOk;}
bool encodeNotifications(const ntfyconfig::Config&,bool){return encodeOk;}
bool saveNotifications(const ntfyconfig::Config& c){++ntfyCommits;if(!saveOk)return false;*notificationsConfig=c;return true;}
bool launchOk=true;
void worker(void*){}
constexpr int pdPASS=1;
int xTaskCreatePinnedToCore(void(*)(void*),const char*,int,void*,int,void*,int){return launchOk?pdPASS:0;}
bool PortalServices::busy()const{return pending;}
const char* PortalServices::retryReviewedLocal(const char*,bool){return "busy";}
PortalServices::~PortalServices(){delete pending;pending=nullptr;delete[] albums_;}
const char* PortalServices::describe(const PortalWifi&){return result_;}
''' + notifications + methods + delete_gate + r'''
void post(PortalServices& s,PortalWifi& w,const char* text){
 std::string body(text);s.submit(w,&body[0]);
}
int main(){
 TimeService clock;timeService=&clock;
 AnniversaryState anniversary;anniversaryData=&anniversary;
 OtaService update;ota=&update;
 PortalWifi wifi;NtfyClient ntfy;notificationsClient=&ntfy;
 ImmichSyncService photos;syncService=&photos;
 ntfyconfig::Config cfg;notificationsConfig=&cfg;
 strcpy(cfg.baseUrl,"https://ntfy.example");strcpy(cfg.inboxTopic,"inbox");
 strcpy(cfg.ackTopic,"ack");strcpy(cfg.accessToken,"not-a-real-secret");cfg.valid=true;
 stored.valid=true;strcpy(stored.baseUrl,"https://photos.example");
 strcpy(stored.apiKey,"fake-key");
 PortalServices s;
 AlarmService alarmFixture;AlarmAudio audioFixture;BrightnessService brightnessFixture;
 alarmSettingsService=&alarmFixture;audio=&audioFixture;brightness=&brightnessFixture;
 const char* preview="op=anniversaryPreview&confirm=yes";
 post(s,wifi,preview);assert(!s.anniversaryPreviewQueued());
 assert(networkLease().acquire(NetworkOwner::Setup));post(s,wifi,"op=anniversaryPreview&confirm=no");assert(!s.anniversaryPreviewQueued());post(s,wifi,"op=anniversaryPreview&confirm=yes&extra=1");assert(!s.anniversaryPreviewQueued());
 anniversary.waiting=true;post(s,wifi,preview);assert(!s.anniversaryPreviewQueued());anniversary.waiting=false;
 anniversary.ready=true;post(s,wifi,preview);assert(!s.anniversaryPreviewQueued());anniversary.ready=false;
 safeMedia=false;post(s,wifi,preview);assert(!s.anniversaryPreviewQueued());safeMedia=true;
 post(s,wifi,preview);assert(s.anniversaryPreviewQueued()&&!anniversary.saves&&!photoCommits&&!ntfyCommits);
 post(s,wifi,"op=anniversaryPreviewCancel&confirm=yes");assert(!s.anniversaryPreviewQueued()&& !anniversary.saves);networkLease().release(NetworkOwner::Setup);
 const char* removeOwn="op=soundDelete&id=own_test_01234567&version=1.0.0&confirm=yes";
 // A mutation must be authenticated at the existing route and pass all real server gates.
 auto routeOwn=[](const char* token,const char* origin){std::string body="op=soundDelete&id=own_test_01234567&version=1.0.0&confirm=yes";std::string r=std::string("POST /settings HTTP/1.1\r\nHost: 192.168.4.1\r\nOrigin: ")+origin+"\r\nX-Session: "+token+"\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: "+std::to_string(body.size())+"\r\n\r\n"+body;return setupportal::route(&r[0],"token");};
 assert(routeOwn("token","http://192.168.4.1")==setupportal::Route::Configure&&routeOwn("wrong","http://192.168.4.1")==setupportal::Route::Reject&&routeOwn("token","https://outside.invalid")==setupportal::Route::Reject);
 post(s,wifi,removeOwn);assert(!audioFixture.deletes);assert(networkLease().acquire(NetworkOwner::Setup));
 post(s,wifi,"op=soundDelete&id=default&version=&confirm=yes");post(s,wifi,"op=soundDelete&id=morning_dew&version=1.0.0&confirm=yes");post(s,wifi,"op=soundDelete&id=own_test_01234567&version=2.0.0&confirm=yes");post(s,wifi,"op=soundDelete&id=own_test_01234567&version=1.0.0&confirm=no");post(s,wifi,"op=soundDelete&id=own_test_01234567&version=1.0.0&confirm=yes&extra=1");assert(!audioFixture.deletes);
 safeMedia=false;post(s,wifi,removeOwn);assert(!audioFixture.deletes);safeMedia=true;sdMounted=false;post(s,wifi,removeOwn);assert(!audioFixture.deletes);sdMounted=true;
 audioFixture.playing=true;post(s,wifi,removeOwn);assert(!audioFixture.deletes);audioFixture.playing=false;alarmFixture.st=alarmclock::AlarmState::Ringing;post(s,wifi,removeOwn);assert(!audioFixture.deletes);alarmFixture.st=alarmclock::AlarmState::Armed;
 background=new Job;post(s,wifi,removeOwn);assert(!audioFixture.deletes);delete background;background=nullptr;pending=new Job;post(s,wifi,removeOwn);assert(!audioFixture.deletes);delete pending;pending=nullptr;
 post(s,wifi,"op=otaCheck&repo=owner/project&confirm=yes");post(s,wifi,removeOwn);assert(!audioFixture.deletes);post(s,wifi,"op=otaCancel");
 post(s,wifi,removeOwn);assert(audioFixture.deletes==1&&!strcmp(s.describe(wifi),"Melodija je izbrisana."));audioFixture.next=AlarmAudio::DeleteSoundResult::SelectionFailed;post(s,wifi,removeOwn);assert(audioFixture.deletes==2&&strstr(s.describe(wifi),"ni izbrisana"));
 audioFixture.next=AlarmAudio::DeleteSoundResult::RemovedSelected;post(s,wifi,removeOwn);assert(audioFixture.deletes==3&&strstr(s.describe(wifi),"privzeto"));networkLease().release(NetworkOwner::Setup);

 safeMedia=false;
 post(s,wifi,"op=localRetry&confirm=no");assert(localmem::paused&&!backgroundNext);
 background=new Job;post(s,wifi,"op=localRetry&confirm=yes");assert(localmem::paused&&!backgroundNext);delete background;background=nullptr;
 post(s,wifi,"op=localRetry&confirm=yes");assert(localmem::paused&&!backgroundNext);
 safeMedia=true;post(s,wifi,"op=localRetry&confirm=yes");assert(localmem::paused&&!backgroundNext);assert(networkLease().acquire(NetworkOwner::Setup));
 post(s,wifi,"op=localRetry&confirm=yes&extra=1");assert(localmem::paused&&!backgroundNext);
 alarmFixture.st=alarmclock::AlarmState::Ringing;post(s,wifi,"op=localRetry&confirm=yes");assert(localmem::paused&&!backgroundNext);alarmFixture.st=alarmclock::AlarmState::Armed;
 post(s,wifi,"op=localRetry&confirm=yes");assert(!localmem::paused&&backgroundNext==fakeNow+60000);networkLease().release(NetworkOwner::Setup);safeMedia=false;
 post(s,wifi,"op=mediaBegin&kind=photo&ext=jpg&bytes=100&confirm=yes");assert(!pending);
 safeMedia=true;
 post(s,wifi,"op=mediaBegin&kind=photo&ext=gif&bytes=100&confirm=yes");assert(!pending);
 post(s,wifi,"op=mediaBegin&kind=photo&ext=jpg&bytes=20000000&confirm=yes");assert(!pending);
 post(s,wifi,"op=mediaBegin&kind=photo&ext=jpg&bytes=100&confirm=no");assert(!pending);
 post(s,wifi,"op=mediaBegin&kind=photo&ext=jpg&bytes=100&confirm=yes");assert(pending&&pending->media&&!pending->received);
 safeMedia=false;s.tick(wifi,clock,fakeNow);assert(!pending);safeMedia=true;
 // Distinguish an exhausted connection, failed worker allocation, and
 // waiting for an acknowledged SD stage. Never silently retry a mutation.
 post(s,wifi,"op=mediaBegin&kind=photo&ext=jpg&bytes=100&confirm=yes");assert(pending);pending->received=true;pending->stagedAt=fakeNow;
 s.tick(wifi,clock,fakeNow);assert(pending&&!pending->launched);
 wifi.exhaustedNow=true;fakeNow+=1000;s.tick(wifi,clock,fakeNow);assert(!pending&&strstr(s.describe(wifi),"Ni povezave"));wifi.exhaustedNow=false;
 post(s,wifi,"op=mediaBegin&kind=photo&ext=jpg&bytes=100&confirm=yes");assert(pending);pending->received=true;pending->stagedAt=fakeNow;
 wifi.connected=true; // simulated successful STA reassociation for the next job
 launchOk=false;fakeNow+=1000;s.tick(wifi,clock,fakeNow);assert(!pending&&strstr(s.describe(wifi),"Premalo pomnilnika")&&!wifi.connected);launchOk=true;
 post(s,wifi,"op=mediaBegin&kind=photo&ext=jpg&bytes=100&confirm=yes");assert(pending);fakeNow+=15000;
 s.tick(wifi,clock,fakeNow);assert(!pending&&strstr(s.describe(wifi),"ni prispela"));

 // Date writes are never accepted through the normal settings portal.
 post(s,wifi,"op=date&date=2026-02-30&confirm=yes");assert(!anniversary.saves);
 post(s,wifi,"op=date&date=2027-01-01&confirm=yes");assert(!anniversary.saves);
 post(s,wifi,"op=date&date=2026-04-12&confirm=no");assert(!anniversary.saves);
 clock.now.valid=false;post(s,wifi,"op=date&date=2026-04-12&confirm=yes");assert(!anniversary.saves);
 clock.now.valid=true;anniversary.fail=true;
 post(s,wifi,"op=date&date=2026-04-12&confirm=yes");assert(anniversary.saves==0&&anniversary.current.day==11);
 anniversary.fail=false;post(s,wifi,"op=date&date=2026-04-12&confirm=yes");
 assert(anniversary.current.day==11&&anniversary.saves==0);
 // OTA intent must match saved repository and confirmation; no transfer until
 // successful explicit browser close, and cancellation is irreversible.
 post(s,wifi,"op=otaAuto&enabled=1&confirm=no");post(s,wifi,"op=otaAuto&enabled=true&confirm=yes");post(s,wifi,"op=otaAuto&enabled=1&confirm=yes&extra=1");assert(!storage::autoWrites&&!storage::autoEnabled);
 update.allow=false;post(s,wifi,"op=otaAuto&enabled=1&confirm=yes");assert(!storage::autoWrites);update.allow=true;
 post(s,wifi,"op=otaAuto&enabled=1&confirm=yes");assert(storage::autoEnabled&&storage::autoWrites==1&&!update.queued&&!s.otaStaged());
 post(s,wifi,"op=otaAuto&enabled=0&confirm=yes");assert(!storage::autoEnabled&&storage::autoWrites==2);
 post(s,wifi,"op=otaInstall&repo=other/project&confirm=yes");assert(!s.otaStaged());
 post(s,wifi,"op=otaInstall&repo=owner/project&confirm=no");assert(!s.otaStaged());
 update.allow=false;post(s,wifi,"op=otaCheck&repo=owner/project&confirm=yes");assert(!s.otaStaged());
 update.allow=true;post(s,wifi,"op=otaCheck&repo=owner/project&confirm=yes");assert(s.otaStaged()&&!update.queued);
 post(s,wifi,"op=otaInstall&repo=owner/project&confirm=yes");assert(s.otaStaged()&&!update.queued);
 post(s,wifi,"op=otaCancel");assert(!s.otaStaged());s.commitOtaOnClose();assert(!update.queued);
 post(s,wifi,"op=otaInstall&repo=owner/project&confirm=yes");
 s.commitOtaOnClose();assert(update.queued==1&&update.action==portalota::Action::Install&&!s.otaStaged());
 s.commitOtaOnClose();assert(update.queued==1);
 post(s,wifi,"op=otaCheck&repo=owner/project&confirm=yes");update.fail=true;
 s.commitOtaOnClose();assert(update.queued==2&&!s.otaStaged());update.fail=false;
 post(s,wifi,"op=ota&repo=owner/new&confirm=no");assert(!update.changed);
 update.fail=true;post(s,wifi,"op=ota&repo=owner/new&confirm=yes");assert(update.changed==1&&update.repo=="owner/project");
 update.fail=false;post(s,wifi,"op=ota&repo=owner/new&confirm=yes");
 assert(update.changed==2&&update.repo=="owner/new");
 // Hidden credentials may not be forwarded to a different host.
 post(s,wifi,"op=ntfy&url=https%3A%2F%2Fother.example&inbox=inbox&ack=ack&auth=keep&token=&ca=keep&pem=");
 assert(!pending);
 post(s,wifi,"op=ntfy&url=https%3A%2F%2Fntfy.example&inbox=bad%2Ftopic&ack=ack&auth=keep&token=&ca=keep&pem=");
 assert(!pending);
 const char* notify="op=ntfy&url=https%3A%2F%2Fntfy.example&inbox=&ack=&auth=keep&token=&ca=keep&pem=";
 post(s,wifi,notify);assert(pending&&pending->ntfy&&!strcmp(pending->ntfy->accessToken,"not-a-real-secret"));
 wifi.connected=true; s.tick(wifi,clock,fakeNow);assert(pending->launched);
 post(s,wifi,"op=cancel");assert(pending->cancel);
 pending->done=true;pending->success=true;s.tick(wifi,clock,fakeNow);assert(!pending&&!ntfyCommits);
 post(s,wifi,notify);s.tick(wifi,clock,fakeNow);pending->done=true;pending->success=true;saveOk=false;
 s.tick(wifi,clock,fakeNow);assert(!pending&&ntfyCommits==1&&!strcmp(s.describe(wifi),"storage"));
 saveOk=true;post(s,wifi,notify);s.tick(wifi,clock,fakeNow);pending->done=true;pending->success=true;
 s.tick(wifi,clock,fakeNow);assert(ntfyCommits==2&&!strcmp(s.describe(wifi),"saved"));
 // Photo service refuses saved API key reuse with a changed origin.
 post(s,wifi,"op=albums&page=0&url=https%3A%2F%2Fother.example&key=&album=");assert(!pending);
 post(s,wifi,"op=albums&page=100&url=https%3A%2F%2Fphotos.example&key=&album=");assert(!pending);
 post(s,wifi,"op=albums&page=0&url=https%3A%2F%2Fphotos.example&key=&album=");
 assert(pending&&pending->list&&!strcmp(pending->photos.apiKey,"fake-key"));
 wifi.exhaustedNow=true;s.tick(wifi,clock,fakeNow);assert(!pending);wifi.exhaustedNow=false;
 post(s,wifi,"op=albums&page=0&url=https%3A%2F%2Fphotos.example&key=&album=");
 wifi.connected=false;s.tick(wifi,clock,fakeNow);assert(pending&&!pending->launched);
 fakeNow+=150000;s.tick(wifi,clock,fakeNow);assert(!pending);
 wifi.connected=true;
 post(s,wifi,"op=albums&page=0&url=https%3A%2F%2Fphotos.example&key=&album=");
 launchOk=false;s.tick(wifi,clock,fakeNow);assert(!pending);launchOk=true;
 post(s,wifi,"op=albums&page=0&url=https%3A%2F%2Fphotos.example&key=&album=");
 s.tick(wifi,clock,fakeNow);assert(pending&&pending->launched);
 fakeNow+=25000;s.tick(wifi,clock,fakeNow);assert(pending&&pending->cancel);
 pending->done=true;pending->success=true;s.tick(wifi,clock,fakeNow);assert(!pending);
 post(s,wifi,"op=albums&page=0&url=https%3A%2F%2Fphotos.example&key=&album=");
 s.tick(wifi,clock,fakeNow);pending->done=true;pending->success=false;
 s.tick(wifi,clock,fakeNow);assert(!pending&&!strcmp(s.describe(wifi),"failed"));
 post(s,wifi,"op=albums&page=0&url=https%3A%2F%2Fphotos.example&key=&album=");
 s.tick(wifi,clock,fakeNow);pending->done=true;pending->success=true;
 pending->albums.reset(new char[16]);strcpy(pending->albums.get(),"{\"page\":0}");
 s.tick(wifi,clock,fakeNow);assert(!pending&&!strcmp(s.describe(wifi),"Izberi album."));
 const char* save="op=photos&page=0&url=https%3A%2F%2Fphotos.example&key=&album=12345678-1234-1234-1234-123456789abc";
 post(s,wifi,save);assert(pending);s.tick(wifi,clock,fakeNow);
 pending->done=true;pending->success=true;photos.running=true;
 s.tick(wifi,clock,fakeNow);assert(!pending&&!photoCommits&&!photos.reloads);
 photos.running=false;post(s,wifi,save);s.tick(wifi,clock,fakeNow);
 pending->done=true;pending->success=true;saveOk=false;
 s.tick(wifi,clock,fakeNow);assert(photoCommits==1&&!photos.reloads);
 saveOk=true;post(s,wifi,save);s.tick(wifi,clock,fakeNow);pending->done=true;pending->success=true;
 s.tick(wifi,clock,fakeNow);assert(photoCommits==2&&photos.reloads==1);
}
''')
    exe=tmp_path/"portal"
    subprocess.run(["g++","-std=c++17","-Wall","-Wextra","-Werror","-Wno-misleading-indentation","-Wno-sign-compare",
                    "-I",str(ROOT/"include"),str(unit),str(ROOT/"src/ImmichConfig.cpp"),
                    str(ROOT/"src/AnniversaryLogic.cpp"),str(ROOT/"src/NetworkLease.cpp"),str(ROOT/"src/AlarmLogic.cpp"),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)

def test_actual_browser_script_controls():
    import shutil,pytest
    node=shutil.which("node")
    if not node: pytest.skip("Node is required for the browser-script simulation")
    subprocess.run([node,str(ROOT/"tests/portal_browser_fixture.js"),
                    str(ROOT/"include/PortalPage.h")],check=True)
