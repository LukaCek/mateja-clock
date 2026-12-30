from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_actual_firmware_progress_and_cancel(tmp_path):
    s=(ROOT/'src/OtaService.cpp').read_text();methods=s[s.index('otatransfer::Progress OtaService::transferProgress()'):s.index('bool OtaService::requestSound(')]
    src=tmp_path/'transfer.cpp';src.write_text(r'''
#include <cassert>
#include <cstring>
#include "OtaTransferProgress.h"
#include "OtaLogic.h"
using namespace otatransfer;
struct OtaService {
 bool soundMode_=false,catalogMode_=false,requestPending_=false,connecting_=false,cancelConnection_=false,firmwareConnection_=false;
 const char* cancelReason_=nullptr;char availableVersion_[24]{};uint8_t finalizing_=0;uint32_t received_=0;otalogic::Manifest manifest_{};otalogic::OtaState state_=otalogic::OtaState::kIdle;
 struct Portal{bool waiting=false;bool active()const{return waiting;}void take(){waiting=false;}}portalRequest_;
 bool rebootPending()const{return state_==otalogic::OtaState::kReadyToReboot||state_==otalogic::OtaState::kRebootDeferred;}
 void abortDownload(const char* x,bool c){assert(c&&strcmp(x,"user cancelled")==0);state_=otalogic::OtaState::kCancelled;}
 Progress transferProgress()const;bool cancelTransfer();
};
'''+methods+r'''
int main(){using S=otalogic::OtaState;OtaService o;
 assert(o.transferProgress().stage==Stage::Idle);assert(!o.cancelTransfer());
 o.portalRequest_.waiting=true;assert(o.transferProgress().stage==Stage::Prepare);assert(o.cancelTransfer()&&!o.portalRequest_.waiting);
 o.requestPending_=true;assert(o.transferProgress().stage==Stage::Prepare);assert(o.cancelTransfer()&&!o.requestPending_);
 o.connecting_=true;assert(o.transferProgress().stage==Stage::Check);assert(o.cancelTransfer()&&o.cancelConnection_);assert(o.transferProgress().stage==Stage::Cancelling);assert(!o.cancelTransfer());
 o.cancelConnection_=false;o.firmwareConnection_=true;assert(o.transferProgress().stage==Stage::Connect);
 o.connecting_=false;o.state_=S::kDownloading;o.manifest_.size=1800000;o.received_=900000;auto p=o.transferProgress();assert(p.stage==Stage::Download&&percentage(p.received,p.total)==50);
 o.finalizing_=1;assert(o.transferProgress().stage==Stage::Verify);o.finalizing_=2;assert(o.transferProgress().stage==Stage::Install);assert(o.cancelTransfer());
 o.state_=S::kReadyToReboot;assert(o.transferProgress().stage==Stage::Ready&&!o.cancelTransfer());
 o.state_=S::kIdle;strcpy(o.availableVersion_,"1.1.46");assert(o.transferProgress().stage==Stage::Checked);
 o.soundMode_=true;o.state_=S::kDownloading;assert(o.transferProgress().stage==Stage::Idle&&!o.cancelTransfer());
 assert(percentage(0,0)==0&&percentage(200,100)==100&&percentage(UINT32_MAX,UINT32_MAX)==100);
 assert(changed({Stage::Download,10,100},{Stage::Verify,10,100}));assert(!changed({Stage::Download,1,1000},{Stage::Download,2,1000}));
}
''');exe=tmp_path/'transfer';subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(src),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
    verify=s[s.index('void OtaService::finishDownload()'):s.index('bool OtaService::allowedUrl(')]
    assert verify.index('std::strcmp(digestHex, manifest_.sha256)')<verify.index('esp_ota_end(otaHandle_)')<verify.index('finalizing_=2;')<verify.index('void OtaService::commitDownload()')<verify.index('esp_ota_set_boot_partition(target_)')
    assert 'if(!soundMode_&&finalizing_)' in s and 'else finalizing_=1' in s
    m=(ROOT/'src/main.cpp').read_text();assert 'screenMode == ScreenMode::Home && !networkExclusive && !monthlySyncActive()' in m
    assert 'if (!ringing&&!foregroundVisible&&!otaUi) updateMessagePopup();' in m
    assert 'updateOtaTransferScreen(ringing||setupPortal.active()||foregroundAfterPortal)' in m
    assert 'if(screenMode==ScreenMode::OtaTransfer)' in m
    assert 'if (alarmService.update(schedulerClock())) showRinging();' in m

