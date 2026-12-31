"""Synthetic exact auto approval, OTA dispatch and release metadata; no network or device."""
from pathlib import Path
import subprocess, json, sys
ROOT=Path(__file__).resolve().parents[1]

def test_exact_manifest_approval_and_existing_pipeline(tmp_path):
    s=(ROOT/'src/OtaService.cpp').read_text();methods=s[s.index('void OtaService::processManifest()'):s.index('void OtaService::processSoundManifest()')]
    unit=tmp_path/'auto.cpp';unit.write_text(r'''
#include "AutoOtaPolicy.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#define MATEJA_CLOCK_VERSION "1.1.51"
#define DIAG_PRINTLN(...)
#define DIAG_PRINTF(...)
struct esp_partition_t{unsigned size;};esp_partition_t target{2031616};
const esp_partition_t* esp_ota_get_next_update_partition(void*){return &target;}
namespace storage{bool permitted=true;unsigned reservations=0;bool reserveAutoOtaVersion(uint64_t version){++reservations;assert(version==((uint64_t(1)<<32)|(uint64_t(1)<<16)|52));return permitted;}}
struct OtaService{
 bool catalogMode_=false,soundMode_=false,automatic_=false,autoApproval_=false,installRequested_=false;
 char manifestJson_[2049]{},availableVersion_[24]{},autoUrl_[256]{},repository_[96]="owner/project";size_t manifestReceived_=0;
 otalogic::Manifest manifest_{};otalogic::OtaState state_=otalogic::OtaState::kIdle;
 unsigned close=0,starts=0;bool firmware=false;const char* error=nullptr;
 void processManifest();void processCatalog(){assert(false);}void processSoundManifest(){assert(false);}
 void closeHttp(){++close;}void fail(const char* x){error=x;state_=otalogic::OtaState::kFailed;}
 void startConnection(bool f){++starts;firmware=f;state_=otalogic::OtaState::kChecking;}
 void fetch(const std::string& value){strcpy(manifestJson_,value.c_str());manifestReceived_=value.size();processManifest();}
};
'''+methods+r'''
std::string manifest(const char* version="1.1.52",const char* extra="",const char* size="1800000"){
 return std::string("{\"product\":\"mateja-clock\",\"version\":\"")+version+"\",\"firmware\":\"mateja-clock.bin\",\"size\":"+size+",\"sha256\":\""+std::string(64,'a')+"\""+extra+"}";
}
int main(){using namespace autoota;
 assert(safe(true,true,true,50,10,31)&&safe(true,true,true,100,17,31));
 assert(!safe(false,true,true,99,10,31)&&!safe(true,false,true,99,10,31)&&!safe(true,true,false,99,10,31));
 assert(!safe(true,true,true,49,10,31)&&!safe(true,true,true,101,10,31)&&!safe(true,true,true,50,9,31)&&!safe(true,true,true,50,18,31)&&!safe(true,true,true,50,10,30)&&!safe(true,true,true,50,10,-1));
 assert(!checkDue(0,0)&&checkDue(1800000000,0)&&!checkDue(1800000000,1800043200)&&!checkDue(UINT32_MAX,0));
 OtaService normal;normal.installRequested_=true;normal.fetch(manifest());assert(normal.starts==1&&normal.firmware&&!storage::reservations);
 OtaService check;check.fetch(manifest());assert(check.starts==0&&!check.error);
 for(const char* invalid:{"",",\"auto_update\":false",",\"auto_update\":\"true\"",",\"auto_update\":1",",\"auto_update\":true,\"auto_update\":true",",\"unknown\":true"}){
  OtaService autoRun;autoRun.automatic_=true;autoRun.fetch(manifest());assert(autoRun.starts==1&&!autoRun.firmware&&autoRun.autoApproval_&&strstr(autoRun.autoUrl_,"/v1.1.52/auto-manifest.json"));autoRun.fetch(manifest("1.1.52",invalid));assert(autoRun.error&&autoRun.starts==1&&!storage::reservations);
 }
 OtaService same;same.automatic_=true;same.fetch(manifest("1.1.51"));assert(!same.starts&&!same.error);same.fetch(manifest("1.1.50"));assert(same.error&&!same.starts);
 OtaService wrong;wrong.automatic_=true;wrong.fetch(manifest());wrong.fetch(manifest("1.1.52",",\"auto_update\":true","1800001"));assert(wrong.error&&wrong.starts==1&&!storage::reservations);
 OtaService denied;denied.automatic_=true;denied.fetch(manifest());storage::permitted=false;denied.fetch(manifest("1.1.52",",\"auto_update\":true"));assert(denied.error&&denied.starts==1&&storage::reservations==1);
 storage::permitted=true;OtaService accepted;accepted.automatic_=true;accepted.fetch(manifest());accepted.fetch(manifest("1.1.52",",\"auto_update\":true"));assert(accepted.starts==2&&accepted.firmware&&!accepted.autoApproval_&&!accepted.error&&storage::reservations==2&&strstr(accepted.autoUrl_,"/v1.1.52/mateja-clock.bin"));
 otalogic::Manifest parsed{};assert(!otalogic::parseManifest(manifest("1.1.52",",\"auto_update\":true").c_str(),parsed));
}
''');exe=tmp_path/'auto';subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(unit),str(ROOT/'src/OtaLogic.cpp'),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
    m=(ROOT/'src/main.cpp').read_text();assert 'rtcLink.rtcValid()' in m and 'batterySaver.idle(powerNow)' in m and 'autoPollAt=powerNow+60000' in m
    assert 'autoPollDue||otaService->automaticTransferActive()' in m
    assert 'PortalServices::backgroundDemand(true)' in m and 'setupPortal.stationRestored()' in m
    assert 'ntfyClient.canParkForOptionalMaintenance()' in m and '!ntfyClient.ackBusy()' in m and 'messageService.firstPendingAckIndex()<0' in m
    assert 'otaExclusive || setupPortal.active() || localSyncDemand' in m and 'ntfyClient.quiescent()' in m
    assert 'automatic_&&!conditions.autoSafe' in s and 'state_=otalogic::OtaState::kRebootDeferred' in s
    assert 'esp_ota_write' in s and 'SHA-256 mismatch' in s and 'esp_ota_set_boot_partition' in s

