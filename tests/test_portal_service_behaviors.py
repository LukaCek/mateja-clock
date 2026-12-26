"""Compile the actual PortalServices form submission and terminal worker logic.
Only the device IO/storage/validation adapters are mocked; no Wi-Fi or clock.
"""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_web_settings_service_lifecycle(tmp_path):
    source=(ROOT/"src/PortalServices.cpp").read_text()
    methods=source[source.index("void PortalServices::submit("):source.index("const char* PortalServices::describe(")]
    notifications=source[source.index("bool prepareNotifications("):source.index("bool saveNotifications(")]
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
#include "PortalServices.h"
#include "AnniversaryLogic.h"
#include "ImmichConfig.h"
#include "NtfyConfig.h"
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
 bool fail=false;unsigned saves=0;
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
 void renew(){++renews;}void resetAttempts(){++resets;}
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
struct Job {
 bool cancel=false,done=false,launched=false,success=false,list=false,save=false;
 uint32_t started=millis(),networkStart=0;unsigned page=0;
 immichconfig::Config photos;
 std::unique_ptr<ntfyconfig::Config> ntfy;
 char albums[2048]{};
};
Job* pending;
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
PortalServices::~PortalServices(){delete pending;pending=nullptr;delete[] albums_;}
const char* PortalServices::describe(const PortalWifi&){return result_;}
''' + notifications + methods + r'''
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
 // Date must be valid in real trusted local clock and explicitly confirmed.
 post(s,wifi,"op=date&date=2026-02-30&confirm=yes");assert(!anniversary.saves);
 post(s,wifi,"op=date&date=2027-01-01&confirm=yes");assert(!anniversary.saves);
 post(s,wifi,"op=date&date=2026-04-12&confirm=no");assert(!anniversary.saves);
 clock.now.valid=false;post(s,wifi,"op=date&date=2026-04-12&confirm=yes");assert(!anniversary.saves);
 clock.now.valid=true;anniversary.fail=true;
 post(s,wifi,"op=date&date=2026-04-12&confirm=yes");assert(anniversary.saves==1&&anniversary.current.day==11);
 anniversary.fail=false;post(s,wifi,"op=date&date=2026-04-12&confirm=yes");
 assert(anniversary.current.day==12);
 // OTA intent must match saved repository and confirmation; no transfer until
 // successful explicit browser close, and cancellation is irreversible.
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
 s.tick(wifi,clock,fakeNow);assert(pending->launched);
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
 strcpy(pending->albums,"{\"page\":0}");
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
                    str(ROOT/"src/AnniversaryLogic.cpp"),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)

def test_actual_browser_script_controls():
    import shutil,pytest
    node=shutil.which("node")
    if not node: pytest.skip("Node is required for the browser-script simulation")
    subprocess.run([node,str(ROOT/"tests/portal_browser_fixture.js"),
                    str(ROOT/"include/PortalPage.h")],check=True)
