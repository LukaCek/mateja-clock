"""Actual touch/edit and AlarmService save logic with host-only drawing/storage."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_local_alarm_edit_preserves_exact_web_values(tmp_path):
    screen=(ROOT/"src/AlarmScreens.cpp").read_text()
    service=(ROOT/"src/AlarmService.cpp").read_text()
    main=(ROOT/"src/main.cpp").read_text()
    assert "alarmService.applyConfig(alarmSettings.editConfig())" in main
    assert "alarmSettings.editConfig().volume = rtcLink.volumeKnown() ? lastVolume : alarmService.config().volume;" in main
    assert "anniversaryState.setStart(localSettingsScreens.date())" in main
    assert "anniversaryData->setStart(date)" in (ROOT/"src/PortalServices.cpp").read_text()
    # Use the actual method declarations and logic, with no display hardware.
    header=(ROOT/"include/AlarmScreens.h").read_text().split("class RingingScreen")[0]
    header=header.replace("#pragma once", "").replace("#include <Adafruit_GFX.h>","struct Adafruit_GFX{};").replace("#include <U8g2_for_Adafruit_GFX.h>","struct U8G2_FOR_ADAFRUIT_GFX{};")
    methods=screen[screen.index("bool AlarmScreenRect::contains"):screen.index("void AlarmSettingsScreen::draw()")]
    methods+=screen[screen.index("void AlarmSettingsScreen::setLiveVolume"):screen.index("void AlarmSettingsScreen::drawDetails()")]
    methods+=screen[screen.index("AlarmSettingsScreen::Action AlarmSettingsScreen::handleTap"):screen.index("void AlarmSettingsScreen::startRepeatTracking")]
    save=service[service.index("bool AlarmService::applyConfig"):service.index("#if defined(MATEJA_RTC_SCHEDULE_DIAGNOSTIC)",service.index("bool AlarmService::applyConfig"))]
    unit=tmp_path/"local.cpp"
    unit.write_text("#include <cassert>\n#include <cstring>\n#include <string>\n"+header+methods+r'''
void AlarmSettingsScreen::draw(){}
void AlarmSettingsScreen::drawDetails(){}
struct AlarmService {
    alarmclock::AlarmEngine engine_;
    alarmclock::ClockSample lastClock_;
    char saved[256]{};
    bool failSave=false;
    bool save(alarmclock::AlarmConfig config,int64_t key) {
        return !failSave&&alarmclock::serializeSettingsJson(config,key,saved,sizeof(saved));
    }
    bool applyConfig(const alarmclock::AlarmConfig&);
};
'''+save+r'''
int main(){
    Adafruit_GFX display;U8G2_FOR_ADAFRUIT_GFX text;
    AlarmSettingsScreen ui(display,text);
    // Initial arbitrary exact time from the shared configuration (phone/web).
    alarmclock::AlarmConfig config(true,18,33,127,10,57);
    AlarmService service; service.engine_.setConfig(config);
    service.engine_.restoreLastHandledOccurrenceKey(202612241830LL);
    ui.beginEdit(service.engine_.config());
    assert(ui.editConfig().minute==33);
    assert(ui.handleTap(280,100)==AlarmSettingsScreen::Action::None);
    assert(ui.editConfig().minute==34);
    assert(ui.handleTap(276,214)==AlarmSettingsScreen::Action::None&&ui.detailsVisible());
    for(int i=0;i<100;++i)ui.handleTap(270,100);
    assert(ui.editConfig().snoozeMinutes==60);
    for(int i=0;i<100;++i)ui.handleTap(40,100);
    assert(ui.editConfig().snoozeMinutes==1);
    for(int i=0;i<11;++i)ui.handleTap(270,100);
    assert(ui.editConfig().snoozeMinutes==12);
    ui.setLiveVolume(73);
    assert(ui.editConfig().volume==57); // dial display does not alter a draft
    assert(ui.handleTap(160,218)==AlarmSettingsScreen::Action::Save);
    // The production main tap handler commits authoritative live dial value.
    ui.editConfig().volume=73;
    assert(service.applyConfig(ui.editConfig()));
    alarmclock::AlarmConfig recovered;int64_t handled=0;
    assert(alarmclock::parseSettingsJson(service.saved,recovered,handled,true));
    assert(recovered.hour==18&&recovered.minute==34&&recovered.snoozeMinutes==12&&recovered.volume==73);
    assert(recovered.daysMask==127&&recovered.softwareEnabled&&handled==202612241830LL);
    ui.beginEdit(recovered);assert(ui.editConfig().minute==34&&!ui.detailsVisible());
    // An unsuccessful storage commit must not replace the live engine.
    ui.handleTap(280,100);service.failSave=true;
    assert(!service.applyConfig(ui.editConfig()));
    assert(service.engine_.config().minute==34);
}
''')
    binary=tmp_path/"local"
    subprocess.run(["g++","-std=c++17","-Wall","-Wextra","-Wno-pragmas","-Werror","-I",str(ROOT/"include"),str(unit),str(ROOT/"src/AlarmLogic.cpp"),"-o",str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
