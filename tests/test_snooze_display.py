"""Exercise the actual shared snooze wrapper and PWM through synthetic inputs."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_snooze_blank_and_wake(tmp_path):
    main=(ROOT/'src/main.cpp').read_text()
    home=main[main.index('void showSnoozedHome('):main.index('// Centralized alarm-ending wrappers:')]
    snooze=main[main.index('bool snoozeAlarm('):main.index('void endAlarmBySwitch(')]
    pins='\n'.join(f'constexpr int GPIO_NUM_{i}={i};' for i in range(40))
    (tmp_path/'Arduino.h').write_text('#pragma once\n#include <cstdint>\nusing gpio_num_t=int;\n'+pins+'\ninline constexpr int INPUT=0;\nextern unsigned duty,writes;\ninline uint32_t millis(){return 0;}inline void pinMode(int,int){}inline void ledcSetup(int,int,int){}inline void ledcAttachPin(int,int){}inline void ledcWrite(int,unsigned v){duty=v;++writes;}inline int analogRead(int){return 0;}inline struct Console{void printf(const char*,...){}void println(const char*){} } Serial;\n')
    unit=tmp_path/'test.cpp';unit.write_text(r'''
#include "BrightnessService.h"
#include <cassert>
unsigned duty=0,writes=0,homes=0,stops=0,audits=0;BrightnessService brightness;
struct Audio{void stop(){++stops;}}alarmAudio;
void showHome(){assert(duty==0);++homes;}
struct Clock{int snapshot(){return 1;}}clockTime;
struct Alarm {bool accept=true;unsigned snoozes=0;bool snooze(int){if(!accept)return false;++snoozes;return true;}int activeOccurrenceKey(){return 1;}int handledOccurrence(){return 0;}}alarmService;
namespace alarmaudit{enum class SnoozeSource{Touch,PhysicalButton,Serial};enum class ConfirmState{Idle};const char* snoozeSourceName(SnoozeSource){return "fixture";}}
struct Audit {int ringingEntryAtMs=1,activeOccurrenceBefore=0,handledOccurrenceBefore=0,activeOccurrenceAfter=0,handledOccurrenceAfter=0;alarmaudit::SnoozeSource snoozeSource{};alarmaudit::ConfirmState confirmState{};}alarmAuditRecord;
struct Switch{void end(){}}alarmSwitchGuard;
alarmaudit::ConfirmState guardConfirmState(){return alarmaudit::ConfirmState::Idle;}
void markAlarmAuditDirty(){}void persistAlarmAudit(){++audits;}
#define DIAG_PRINTF(...) ((void)0)
'''+home+snooze+r'''
int main(){using S=alarmaudit::SnoozeSource;brightness.begin(213);assert(duty==213);
 alarmService.accept=false;assert(!snoozeAlarm(S::Touch)&&duty==213&&homes==0&&stops==0&&audits==0);
 alarmService.accept=true;
 for(auto source:{S::Touch,S::PhysicalButton,S::Serial}){
   assert(snoozeAlarm(source));assert(duty==0&&brightness.screenBlanked()&&!brightness.batteryBlanked()&&brightness.value()==213);
   brightness.setPowerPercent(50);assert(duty==0);brightness.blankForBattery();assert(!brightness.batteryBlanked());
   brightness.wakeScreen();assert(duty==107&&brightness.value()==213);
   brightness.setPowerPercent(100);assert(duty==213);
 }assert(homes==3&&stops==3&&audits==3&&alarmService.snoozes==3);
}
'''.replace('#include <cassert>','#include <cassert>\n#include <initializer_list>'))
    subprocess.run(['g++','-std=c++17','-include','initializer_list','-I'+str(tmp_path),'-I'+str(ROOT/'include'),str(ROOT/'src/BrightnessService.cpp'),str(unit),'-o',str(tmp_path/'test')],check=True)
    subprocess.run([str(tmp_path/'test')],check=True)
    tap=main[main.index('void handleTap('):main.index('void drawVolumeOverlay(')]
    assert tap.index('if (brightness.screenBlanked())')<tap.index('if (screenMode == ScreenMode::Ringing)')<tap.index('snoozeAlarm(alarmaudit::SnoozeSource::Touch)')
    wake=tap[tap.index('if (brightness.screenBlanked())'):tap.index('if (screenMode == ScreenMode::Ringing)')]
    assert 'brightness.wakeScreen();' in wake and 'return;' in wake and 'alarmService.stop' not in wake
    assert 'snoozeAlarm(alarmaudit::SnoozeSource::PhysicalButton)' in main and 'snoozeAlarm(alarmaudit::SnoozeSource::Serial)' in main
    ring=main[main.index('void showRinging()'):main.index('void showSnoozedHome(')]
    assert 'brightness.setPowerPercent(100);' in ring and 'brightness.wakeScreen();' in ring
    stop=main[main.index('bool stopAlarm('):main.index('bool snoozeAlarm(')]
    assert 'blankScreen' not in stop and 'showSnoozedHome' not in stop
