"""Read-only portal telemetry using the exact C3 parser, freshness and SOC mapping."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_portal_battery_from_c3(tmp_path):
    p=(ROOT/'src/PortalServices.cpp').read_text(); helper=p[p.index('void describeBattery('):p.index('AlarmService* alarmSettingsService;')]
    assert p.count('describeBattery(doc);')==2
    r=(ROOT/'src/RtcLinkService.cpp').read_text(); access=r[r.index('bool RtcLinkService::batteryKnown()'):r.index('void RtcLinkService::printStatus()')]
    source=tmp_path/'battery.cpp';source.write_text(r'''
#include <cassert>
#include <ArduinoJson.h>
#include "HomeLogic.h"
#include "RtcLinkCore.h"
int64_t tick=0;
int64_t monotonicMs(){return tick;}
struct RtcLinkService{RtcLinkCore core_;bool batteryKnown() const;uint16_t batteryMv() const;};
RtcLinkService* rtc=nullptr;
'''+access+helper+r'''
void assertBattery(int expected,unsigned mv){StaticJsonDocument<512> doc;describeBattery(doc);assert(!doc.overflowed());assert(doc["batteryPercent"].as<int>()==expected&&doc["batteryMv"].as<unsigned>()==mv);}
int main(){RtcLinkService link;assertBattery(-1,0);rtc=&link;assertBattery(-1,0);
 uint8_t bytes[rtclink::kMaxFrame]; auto push=[&](unsigned n){assert(n);for(unsigned i=0;i<n;++i)link.core_.pushByte(bytes[i],tick);};
 auto battery=[&](bool valid,uint16_t mv){push(rtclink::encodeBatteryStatus({valid,mv},bytes,sizeof(bytes)));};
 tick=100;push(rtclink::encodePong(bytes,sizeof(bytes)));battery(true,3800);assertBattery(60,3800);
 tick=200; battery(true,3300);assertBattery(0,3300);tick=300;battery(true,4200);assertBattery(100,4200);
 tick=400;battery(false,0);assertBattery(-1,0);tick=500;battery(true,4000);assertBattery(85,4000);
 tick=12500;push(rtclink::encodePong(bytes,sizeof(bytes)));assertBattery(85,4000);tick=15500;assertBattery(-1,0); // stale even with heartbeat
 tick=16000;battery(true,3900);assertBattery(75,3900);tick=28000;assertBattery(-1,0); // disconnected
}
''')
    exe=tmp_path/'battery';json=ROOT/'.pio/libdeps/cyd_tiny_wav_development/ArduinoJson/src'
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-I',str(json),'-I',str(ROOT/'include'),'-I',str(ROOT/'src/rtclink'),str(source),str(ROOT/'src/HomeLogic.cpp'),str(ROOT/'src/RtcLinkCore.cpp'),str(ROOT/'src/rtclink/RtclinkProtocol.cpp'),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
