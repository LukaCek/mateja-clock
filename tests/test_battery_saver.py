"""Pure battery policy plus actual PWM adapter; no hardware voltage or network access."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_power_policy_and_real_pwm(tmp_path):
    pins='\n'.join(f'constexpr int GPIO_NUM_{i}={i};' for i in range(40))
    (tmp_path/'Arduino.h').write_text('#pragma once\n#include <cstdint>\nusing gpio_num_t=int;\n'+pins+'\ninline constexpr int INPUT=0;\nextern unsigned duty,writes;\ninline uint32_t millis(){return 0;}inline void pinMode(int,int){}inline void ledcSetup(int,int,int){}inline void ledcAttachPin(int,int){}inline void ledcWrite(int,unsigned v){duty=v;++writes;}inline int analogRead(int){return 0;}inline struct Console{void printf(const char*,...){} } Serial;\n')
    (tmp_path/'test.cpp').write_text(r'''
#include "BatterySaver.h"
#include "BrightnessService.h"
#include "NtfyOwnerPolicy.h"
#include <cassert>
using namespace powersaver;
unsigned duty=0,writes=0;
static void sample(Policy& p,uint32_t t,uint16_t mv,uint16_t load=100){p.observe(t,true,mv,t,load);}
static void hold(Policy& p,uint32_t start,uint32_t stop,uint16_t mv,uint16_t load=100){for(uint32_t t=start;t<=stop;t+=5000)sample(p,t,mv,load);}
int main(){
 assert(!ntfyowner::canPowerPark(0,nullptr)&&!ntfyowner::canPowerPark(0,""));assert(ntfyowner::canPowerPark(0,"synthetic-checkpoint")&&ntfyowner::canPowerPark(1790000000,""));
 Policy a;sample(a,0,4100);assert(a.mode()==Mode::Normal&&a.brightnessPercent(999999,false)==100&&a.backgroundMayStart(0));
 Policy m;sample(m,0,3900);assert(m.mode()==Mode::Moderate&&m.percent()==75);assert(m.brightnessPercent(kIdleMs-1,false)==100&&m.brightnessPercent(kIdleMs,false)==50);m.activity(kIdleMs+1);assert(m.brightnessPercent(kIdleMs+2,false)==100&&m.brightnessPercent(2*kIdleMs+1,false)==50);assert(m.brightnessPercent(900000,true)==100&&!m.blankHome(900000,true));assert(!m.backgroundMayStart(899999)&&m.backgroundMayStart(900000));m.backgroundStarted(900000);assert(!m.backgroundMayStart(1799999)&&m.backgroundMayStart(1800000));assert(m.ntfyAllowed(0,true));
 // Actual percentage boundary starts and entry/recovery hysteresis.
 uint16_t p80=3900;while(home::batteryPercentFromMv(p80)<80)++p80;Policy at80;sample(at80,0,p80);assert(at80.percent()==80&&at80.mode()==Mode::Moderate);Policy above;sample(above,0,p80+10);assert(above.percent()>80&&above.mode()==Mode::Normal);hold(at80,5000,180000,p80+10);assert(at80.mode()==Mode::Moderate);hold(at80,185000,400000,4000);assert(at80.mode()==Mode::Normal);
 uint16_t p25=3600;while(home::batteryPercentFromMv(p25)<25)++p25;Policy at25;sample(at25,0,p25);assert(at25.percent()==25&&at25.mode()==Mode::Moderate);Policy c;sample(c,0,3550);assert(c.mode()==Mode::Critical&&c.brightnessPercent(1,false)==50&&c.brightnessPercent(1,true)==100);assert(c.blankHome(kIdleMs,true)&&!c.blankHome(kIdleMs,false));c.activity(kIdleMs);assert(!c.blankHome(kIdleMs+1,true));assert(!c.backgroundMayStart(3599999)&&c.backgroundMayStart(3600000));assert(c.optionalInterval(30000)==3600000);hold(c,5000,120000,p25);assert(c.mode()==Mode::Critical);hold(c,125000,300000,3690);assert(c.mode()==Mode::Moderate);
 // No charging classification on noise, one load step or ordinary rebound.
 Policy noise;for(uint32_t t=0;t<=900000;t+=5000)sample(noise,t,3740+int(t/5000%5)*3-6);assert(!noise.likelyCharging());
 Policy rebound;hold(rebound,0,300000,3600);hold(rebound,305000,800000,3690,50);assert(!rebound.likelyCharging());
 Policy step;hold(step,0,300000,3600);hold(step,305000,800000,3690);assert(!step.likelyCharging());
 // Slow sustained charging trend, stable load; plateau classification expires.
 Policy charge;for(uint32_t t=0;t<=480000;t+=5000)sample(charge,t,3500+uint16_t(t/5000));assert(charge.likelyCharging()&&charge.mode()==Mode::Normal);hold(charge,485000,1200000,3596,50);assert(!charge.likelyCharging()&&charge.mode()==Mode::Critical);
 Policy stale;sample(stale,0,3500);stale.observe(15000,false,0,0,100);assert(!stale.valid()&&stale.mode()==Mode::Normal&&stale.ntfyAllowed(15000,true)&&!stale.blankHome(900000,true));
 Policy duplicate;sample(duplicate,0,3500);for(uint32_t t=5000;t<500000;t+=5000)duplicate.observe(t,true,3800,0,100);assert(!duplicate.valid()&&duplicate.mode()==Mode::Normal&&!duplicate.likelyCharging());sample(duplicate,500000,3800);assert(duplicate.valid()&&duplicate.percent()==60);
 // Hourly NTFY catch-up, eligibility interruptions don't consume window,
 // next opening one hour after the last start; unknown/normal restores immediately.
 Policy n;sample(n,0,3500);assert(!n.ntfyAllowed(kNtfyPeriodMs-1,true)&&!n.ntfyAllowed(kNtfyPeriodMs,false));const uint32_t start=kNtfyPeriodMs+20000;assert(n.ntfyAllowed(start,true)&&n.ntfyWindowOpen());assert(!n.ntfyAllowed(start+60000,false));assert(!n.ntfyAllowed(start+600000,false));assert(n.ntfyAllowed(start+610000,true));assert(n.ntfyAllowed(start+729999,true));assert(!n.ntfyAllowed(start+730000,true)&&!n.ntfyWindowOpen());assert(!n.ntfyAllowed(start+kNtfyPeriodMs-1,true));assert(n.ntfyAllowed(start+kNtfyPeriodMs,true));n.observe(start+kNtfyPeriodMs+1,false,0,0,100);assert(n.ntfyAllowed(start+kNtfyPeriodMs+1,true));
 // Wrap-safe timer, no overflow on normal millis rollover.
 Policy wrap;const uint32_t near=0xfffffff0;wrap.activity(near);sample(wrap,near,3900);assert(wrap.brightnessPercent(near+kIdleMs-1,false)==100&&wrap.brightnessPercent(near+kIdleMs,false)==50);assert(wrap.backgroundMayStart(near+900000));
 // Real BrightnessService uses effective cap, leaves user value untouched,
 // and distinguishes manual from automatic blank without repeated PWM writes.
 BrightnessService b;b.begin(231);assert(duty==231&&b.value()==231);b.setPowerPercent(50);assert(duty==116&&b.value()==231);auto w=writes;b.setPowerPercent(50);assert(writes==w);b.set(200);assert(duty==100&&b.value()==200);b.blankForBattery();assert(duty==0&&b.batteryBlanked());w=writes;b.blankForBattery();assert(writes==w);b.setPowerPercent(100);assert(duty==0&&b.value()==200);b.wakeScreen();assert(duty==200&&!b.batteryBlanked());b.blankScreen();b.blankForBattery();assert(b.screenBlanked()&&!b.batteryBlanked());b.setPowerPercent(50);assert(duty==0);b.wakeScreen();assert(duty==100&&b.value()==200);
}
''')
    exe=tmp_path/'test'
    subprocess.run(['g++','-std=c++17','-I'+str(tmp_path),'-I'+str(ROOT/'include'),str(ROOT/'src/HomeLogic.cpp'),str(ROOT/'src/BrightnessService.cpp'),str(tmp_path/'test.cpp'),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)

def test_policy_wiring_keeps_existing_safety_and_diagnostic_scope():
    main=(ROOT/'src/main.cpp').read_text();pwm=(ROOT/'src/BrightnessService.cpp').read_text()
    assert 'brightness.setPowerPercent(100);\n  batterySaver.activity(millis());' in main
    assert 'foregroundUpload||networkLease().owner()==NetworkOwner::LocalMemory||batterySaver.backgroundMayStart(powerNow)' in main
    assert 'ntfyClient.setPaused(ntfySafetyPaused||!ntfyPowerAllowed)' in main
    assert '&&ntfyPowerAnchor)||!ntfyPowerAnchor' in main
    assert 'ntfyowner::canPowerPark(config_.channel,checkpoint_)' in (ROOT/'include/NtfyClient.h').read_text()
    assert 'batterySaver.ntfyAllowed(millis(),false); // ringing returns' in main
    assert 'idle")&&batterySimulated){batterySaver.activity(millis()-powersaver::kIdleMs);}' in main
    assert 'ntfyClient.update(clockTime.wifiConnected(),' in main and 'saveProcessedId' not in (ROOT/'include/BatterySaver.h').read_text()
    assert 'storage::saveBrightness(brightness.value())' in main and 'storage' not in pwm
    assert 'brightness.batteryBlanked()&&(batterySaver.mode()!=powersaver::Mode::Critical||powerProtected)' in main
    assert 'screenMode==ScreenMode::Home&&!powerProtected&&!touchIsStable' in main
    assert '#ifdef MATEJA_BATTERY_DIAGNOSTIC\n  if(!strncmp(command,"battery-test "' in main
    ini=(ROOT/'platformio.ini').read_text();assert ini.count('-DMATEJA_BATTERY_DIAGNOSTIC')==1 and '[env:cyd_battery_saver_diagnostic]' in ini
