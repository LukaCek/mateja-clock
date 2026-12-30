"""Actual month transition and production main retry gating with synthetic storage."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_anniversary_month_rollback(tmp_path):
    state=(ROOT/"src/AnniversaryState.cpp").read_text()
    transition=state[state.index("bool AnniversaryState::ensureMonth"):state.index("bool AnniversaryState::addReveal")]
    source=(ROOT/"src/main.cpp").read_text()
    block=source[source.index("  const TimeService::Snapshot& anniversaryNow = clockTime.snapshot();"):source.index("  OtaService::Conditions otaConditions;")]
    unit=tmp_path/"anniversary.cpp"
    unit.write_text(r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "AnniversaryLogic.h"
struct SdArbiter {struct Guard{Guard(int){} operator bool()const{return true;}};};
constexpr int kSdWaitMs=10;
unsigned nowMs=1000;
unsigned millis(){return nowMs;}
bool storageFail=false;unsigned storageWrites=0;
struct AnniversaryState {
 enum class MonthStatus{kNone,kPending,kReady};
 bool sdMounted_=false;int monthKey_=0;MonthStatus status_=MonthStatus::kNone;
 uint16_t baselineCount_=8;
 bool viewed_=false;uint16_t revealCount_=0;
 anniversary::RelationshipDate relationshipDate_{2024,2,11};
 bool save(){++storageWrites;return !storageFail;}
 bool localAvailable=false;bool completeLocal(int,bool empty){if(localAvailable||empty){status_=MonthStatus::kReady;return true;}return false;}
 bool ensureMonth(int key);
 bool pending(){return status_==MonthStatus::kPending;}
 int monthKey(){return monthKey_;}
 const auto& relationshipDate(){return relationshipDate_;}
} anniversaryState;
'''+transition+r'''
struct TimeService{
 struct Snapshot{bool valid=true;int year=2027,month=2,day=11,hour=0,minute=0;} v;
 bool online=true;bool wifiConnected(){return online;}
 const Snapshot& snapshot(){return v;}
} clockTime;
struct Portal{bool active(){return false;}} setupPortal;
bool ringing=false,anniversaryStateReady=true,foregroundVisible=false,otaUi=false;
bool browsingMemories(){return false;}
struct ImmichSyncService {
 enum class RequestReason{kAnniversary,kInvitationRefresh};
 unsigned calls=0;
 bool terminalStorageFault(){return false;}
 bool active(){return false;}
 bool pending(){return false;}
 bool requestSync(RequestReason){++calls;return true;}
} sync;
ImmichSyncService* immichSync=&sync;uint32_t anniversaryNextAttemptMs=0;
void tick(){
'''+block+r'''
}
int main(){
 auto& s=anniversaryState;
 s.sdMounted_=true;s.monthKey_=202702;s.status_=AnniversaryState::MonthStatus::kReady;s.viewed_=true;s.revealCount_=3;
 const auto old=s.relationshipDate_;
 auto older=anniversary::fromLocalSnapshot(true,2027,0,11);
 assert(!anniversary::anniversaryDue(old,older,202702)); // no replay on backward correction
 assert(!s.ensureMonth(202701)&&s.monthKey_==202702);
 foregroundVisible=true;tick();assert(storageWrites==0&&sync.calls==0&&s.monthKey_==202702);foregroundVisible=false;
 otaUi=true;tick();assert(storageWrites==0&&sync.calls==0&&s.monthKey_==202702);otaUi=false;
 storageFail=true;tick();
 assert(s.monthKey_==202702&&s.status_==AnniversaryState::MonthStatus::kReady&&s.viewed_&&s.revealCount_==3);
 assert(sync.calls==0&&storageWrites==1&&s.baselineCount_==8);
 tick();assert(storageWrites==1); // backoff, no busy hammer
 nowMs+=anniversary::kInvitationRetryMs;storageFail=false;tick();
 assert(s.monthKey_==202703&&s.pending()&&!s.viewed_&&s.revealCount_==0&&sync.calls==1&&storageWrites==2);
 assert(s.relationshipDate_.year==old.year&&s.relationshipDate_.month==old.month&&s.relationshipDate_.day==old.day);
 clockTime.v.month=1;nowMs+=anniversary::kInvitationRetryMs;tick();
 assert(s.monthKey_==202703&&storageWrites==2&&sync.calls==1); // future pending month preserved, not re-started with earlier clock
 clockTime.v.month=2;tick();assert(sync.calls==2);
 clockTime.v.month=3;clockTime.online=false;nowMs+=anniversary::kInvitationRetryMs;s.localAvailable=true;tick();assert(s.monthKey_==202704&&!s.pending()&&sync.calls==2);
}
''')
    exe=tmp_path/"anniversary"
    subprocess.run(["g++","-std=c++17","-Wall","-Wextra","-Werror","-I",str(ROOT/"include"),str(unit),str(ROOT/"src/AnniversaryLogic.cpp"),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