def test_release_auto_flag_requires_explicit_sidecar(tmp_path):
    image=tmp_path/'mateja-clock.bin';image.write_bytes(b'fixture'*10000)
    tool=ROOT/'tools/generate_release_manifest.py';base=[sys.executable,str(tool),'--version','1.1.52','--firmware',str(image)]
    manual=tmp_path/'manifest.json';approval=tmp_path/'auto-manifest.json'
    subprocess.run(base+['--output',str(manual)],check=True)
    assert 'auto_update' not in json.loads(manual.read_text())
    assert subprocess.run(base+['--output',str(manual),'--auto-update'],capture_output=True).returncode!=0
    subprocess.run(base+['--output',str(approval),'--auto-update'],check=True)
    a=json.loads(approval.read_text());assert a.pop('auto_update') is True and a==json.loads(manual.read_text())
    auto=(ROOT/'.github/workflows/firmware-auto-approval.yml').read_text();ordinary=(ROOT/'.github/workflows/firmware-release.yml').read_text()
    assert 'workflow_dispatch:' in auto and 'if: inputs.auto_update == true' in auto and 'default: false' in auto and 'gh release upload' in auto and '--clobber' not in auto
    assert '--auto-update' not in ordinary and 'auto-manifest.json' not in ordinary

def test_automatic_runtime_preemption_and_manual_independence(tmp_path):
    s=(ROOT/'src/OtaService.cpp').read_text();methods=s[s.index('void OtaService::update(const Conditions& conditions)'):s.index('void OtaService::startConnection(')]
    unit=tmp_path/'runtime.cpp';unit.write_text(r'''
#include "OtaLogic.h"
#include <cassert>
#include <cstring>
#define DIAG_PRINTLN(...)
unsigned restarts=0;void delay(unsigned){}void esp_restart(){++restarts;}
namespace soundlogic{enum class CatalogFreshness{None,Live};}
struct OtaService{
 struct Conditions{bool wifiConnected=true,timeValid=true,alarmActive=false,alarmAudioPlaying=false,rebootSafe=true,autoSafe=true;};
 bool connecting_=false,automatic_=false,requestPending_=false,soundMode_=false,catalogMode_=false,configured_=true,cancelConnection_=false;
 const char* cancelReason_=nullptr;otalogic::OtaState state_=otalogic::OtaState::kIdle;soundlogic::CatalogFreshness catalogFreshness_=soundlogic::CatalogFreshness::None;
 unsigned health=0,stale=0,finishes=0,aborts=0,starts=0,pumps=0;const char* error=nullptr;
 void update(const Conditions&);void updateFirstBootHealth(){++health;}void staleCatalog(){++stale;}
 void finishConnection(const Conditions&){++finishes;}bool busy(){return state_==otalogic::OtaState::kChecking||state_==otalogic::OtaState::kDownloading;}
 bool rebootPending(){return state_==otalogic::OtaState::kReadyToReboot||state_==otalogic::OtaState::kRebootDeferred;}
 void abortDownload(const char* x,bool c){assert(c);++aborts;error=x;state_=otalogic::OtaState::kCancelled;}
 void fail(const char* x){error=x;state_=otalogic::OtaState::kFailed;}
 void startConnection(bool f){assert(!f);++starts;}void pumpFirmwareDownload(const Conditions&){++pumps;}void pumpManifest(const Conditions&){++pumps;}
};
'''+methods+r'''
int main(){using S=otalogic::OtaState;OtaService::Conditions c;c.autoSafe=false;
 OtaService pending;pending.automatic_=pending.requestPending_=true;pending.update(c);assert(pending.aborts==1&&!pending.requestPending_&&!pending.starts&&pending.health==1);
 OtaService live;live.automatic_=live.connecting_=true;live.update(c);assert(live.cancelConnection_&&live.finishes==1&&!live.aborts); // existing connector retains lease until done
 OtaService download;download.automatic_=true;download.state_=S::kDownloading;download.update(c);assert(download.aborts==1&&!download.pumps);
 OtaService verified;verified.automatic_=true;verified.state_=S::kReadyToReboot;verified.update(c);assert(verified.state_==S::kRebootDeferred&&!restarts);c.autoSafe=true;verified.update(c);assert(restarts==1);
 OtaService manual;manual.requestPending_=true;c.autoSafe=false;manual.update(c);assert(manual.starts==1&&!manual.aborts);
 OtaService alarm;alarm.automatic_=true;alarm.state_=S::kDownloading;c.autoSafe=true;c.alarmActive=true;alarm.update(c);assert(alarm.aborts==1&&!alarm.pumps);
}
''');exe=tmp_path/'runtime';subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(unit),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
