from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]
def test_preview_path_validation_and_admission(tmp_path):
    src=(ROOT/'src/PortalServices.cpp').read_text();methods=src[src.index('bool PortalServices::soundPreviewAvailable()'):src.index('const char* PortalServices::describeProgress')]
    unit=tmp_path/'preview.cpp'
    unit.write_text(r'''
#include <cassert>
#include <cstring>
#include "SetupEdit.h"
#include "SoundLogic.h"
#include "AlarmLogic.h"
#include "PortalServices.h"
bool sdMounted=true,safe=true,occupied=false;
bool mediaSafe(){return safe;}
bool PortalServices::busy()const{return occupied;}
PortalServices::~PortalServices(){}
struct AlarmService{alarmclock::AlarmState mode=alarmclock::AlarmState::Armed;alarmclock::AlarmState state(){return mode;}} alarm;AlarmService* alarmSettingsService=&alarm;
struct AlarmAudio{bool playing=false;unsigned calls=0;bool isPlaying(){return playing;}bool soundInstalled(const soundlogic::Choice& c){++calls;return (!strcmp(c.id,"default")&&!c.version[0])||(!strcmp(c.id,"own_test_12345678")&&!strcmp(c.version,"1.0.0"));}} alarmAudio;AlarmAudio* audio=&alarmAudio;
'''+methods+r'''
int main(){PortalServices s;char path[96];
 auto check=[&](const char* input){char body[512];strcpy(body,input);return s.soundPreviewPath(body,path,sizeof(path));};
 assert(check("id=default&version=")&&!strcmp(path,"/clock/audio/alarm.wav"));
 assert(check("id=own_test_12345678&version=1.0.0")&&!strcmp(path,"/clock/audio/own_test_12345678-1.0.0.wav"));
 assert(!check("id=default&version=1.0.0"));assert(!check("id=../../private&version=1.0.0"));assert(!check("id=%2fprivate&version=1.0.0"));assert(!check("id=own_test_12345678&version=1.0.1"));assert(!check("id=default&version=&x=1"));assert(!check("id=default&id=default&version="));assert(!check("id=default"));assert(!check("id=default&version=%00"));
 auto calls=alarmAudio.calls;safe=false;assert(!check("id=default&version="));safe=true;occupied=true;assert(!check("id=default&version="));occupied=false;sdMounted=false;assert(!check("id=default&version="));sdMounted=true;alarmAudio.playing=true;assert(!check("id=default&version="));assert(alarmAudio.calls==calls);
}
''')
    exe=tmp_path/'preview';subprocess.run(['g++','-std=c++17','-I',str(ROOT/'include'),str(unit),str(ROOT/'src/OtaLogic.cpp'),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
