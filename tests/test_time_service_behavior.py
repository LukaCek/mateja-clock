"""Run production TimeService::update and trusted-source transitions."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_time_snapshot_loses_stale_valid_display(tmp_path):
    source=(ROOT/"src/TimeService.cpp").read_text()
    constants=source[source.index("namespace {"):source.index("void TimeService::begin")]
    methods=source[source.index("bool TimeService::update()"):source.index("bool TimeService::wifiConnected()")]
    methods+=source[source.index("std::int32_t TimeService::utcOffsetSeconds()"):source.index("void TimeService::printStatus()")]
    unit=tmp_path/"clock.cpp"
    unit.write_text(r'''
#include <cassert>
#include <atomic>
#include <ctime>
#include <cstdlib>
#include <sys/time.h>
#include "TimeService.h"
#include "MessageLogic.h"
#include "DiagnosticLog.h"
bool online=false;unsigned configurations=0;
struct {int RSSI(){return -60;}} WiFi;
void configTzTime(const char*,const char*,const char*){++configurations;}
bool TimeService::wifiConnected()const{return online;}
time_t systemEpoch=0;
time_t fakeTime(time_t* out){if(out)*out=systemEpoch;return systemEpoch;}
''' + constants + '\n#define time fakeTime\n' + methods + r'''
#undef time
void TimeService::setFallbackEpochProvider(EpochProvider provider){fallbackProvider_=provider;}
int main(){
 setenv("TZ","CET-1CEST,M3.5.0,M10.5.0/3",1);tzset();
 TimeService clock;
 int64_t rtc=0;clock.setFallbackEpochProvider([&]{return rtc;});
 // Plausible but never synchronized system epoch is explicitly not trusted.
 systemEpoch=1798268400;
 assert(!clock.update()&&!clock.snapshot().valid);
 rtc=1798268400;assert(clock.update()&&clock.snapshot().valid);
 assert(clock.source()==timesource::Source::kRtc&&clock.snapshot().epochSeconds==rtc);
 assert(clock.utcOffsetSeconds()==3600);
 ++rtc;assert(!clock.update()&&clock.snapshot().epochSeconds==rtc);
 // Invalid RTC must remove displayed stale time, once, not leave it valid.
 rtc=0;assert(clock.update()&&!clock.snapshot().valid);
 assert(clock.source()==timesource::Source::kInvalid&&!clock.update());
 online=true;assert(!clock.update()&&configurations==1&&!clock.snapshot().valid);
 timeval untrusted{};untrusted.tv_sec=100;onNtpSync(&untrusted);
 assert(!clock.update()&&!clock.snapshot().valid);
 rtc=systemEpoch;assert(clock.update()&&clock.source()==timesource::Source::kRtc);
 // A trusted SNTP callback changes source and refreshes the same civil minute.
 timeval trusted{};trusted.tv_sec=systemEpoch;onNtpSync(&trusted);
 assert(clock.update()&&clock.source()==timesource::Source::kNtp);
 ++systemEpoch;assert(!clock.update()&&clock.snapshot().epochSeconds==systemEpoch);
 online=false;rtc=0;assert(!clock.update()&&clock.snapshot().valid); // verified NTP survives temporary offline
 systemEpoch=0;assert(clock.update()&&!clock.snapshot().valid);
 rtc=1798268460;assert(clock.update()&&clock.snapshot().valid&&clock.source()==timesource::Source::kRtc);
}
''')
    exe=tmp_path/"clock"
    subprocess.run(["g++","-std=c++17","-Wall","-Wextra","-Werror",
                    "-I",str(ROOT/"tests/store"),"-I",str(ROOT/"include"),str(unit),
                    str(ROOT/"src/TimeSource.cpp"),str(ROOT/"src/MessageLogic.cpp"),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