def test_actual_main_transfer_modal_priority_and_timeout(tmp_path):
    m=(ROOT/'src/main.cpp').read_text();methods=m[m.index('void startOtaTransferScreen('):m.index('void showMessageDetail(')]
    src=tmp_path/'modal.cpp';src.write_text(r'''
#include <cassert>
#include "OtaTransferProgress.h"
#include "OtaLogic.h"
using namespace otatransfer;using S=otalogic::OtaState;
enum class ScreenMode{Home,Ringing,OtaTransfer,LocalUpload};ScreenMode screenMode=ScreenMode::Home;
Progress otaTransferLast{};uint32_t otaTransferDrawAt=0,otaTransferSummaryAt=0,nowMs=0;uint32_t millis(){return nowMs;}
bool otaTransferSummary=false,volumeOverlayVisible=true,volumeOverlayDirty=true;
struct Brightness{bool blank=false;bool screenBlanked(){return blank;}}brightness;
struct Ota{Progress p{};S st=S::kIdle;Progress transferProgress(){return p;}S state(){return st;}const char* available(){return "1.1.46";}const char* error(){return "fixture";}}ota,*otaService=&ota;
namespace alarmclock{enum class AlarmState{Armed,Ringing,Snoozed};}
struct Alarm {alarmclock::AlarmState value=alarmclock::AlarmState::Armed;alarmclock::AlarmState state(){return value;}}alarmService;
struct Audio{bool playing=false;bool isPlaying(){return playing;}}alarmAudio;
struct Screen{unsigned draws=0,full=0;void draw(Progress,const char*,const char*,bool f){++draws;if(f)++full;}}otaTransferScreen;
unsigned homed=0;void showHome(){screenMode=ScreenMode::Home;++homed;}
'''+methods+r'''
int main(){
 ota.p.stage=Stage::Prepare;updateOtaTransferScreen(true);assert(screenMode==ScreenMode::Home&&!otaTransferScreen.draws);
 alarmService.value=alarmclock::AlarmState::Ringing;updateOtaTransferScreen(false);assert(screenMode==ScreenMode::Home);alarmService.value=alarmclock::AlarmState::Armed;
 updateOtaTransferScreen(false);assert(screenMode==ScreenMode::OtaTransfer&&otaTransferScreen.full==1&&!volumeOverlayVisible&&!volumeOverlayDirty);
 ota.p={Stage::Download,10,100};updateOtaTransferScreen(false);assert(otaTransferScreen.draws==2);
 ota.p.received=20;nowMs=100;updateOtaTransferScreen(false);assert(otaTransferScreen.draws==2);nowMs=250;updateOtaTransferScreen(false);assert(otaTransferScreen.draws==3);
 ota.p.stage=Stage::Failed;nowMs=UINT32_MAX-10;updateOtaTransferScreen(false);assert(otaTransferSummary);nowMs+=kSummaryMs-1;updateOtaTransferScreen(false);assert(screenMode==ScreenMode::OtaTransfer);++nowMs;updateOtaTransferScreen(false);assert(screenMode==ScreenMode::Home&&homed==1);
 ota.p.stage=Stage::Prepare;updateOtaTransferScreen(false);ota.p.stage=Stage::Cancelled;updateOtaTransferScreen(false);assert(otaTransferSummary);ota.p.stage=Stage::Prepare;updateOtaTransferScreen(false);assert(!otaTransferSummary&&screenMode==ScreenMode::OtaTransfer);
 ota.p.stage=Stage::Ready;ota.st=S::kRebootDeferred;updateOtaTransferScreen(false);assert(screenMode==ScreenMode::Home);updateOtaTransferScreen(false);assert(screenMode==ScreenMode::Home&&homed==2);
 ota.st=S::kIdle;ota.p.stage=Stage::Prepare;brightness.blank=true;unsigned old=otaTransferScreen.draws;updateOtaTransferScreen(false);assert(screenMode==ScreenMode::OtaTransfer&&otaTransferScreen.draws==old);
 screenMode=ScreenMode::Ringing;alarmService.value=alarmclock::AlarmState::Ringing;updateOtaTransferScreen(false);assert(screenMode==ScreenMode::Ringing&&otaTransferScreen.draws==old);
}
''');exe=tmp_path/'modal';subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(src),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
