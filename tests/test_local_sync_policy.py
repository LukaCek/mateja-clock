from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_local_sync_durable_state_and_read_only_gallery_policy(tmp_path):
    p=tmp_path/'policy.cpp';p.write_text(r'''
#include "LocalMemoryStore.h"
#include "SetupPolicy.h"
#include <cassert>
#include <string>
int main(){using namespace localmem;SyncMeta m{};memset(m.destination,'a',64);sealSync(m,1);assert(validSync(m));m.state=1;m.attempts=1;m.failures=2;sealSync(m,2);assert(validSync(m)&&backoff(m.failures)==1800);m.state=2;sealSync(m,3);assert(!validSync(m));strcpy(m.asset,"11111111-1111-1111-1111-111111111111");sealSync(m,4);assert(validSync(m));m.attempts=kRemoteAttempts+1;sealSync(m,5);assert(!validSync(m));assert(backoff(16)==86400);
 auto request=[](const char* path,const char* token,const char* origin){std::string r=std::string("POST ")+path+" HTTP/1.1\r\nHost: 192.168.4.1\r\nOrigin: "+origin+"\r\nX-Session: "+token+"\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: 6\r\n\r\npage=0";return setupportal::route(&r[0],"token");};
 assert(request("/gallery","token","http://192.168.4.1")==setupportal::Route::Gallery);assert(request("/thumb","token","http://192.168.4.1")==setupportal::Route::Thumb);assert(request("/thumb","wrong","http://192.168.4.1")==setupportal::Route::Reject);assert(request("/thumb","token","https://outside.invalid")==setupportal::Route::Reject);
}
''')
    subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(p),'-o',str(tmp_path/'policy')],check=True)
    subprocess.run([str(tmp_path/'policy')],check=True)


def test_actual_background_admission_guard(tmp_path):
    src=(ROOT/'src/main.cpp').read_text()
    block=src[src.index('  const bool localSyncUiSafe='):src.index('  const bool localSyncDemand=')]
    p=tmp_path/'guard.cpp';p.write_text(r'''
#include <cassert>
#include "AlarmLogic.h"
#include "BatterySaver.h"
#include "NetworkLease.h"
uint32_t powerNow=0;powersaver::Policy batterySaver;

bool ringing=false,otaExclusive=false,immichDemand=false,touchIsStable=false,browsing=false,explicitForeground=false,foregroundUpload=false;
struct Progress{bool summary=false;}foregroundProgress;unsigned cancelCalls=0;
bool browsingMemories(){return browsing;}
struct Portal{bool on=false,restored=true;bool active(){return on;}bool stationRestored(){return restored;}}setupPortal;
struct PortalServices{static void cancelUploadBatch(){++cancelCalls;}};
struct Bright{bool blank=false;bool screenBlanked(){return blank;}}brightness;
enum class ScreenMode{Home,Settings,LocalUpload};ScreenMode screenMode=ScreenMode::Home;
struct Audio{bool on=false;bool isPlaying(){return on;}}alarmAudio;
struct Preview{bool on=false;bool pending(){return on;}}soundPreviewRequest;
struct Alarm{alarmclock::AlarmState mode=alarmclock::AlarmState::Armed;auto state(){return mode;}}alarmService;
int minutes=60;int minutesUntilNextScheduledAlarm(){return minutes;}
struct Clock{bool online=true;struct S{bool valid=true;}v;bool wifiConnected(){return online;}const S& snapshot(){return v;}}clockTime;
bool allowed(){
'''+block+r'''return localSyncAllowed;}
int main(){assert(allowed());ringing=true;assert(!allowed());ringing=false;setupPortal.on=true;assert(!allowed());setupPortal.on=false;otaExclusive=true;assert(!allowed());otaExclusive=false;immichDemand=true;assert(!allowed());immichDemand=false;browsing=true;assert(!allowed());browsing=false;touchIsStable=true;assert(!allowed());touchIsStable=false;alarmAudio.on=true;assert(!allowed());alarmAudio.on=false;soundPreviewRequest.on=true;assert(!allowed());soundPreviewRequest.on=false;minutes=15;assert(!allowed());minutes=16;clockTime.online=false;assert(!allowed());clockTime.online=true;clockTime.v.valid=false;assert(!allowed());clockTime.v.valid=true;screenMode=ScreenMode::Settings;assert(!allowed());brightness.blank=true;assert(allowed());brightness.blank=false;screenMode=ScreenMode::LocalUpload;touchIsStable=true;assert(allowed());setupPortal.restored=false;assert(!allowed());setupPortal.restored=true;explicitForeground=true;minutes=0;assert(allowed());ringing=true;assert(!allowed());ringing=false;alarmService.mode=alarmclock::AlarmState::Snoozed;assert(!allowed());alarmService.mode=alarmclock::AlarmState::Armed;explicitForeground=false;assert(!allowed());foregroundProgress.summary=true;const auto before=cancelCalls;assert(!allowed()&&cancelCalls==before);ringing=true;assert(!allowed()&&cancelCalls==before+1);
 // A new critical background job waits; existing owner and explicit close are never power-cancelled.
 ringing=false;foregroundProgress.summary=false;screenMode=ScreenMode::Home;touchIsStable=false;minutes=60;batterySaver.observe(0,true,3550,0,100);assert(!allowed());
 assert(networkLease().acquire(NetworkOwner::LocalMemory));assert(allowed());networkLease().release(NetworkOwner::LocalMemory);foregroundUpload=true;explicitForeground=true;minutes=0;assert(allowed());ringing=true;assert(!allowed());ringing=false;foregroundUpload=explicitForeground=false;minutes=60;powerNow=3600000;assert(allowed());}
''')
    subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(p),str(ROOT/'src/HomeLogic.cpp'),str(ROOT/'src/NetworkLease.cpp'),'-o',str(tmp_path/'guard')],check=True)
    subprocess.run([str(tmp_path/'guard')],check=True)
