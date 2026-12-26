"""Link production AlarmService and AlarmEngine with simulated storage/clock."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_real_alarm_service_persistence_and_recovery(tmp_path):
    (tmp_path/"esp_timer.h").write_text("#pragma once\n#include <cstdint>\nextern int64_t monotonicUs;\ninline int64_t esp_timer_get_time(){return monotonicUs;}\n")
    unit=tmp_path/"alarm.cpp"
    unit.write_text(r'''
#include <cassert>
#include <cstdlib>
#include <ctime>
#include "AlarmService.h"
#include "DeviceStore.h"
int64_t monotonicUs=1000000;
alarmclock::AlarmConfig persisted(true,7,30,127,1,57);
int64_t handled=0;bool writeFail=false,readFail=false;unsigned writes=0;
namespace storage {
bool loadAlarm(bool,alarmclock::AlarmConfig& c,int64_t& key){if(readFail)return false;c=persisted;key=handled;return true;}
bool saveAlarm(const alarmclock::AlarmConfig& c,int64_t key){++writes;if(writeFail)return false;persisted=c;handled=key;return true;}
}
TimeService::Snapshot clockAt(int day,int hour,int minute,bool valid=true){
 std::tm t{};t.tm_year=126;t.tm_mon=11;t.tm_mday=day;t.tm_hour=hour;t.tm_min=minute;t.tm_isdst=-1;
 auto epoch=mktime(&t);
 TimeService::Snapshot s;
 s.valid=valid;s.epochSeconds=epoch;s.year=t.tm_year+1900;s.month=t.tm_mon;s.day=t.tm_mday;
 s.yearDay=t.tm_yday;s.weekday=t.tm_wday;s.hour=t.tm_hour;s.minute=t.tm_min;
 return s;
}
int main(){
 setenv("TZ","UTC0",1);tzset();
 using alarmclock::AlarmState;using alarmclock::AlarmOrigin;
 AlarmService a;a.begin(true);
 assert(!a.update(clockAt(26,7,30,false)));assert(a.state()==AlarmState::Armed);
 assert(a.update(clockAt(26,7,30)));assert(a.origin()==AlarmOrigin::Scheduled);
 auto key=a.activeOccurrenceKey();assert(key==202612260730LL);
 assert(a.snooze(clockAt(26,7,30)));assert(a.state()==AlarmState::Snoozed);
 monotonicUs+=59999000;
 assert(!a.update(clockAt(26,2,0,false)));
 ++monotonicUs;monotonicUs+=999;
 assert(a.update(clockAt(26,2,0,false)));assert(a.activeOccurrenceKey()==key);
 assert(a.stop(clockAt(26,2,0,false)));assert(handled==key);
 // A reboot in the same grace window must never repeat an acknowledged alarm.
 AlarmService b;b.begin(true);assert(!b.update(clockAt(26,7,34)));
 // Test ring and STOP do not overwrite scheduled acknowledgement.
 b.testRing(clockAt(26,8,0));assert(b.origin()==AlarmOrigin::Test);
 unsigned oldWrites=writes;assert(b.stop(clockAt(26,8,0)));assert(writes==oldWrites&&handled==key);
 // Failed settings save must leave both persisted and running engine intact.
 writeFail=true;assert(!b.setTime(8,33));assert(b.config().hour==7&&b.config().minute==30);
 assert(!b.resetHandledDay());assert(b.handledOccurrence()==key);assert(handled==key);
 assert(!b.update(clockAt(26,7,34)));
 writeFail=false;assert(b.setTime(8,33));assert(persisted.hour==8&&persisted.minute==33);
 assert(!b.setTime(24,60));assert(b.config().hour==8&&persisted.minute==33);
 assert(b.setSnoozeMinutes(60));assert(!b.setSnoozeMinutes(0));assert(persisted.snoozeMinutes==60);
 // Hardware gate consumes only the due suppressed occurrence, persists it,
 // and a later reboot must not resurrect it after the switch opens.
 b.setHardwareAllowed(false);assert(!b.update(clockAt(26,8,33)));
 assert(handled==202612260833LL);
 AlarmService c;c.begin(false);c.setHardwareAllowed(true);assert(!c.update(clockAt(26,8,33)));
 assert(c.update(clockAt(27,8,33)));assert(c.origin()==AlarmOrigin::Scheduled);
 assert(c.stop(clockAt(27,8,33)));
 // Inaccessible/corrupt store inhibits scheduled alarms (no invented config).
 readFail=true;AlarmService d;d.begin(false);assert(!d.config().softwareEnabled);
 assert(!d.update(clockAt(28,8,33)));
 // Battery levels: invalid telemetry never appears as a valid empty/full cell.
 assert(home::batteryPercentFromMv(0)==-1&&home::batteryPercentFromMv(4301)==-1);
 assert(home::batteryPercentFromMv(2500)==0&&home::batteryPercentFromMv(4200)==100);
 int prior=0;for(int mv=2500;mv<=4300;++mv){int p=home::batteryPercentFromMv(mv);assert(p>=prior&&p<=100);prior=p;}
}
''')
    exe=tmp_path/"alarm"
    subprocess.run(["g++","-std=c++17","-Wall","-Wextra","-Werror",
                    "-I",str(tmp_path),"-I",str(ROOT/"tests/store"),"-I",str(ROOT/"include"),
                    str(unit),str(ROOT/"src/AlarmService.cpp"),str(ROOT/"src/AlarmLogic.cpp"),
                    str(ROOT/"src/HomeLogic.cpp"),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
