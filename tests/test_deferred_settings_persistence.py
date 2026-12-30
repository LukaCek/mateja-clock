"""Actual deferred live-control persistence logic and retry, synthetic storage."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_live_settings_persistence(tmp_path):
    source=(ROOT/"src/main.cpp").read_text()
    i=source.index("  if (brightnessPending &&")
    # Include any production shared admission gate immediately before the block.
    if "  const bool settingsPersistenceSafe" in source:
        i=source.index("  const bool settingsPersistenceSafe")
    block=source[i:source.index("  // Dismiss volume overlay after timeout.",i)]
    unit=tmp_path/"persist.cpp"
    unit.write_text(r'''
#include <cassert>
#include <cstdint>
#include "AlarmLogic.h"
#include "DiagnosticLog.h"
unsigned tick=100;unsigned millis(){return tick;}
bool brightnessPending=true,volumePersistPending=true;
unsigned brightnessChangedAt=100,volumeChangedAtMs=100;
constexpr unsigned kVolumeStablePersistMs=3000;
bool preview=false;bool soundPreviewActive(){return preview;}
bool sdIsMounted=true,networkExclusive=false,otaExclusive=false,localSyncDemand=false,foregroundAfterPortal=false,immichDemand=false,workerQuiescent=true,touchIsStable=false;
int minutesToAlarm=60;int minutesUntilNextScheduledAlarm(){return minutesToAlarm;}
struct Brightness{uint8_t current=90;uint8_t value(){return current;}}brightness;
struct Alarm{alarmclock::AlarmConfig cfg{};alarmclock::AlarmState mode=alarmclock::AlarmState::Armed;bool fail=false;unsigned calls=0;
 auto state(){return mode;}const auto& config(){return cfg;}
 bool setVolume(uint8_t v){++calls;if(fail)return false;cfg.volume=v;return true;}
}alarmService;
struct T{struct S{bool valid=true;}v;const S& snapshot(){return v;}}clockTime;
struct Audio{bool playing=false;bool isPlaying(){return playing;}}alarmAudio;
namespace storage{bool ok=true,failBrightness=false;unsigned brightnessCalls=0,backupCalls=0;uint8_t saved=0;
 bool healthy(){return ok;}bool saveBrightness(uint8_t v){++brightnessCalls;if(failBrightness)return false;saved=v;return true;}void backupTick(){++backupCalls;}
}
struct SerialT{void println(const char*){}template<class...A>void printf(const char*,A...){}}Serial;
uint8_t lastVolume=57;
void loop(){
'''+block+r'''
}
int main(){
 loop();assert(brightnessPending&&volumePersistPending&&storage::brightnessCalls==0&&alarmService.calls==0);
 tick=3100;storage::failBrightness=true;alarmService.fail=true;loop();
 assert(brightnessPending&&volumePersistPending);
 assert(storage::brightnessCalls==1&&alarmService.calls==1);
 tick=3101;loop();assert(storage::brightnessCalls==1&&alarmService.calls==1); // backoff
 storage::failBrightness=false;alarmService.fail=false;
 tick=6100;minutesToAlarm=2;loop();assert(brightnessPending&&volumePersistPending&&storage::brightnessCalls==1&&alarmService.calls==1);
 minutesToAlarm=60;networkExclusive=true;loop();assert(brightnessPending&&volumePersistPending&&storage::brightnessCalls==1);
 networkExclusive=false;otaExclusive=true;loop();assert(brightnessPending&&volumePersistPending&&storage::brightnessCalls==1);otaExclusive=false;localSyncDemand=true;loop();assert(brightnessPending&&volumePersistPending&&storage::brightnessCalls==1);localSyncDemand=false;preview=true;loop();assert(brightnessPending&&volumePersistPending&&alarmService.calls==1);
 preview=false;lastVolume=73;volumeChangedAtMs=tick;loop();
 assert(!brightnessPending&&storage::saved==90&&volumePersistPending);
 tick+=3000;loop();assert(!volumePersistPending&&alarmService.config().volume==73&&alarmService.calls==2);
 // No write if the explicitly saved config is already authoritative.
 volumePersistPending=true;volumeChangedAtMs=tick;tick+=3000;loop();assert(!volumePersistPending&&alarmService.calls==2);
 // Round-trip the persisted current configuration as on a reboot.
 char record[256];assert(alarmclock::serializeSettingsJson(alarmService.config(),202701040730LL,record,sizeof(record)));
 alarmclock::AlarmConfig recovered;int64_t handled=0;assert(alarmclock::parseSettingsJson(record,recovered,handled,true));
 assert(recovered.volume==73&&handled==202701040730LL);
 // Wrap-safe retry while storage is unhealthy; no write attempt until healthy.
 brightness.current=110;brightnessPending=true;lastVolume=68;volumePersistPending=true;
 tick=UINT32_MAX-2000;brightnessChangedAt=volumeChangedAtMs=tick;tick+=3000;
 storage::ok=false;unsigned bc=storage::brightnessCalls,vc=alarmService.calls;loop();
 assert(brightnessPending&&volumePersistPending&&storage::brightnessCalls==bc&&alarmService.calls==vc);
 storage::ok=true;tick+=3000;alarmAudio.playing=true;loop();
 assert(brightnessPending&&volumePersistPending);
 alarmAudio.playing=false;loop();
 assert(!brightnessPending&&!volumePersistPending&&storage::saved==110&&alarmService.config().volume==68);

}
''')
    exe=tmp_path/"persist"
    subprocess.run(["g++","-std=c++17","-Wall","-Wextra","-Werror","-I",str(ROOT/"include"),str(unit),str(ROOT/"src/AlarmLogic.cpp"),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
