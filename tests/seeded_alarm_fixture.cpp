#include <Arduino.h>
#include <SD.h>
#include <nvs.h>
#include <sys/time.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <array>
#include "AlarmService.h"
#include "DeviceStore.h"
#include "RtcLinkCore.h"
#include "AlarmSwitchGuard.h"

using namespace alarmclock;
using Snap = TimeService::Snapshot;
bool storage::validRepository(const char*, size_t) {return false;}
int64_t monotonicUs=1000000;
time_t systemEpoch=0, rtcEpoch=0;
bool online=false;
struct {int RSSI(){return -60;}} WiFi;
void configTzTime(const char*,const char*,const char*){}
bool TimeService::wifiConnected()const{return online;}
time_t fakeTime(time_t* out){if(out)*out=systemEpoch;return systemEpoch;}
void setNtpProof(bool value);
void syncNtp(time_t epoch);
int seed=-1, step=-1, action=-1;
#define CHECK(v) do { if(!(v)){std::fprintf(stderr,"FAIL seed=%d step=%d action=%d %s:%d: %s\n",seed,step,action,__FILE__,__LINE__,#v);std::abort();}}while(0)
bool equal(const AlarmConfig&a,const AlarmConfig&b){
 return a.softwareEnabled==b.softwareEnabled&&a.hour==b.hour&&a.minute==b.minute&&a.daysMask==b.daysMask&&a.snoozeMinutes==b.snoozeMinutes&&a.volume==b.volume;
}
time_t civil(int y,int m,int d,int h,int min,int isdst=-1){
 tm t{};t.tm_year=y-1900;t.tm_mon=m-1;t.tm_mday=d;t.tm_hour=h;t.tm_min=min;t.tm_isdst=isdst;return mktime(&t);
}
int64_t due(const AlarmConfig&c,const Snap&s){
 if(!s.valid)return 0;
 // Independent enumeration of actual elapsed seconds on minute boundaries.
 for(time_t q=s.epochSeconds-s.epochSeconds%60;q>=s.epochSeconds-600;q-=60){
   tm t{};localtime_r(&q,&t);
   if(t.tm_hour==c.hour&&t.tm_min==c.minute&&(c.daysMask&(1<<((t.tm_wday+6)%7))))
     return (t.tm_year+1900)*100000000LL+(t.tm_mon+1)*1000000+t.tm_mday*10000+t.tm_hour*100+t.tm_min;
 }
 return 0;
}
std::array<unsigned long long,16> counts{};
unsigned long long rings=0, rerings=0, consumed=0, acceptedEdits=0, rejectedEdits=0, healthyBoots=0, inhibitedBoots=0, ackErrors=0;
void init(AlarmService& a,AlarmConfig cfg,int64_t key=0){
 flash={};SD={};nowMs=1000;monotonicUs=1000000;
 char json[384];CHECK(serializeSettingsJson(cfg,key,json,sizeof(json)));
 SD.files["/clock/config/settings.json"]=json;
 storage::begin();a.begin(true);CHECK(storage::healthy());CHECK(equal(a.config(),cfg));CHECK(a.handledOccurrence()==key);
}
void setclock(TimeService& t,time_t wall,bool valid){
 systemEpoch=valid?wall:0;rtcEpoch=valid?wall:0;t.update();
 CHECK(t.snapshot().valid==valid);
 if(valid)CHECK(t.snapshot().epochSeconds==wall);
}
unsigned ringingUiCalls=0;
void showRinging(){++ringingUiCalls;}
void serialTest(AlarmService&,TimeService&);
void targeted(){
 AlarmService a;TimeService t;t.setFallbackEpochProvider([]{return rtcEpoch;});setNtpProof(false);
 // Fall-back repeats the civil 02:30 minute but not its acknowledgement.
 init(a,{true,2,30,127,1,57});auto first=civil(2027,10,31,2,30,1);
 setclock(t,first,true);CHECK(a.update(t.snapshot()));CHECK(a.stop(t.snapshot()));
 auto key=a.handledOccurrence();CHECK(key==202710310230LL);
 storage::begin();a.begin(false);auto second=civil(2027,10,31,2,30,0);
 CHECK(second-first==3600);setclock(t,second,true);CHECK(!a.update(t.snapshot()));
 // Missing spring-forward minute must not be manufactured.
 init(a,{true,2,30,127,1,57});auto begin=civil(2027,3,28,1,55);
 for(int i=0;i<80;i++){setclock(t,begin+i*60,true);CHECK(!a.update(t.snapshot()));}
 // Yesterday's late alarm on today's midnight, including grace boundary.
 init(a,{true,23,55,127,1,57});auto midnight=civil(2027,1,1,0,5);
 setclock(t,midnight,true);CHECK(a.update(t.snapshot()));CHECK(a.activeOccurrenceKey()==202612312355LL);CHECK(a.stop(t.snapshot()));
 init(a,{true,23,55,127,1,57});setclock(t,midnight+1,true);CHECK(!a.update(t.snapshot()));
 // Failed reset never clears durable acknowledgement.
 init(a,{true,7,30,127,1,57},202612270730LL);flash.free=0;
 CHECK(!a.resetHandledDay());CHECK(a.handledOccurrence()==202612270730LL);
 // Test command cannot steal a currently scheduled occurrence.
 init(a,{true,7,30,127,1,57});setclock(t,civil(2026,12,27,7,30),true);
 CHECK(a.update(t.snapshot()));a.testRing(t.snapshot());
 CHECK(a.origin()==AlarmOrigin::Scheduled);CHECK(a.stop(t.snapshot()));
 CHECK(a.handledOccurrence()==202612270730LL);CHECK(!a.update(t.snapshot()));
 // The real serial Test case is exercised against actual engine: a snoozed
 // occurrence retains origin and deadline, and the closed gate doesn't show UI.
 init(a,{true,7,30,127,1,57});setclock(t,civil(2026,12,27,7,30),true);
 CHECK(a.update(t.snapshot()));CHECK(a.snooze(t.snapshot()));
 unsigned calls=ringingUiCalls;serialTest(a,t);CHECK(ringingUiCalls==calls);
 CHECK(a.state()==AlarmState::Snoozed&&a.origin()==AlarmOrigin::Scheduled);
 monotonicUs+=60000000;CHECK(a.update(t.snapshot()));CHECK(a.stop(t.snapshot()));
 CHECK(a.handledOccurrence()==202612270730LL);CHECK(!a.update(t.snapshot()));
 a.setHardwareAllowed(false);serialTest(a,t);CHECK(ringingUiCalls==calls);
 CHECK(a.state()==AlarmState::Armed);a.setHardwareAllowed(true);
 serialTest(a,t);CHECK(ringingUiCalls==calls+1);CHECK(a.origin()==AlarmOrigin::Test);
 CHECK(a.stop(t.snapshot()));CHECK(a.handledOccurrence()==202612270730LL);
}
void sequence(int seedval,int steps){
 std::mt19937 rng(seedval);auto rand=[&](unsigned n){return rng()%n;};
 AlarmService a;TimeService t;t.setFallbackEpochProvider([]{return rtcEpoch;});
 time_t wall=civil(2027,1,1,7,29)+(seedval%365)*86400LL;
 setNtpProof(false);bool proof=false,gate=true;
 init(a,{true,7,30,127,1,57});auto expectedCfg=a.config();int64_t durable=0;
 uint64_t snooze=0;bool durableKnown=true;
 for(step=0;step<steps;++step){
   action=rand(16);++counts[action];
   auto prev=a.state();auto origin=a.origin();auto active=a.activeOccurrenceKey();auto oldkey=a.handledOccurrence();
   bool failure=false;
   nowMs+=rand(30000);monotonicUs=1000LL*nowMs;
   wall+=(rand(7)==0?int(rand(172800))-86400:int(rand(180)));
   bool valid=rand(5)!=0;
   systemEpoch=valid?wall:0;rtcEpoch=valid&&rand(3)?wall:0;
   online=rand(2);
   if(rand(20)==0&&valid){syncNtp(wall);proof=true;}
   if(valid&&(!proof||systemEpoch==0)&&!rtcEpoch)valid=false;
   t.update();
   CHECK(t.snapshot().valid==valid);
   if(valid)CHECK(t.snapshot().epochSeconds==wall);
   const auto& s=t.snapshot();
   switch(action){
    case 0:case 1:case 2:case 3:case 4:{
      // Increase density around actual due times, overlaps, invalid epochs.
      if(action==0){
       tm local{};localtime_r(&wall,&local);local.tm_hour=a.config().hour;local.tm_min=a.config().minute;local.tm_sec=0;local.tm_isdst=-1;
       wall=mktime(&local)+int(rand(621))-10;
       setclock(t,wall,true);valid=true;
      }
      const auto k=due(a.config(),t.snapshot());bool should=false;
      if(prev==AlarmState::Snoozed&&gate&&uint64_t(nowMs)>=snooze)should=true;
      if(prev==AlarmState::Armed&&a.config().softwareEnabled&&k>oldkey&&gate)should=true;
      CHECK(a.update(t.snapshot())==should);
      if(should){if(prev==AlarmState::Snoozed)++rerings;else ++rings;CHECK(a.state()==AlarmState::Ringing);
       CHECK(a.activeOccurrenceKey()==(prev==AlarmState::Snoozed?active:k));}
      if(prev==AlarmState::Armed&&a.config().softwareEnabled&&k>oldkey&&!gate){
       ++consumed;CHECK(a.handledOccurrence()==k);
       if(storage::healthy()){durable=k;durableKnown=true;}else durableKnown=false;
      }
      break;}
    case 5: {
      bool accepted=a.snooze(s);CHECK(accepted==(prev==AlarmState::Ringing&&gate));
      if(accepted){snooze=nowMs+60000ULL*a.config().snoozeMinutes;CHECK(a.state()==AlarmState::Snoozed);CHECK(a.activeOccurrenceKey()==active);}
      break;}
    case 6:case 7:{
      // Switch off follows main's stop-before-gate closure order.
      bool stopping=prev!=AlarmState::Armed;
      if(rand(5)==0){flash.failAt=flash.writes+1+rand(4);failure=true;}
      CHECK(a.stop(s)==stopping);flash.failAt=0;
      if(stopping){auto k=origin==AlarmOrigin::Scheduled?std::max(oldkey,active):oldkey;CHECK(a.handledOccurrence()==k);
        if(k!=oldkey){if(storage::healthy()){durable=k;durableKnown=true;}else {durableKnown=false;++ackErrors;}}}
      if(action==7){gate=!gate;a.setHardwareAllowed(gate);}
      break;}
    case 8:case 9:case 10:case 11:{
      auto next=a.config();
      if(action==8)next.softwareEnabled=!next.softwareEnabled;
      if(action==9){next.hour=rand(24);next.minute=rand(60);}
      if(action==10)next.daysMask=1+rand(127);
      if(action==11){next.snoozeMinutes=1+rand(60);next.volume=rand(101);}
      if(rand(3)==0){failure=true;flash.failAt=flash.writes+1+rand(4);}
      if(rand(15)==0){failure=true;flash.free=0;}
      bool ok=a.applyConfig(next);flash.failAt=0;flash.free=472;
      if(ok){++acceptedEdits;expectedCfg=next;durable=a.handledOccurrence();durableKnown=true;}
      else {++rejectedEdits;CHECK(equal(a.config(),expectedCfg));CHECK(a.handledOccurrence()==oldkey);if(failure)durableKnown=false;}
      break;}
    case 12:{
      if(prev==AlarmState::Armed){a.testRing(s);
       CHECK((a.state()==AlarmState::Ringing)==gate);
       if(gate){CHECK(a.origin()==AlarmOrigin::Test&&a.activeOccurrenceKey()==0);}}
      break;}
    case 13:{
      // Reboot with actual DeviceStore records, never silently assume a failed commit durable.
      const auto previousCfg=expectedCfg;
      storage::begin();a.begin(rand(2));
      a.setHardwareAllowed(gate);
      CHECK(a.state()==AlarmState::Armed&&a.activeOccurrenceKey()==0);
      if(durableKnown&&storage::healthy()){CHECK(a.handledOccurrence()==durable);CHECK(equal(a.config(),previousCfg));}
      if(!storage::healthy()){++inhibitedBoots;CHECK(!a.config().softwareEnabled);}else ++healthyBoots;
      expectedCfg=a.config();durable=a.handledOccurrence();durableKnown=storage::healthy();
      proof=false;setNtpProof(false);t=TimeService{};t.setFallbackEpochProvider([]{return rtcEpoch;});
      break;}
    case 14:{
      // Explicit reset allowed in developer path. Inject storage fault.
      if(rand(2)){flash.free=0;failure=true;}
      bool ok=a.resetHandledDay();flash.free=472;
      if(ok){CHECK(a.handledOccurrence()==0);durable=0;durableKnown=true;}
      else {CHECK(a.handledOccurrence()==oldkey);if(failure)durableKnown=false;}
      break;}
    case 15:{
      // Rehearse SD backup writes without changing alarm settings.
      storage::backupTick();break;}
   }
   CHECK(validateAlarmConfig(a.config()));CHECK(equal(a.config(),expectedCfg));CHECK(a.hardwareAllowed()==gate);
   if(a.state()==AlarmState::Armed)CHECK(a.origin()==AlarmOrigin::None&&a.activeOccurrenceKey()==0);
   if(a.origin()==AlarmOrigin::Scheduled)CHECK(a.activeOccurrenceKey()>0);
   if(a.origin()==AlarmOrigin::Test)CHECK(a.activeOccurrenceKey()==0);
 }
}
void switchTargeted(){
 using alarmswitch::Decision;using alarmswitch::Guard;
 Guard g;g.beginRinging(1000);
 CHECK(g.observe(1,false,1100)==Decision::kPending);
 CHECK(g.observe(2,true,1200)==Decision::kBounceRejected);
 CHECK(g.observe(2,false,1250)==Decision::kNone); // same sequence can't invent an OFF
 CHECK(g.observe(3,false,1300)==Decision::kPending);
 CHECK(g.observe(4,false,1450)==Decision::kPending);
 CHECK(g.observe(5,false,1650)==Decision::kConfirmed);
 g.beginRinging(1000);
 CHECK(g.observe(1,false,1100)==Decision::kPending);
 CHECK(g.poll(2100)==Decision::kTimedOut);
 CHECK(g.observe(2,false,2500)==Decision::kNone); // no new intentional edge
 CHECK(g.observe(3,true,3000)==Decision::kNone);
 CHECK(g.observe(3,false,3200)==Decision::kNone);
 CHECK(g.observe(4,false,3200)==Decision::kImmediate);
 g.beginRinging(1000);
 CHECK(g.observe(1,false,1100)==Decision::kPending);
 CHECK(g.observe(2,false,1200)==Decision::kPending);
 CHECK(g.observe(3,false,2200)==Decision::kTimedOut); // no late confirmation before poll
 // wrap of both MCU millis and uint32 observation sequence.
 g.beginRinging(0xffffff00u);
 CHECK(g.observe(0xfffffffeu,false,0xffffff10u)==Decision::kPending);
 CHECK(g.observe(0xffffffffu,true,0xffffff30u)==Decision::kBounceRejected);
 CHECK(g.observe(0,false,0xffffff50u)==Decision::kPending);
 CHECK(g.observe(1,false,0xffffffa0u)==Decision::kPending);
 CHECK(g.observe(2,false,0x000000b0u)==Decision::kConfirmed);
}
void switchProtocolSequence(int seedval,int repeats){
 using alarmswitch::Decision;using alarmswitch::Guard;
 std::mt19937 rng(seedval^0x091abbccu);
 for(step=0;step<repeats;++step){
  RtcLinkCore core;Guard guard;
  uint64_t start=1000+(rng()%2?0xffffff00ULL:0),tick=start;
  guard.beginRinging(uint32_t(tick));action=24+rng()%3;
  auto send=[&](bool on,unsigned delay,bool status,bool corrupt=false){
   tick+=delay;uint8_t bytes[rtclink::kMaxFrame];uint8_t n=0;
   if(status){rtclink::Status value{};value.alarmSwitchOn=on;n=rtclink::encodeStatus(value,bytes,sizeof(bytes));}
   else n=rtclink::encodeAlarmSwitch(on,bytes,sizeof(bytes));
   CHECK(n>0);if(corrupt)bytes[n-1]^=1;
   auto prior=core.switchObservationSequence();
   for(unsigned j=0;j<n;++j)core.pushByte(bytes[j],tick);
   CHECK(core.switchObservationSequence()==prior+!corrupt);
   if(corrupt)return Decision::kNone;
   auto result=guard.observe(core.switchObservationSequence(),core.alarmSwitchOn(),uint32_t(tick));
   CHECK(guard.observe(core.switchObservationSequence(),!core.alarmSwitchOn(),uint32_t(tick))==Decision::kNone);
   return result;
  };
  CHECK(send(false,1+rng()%100,rng()%2)==Decision::kPending);
  if(action==24){
   CHECK(send(true,1+rng()%100,rng()%2)==Decision::kBounceRejected);
   CHECK(send(false,1+rng()%100,rng()%2,true)==Decision::kNone);
   CHECK(send(false,1+rng()%100,rng()%2)==Decision::kPending);
   CHECK(guard.offObservationCount()==1);
   CHECK(send(false,100,rng()%2)==Decision::kPending);
   CHECK(send(false,250+rng()%100,rng()%2)==Decision::kConfirmed);
  }else if(action==25){
   tick+=1000;CHECK(guard.poll(uint32_t(tick))==Decision::kTimedOut);
   CHECK(send(false,1000+rng()%100,rng()%2)==Decision::kNone);
   CHECK(send(true,1+rng()%100,rng()%2)==Decision::kNone);
   CHECK(send(false,1+rng()%100,rng()%2)==Decision::kImmediate);
  }else{
   CHECK(send(false,100,rng()%2)==Decision::kPending);
   CHECK(send(false,1000,rng()%2)==Decision::kTimedOut);
   CHECK(send(false,10,rng()%2)==Decision::kNone);
   CHECK(send(true,1000,rng()%2)==Decision::kNone);
   CHECK(send(false,10,rng()%2)==Decision::kImmediate);
  }
  guard.end();
 }
}
void rtcFaultSequence(int seedval,int steps){
 std::mt19937 rng(seedval^0x72243u);
 RtcLinkCore core;TimeService clock;AlarmService alarm;
 int64_t tick=1000,sampleAt=0,lastSeen=0,battAt=0;uint32_t sample=0;
 uint16_t cell=0;bool battValid=false,rtcValid=false;
 setNtpProof(false);systemEpoch=0;online=false;
 auto base=civil(2027,3,28,1,55);
 init(alarm,{true,2,30,127,1,57});
 clock.setFallbackEpochProvider([&]{return core.estimatedRtcEpoch(tick);});
 auto read=[&](uint8_t* b,uint8_t len){CHECK(len>0);for(unsigned i=0;i<len;++i)core.pushByte(b[i],tick);};
 for(step=0;step<steps;++step){
  tick+=1+rng()%25000;nowMs=tick;monotonicUs=tick*1000;
  action=16+rng()%8;
  uint8_t bytes[rtclink::kMaxFrame];uint8_t n=0;
  switch(action){
    case 16:case 17:
      sample=base+tick/1000;sampleAt=tick;rtcValid=true;lastSeen=tick;
      n=rtclink::encodeRtcTime(sample,bytes,sizeof(bytes));read(bytes,n);break;
    case 18:
      rtcValid=false;lastSeen=tick;n=rtclink::encodeRtcInvalid(bytes,sizeof(bytes));read(bytes,n);break;
    case 19: {
      n=rtclink::encodeRtcTime(1,bytes,sizeof(bytes));bytes[n-1]^=1;auto prev=core.crcErrors();read(bytes,n);CHECK(core.crcErrors()==prev+1);break;}
    case 20:{
      cell=2500+rng()%1801;battAt=tick;battValid=true;lastSeen=tick;
      n=rtclink::encodeBatteryStatus({true,cell},bytes,sizeof(bytes));read(bytes,n);break;}
    case 21:
      battValid=false;battAt=tick;lastSeen=tick;n=rtclink::encodeBatteryStatus({false,0},bytes,sizeof(bytes));read(bytes,n);break;
    case 22:
      n=rtclink::encodePong(bytes,sizeof(bytes));lastSeen=tick;read(bytes,n);break;
    case 23:
      break;
  }
  core.onTick(tick);core.clearOutFrame();
  bool connected=lastSeen&&tick-lastSeen<12000;
  if(!connected)battValid=false;
  bool fresh=rtcValid&&tick-sampleAt<90000;
  CHECK(core.connected(tick)==connected);
  CHECK(core.estimatedRtcEpoch(tick)==(fresh?sample+(tick-sampleAt)/1000:0));
  bool known=connected&&battValid&&tick-battAt<15000;
  CHECK(core.batteryKnown(tick)==known);if(known)CHECK(core.batteryMv()==cell);
  clock.update();CHECK(clock.snapshot().valid==fresh);
  if(fresh)CHECK(clock.snapshot().epochSeconds==core.estimatedRtcEpoch(tick));
  // An RTC loss must not produce a new scheduled ring; still permit an
  // already ringing alarm to be stopped using the normal service.
  bool should=alarm.state()==AlarmState::Armed&&due(alarm.config(),clock.snapshot())>alarm.handledOccurrence();
  CHECK(alarm.update(clock.snapshot())==should);
  if(alarm.state()==AlarmState::Ringing)CHECK(alarm.stop(clock.snapshot()));
 }
}
int main(int argc,char**argv){
 setenv("TZ","CET-1CEST,M3.5.0,M10.5.0/3",1);tzset();
 targeted();switchTargeted();int start=argc>1?atoi(argv[1]):0,n=argc>2?atoi(argv[2]):300,steps=argc>3?atoi(argv[3]):1000;
 for(seed=start;seed<start+n;++seed){sequence(seed,steps);rtcFaultSequence(seed,steps/2);switchProtocolSequence(seed,steps/10);}
 std::printf("seeds=%d..%d steps=%d alarm_actions=%lld rtc_actions=%lld switch_episodes=%lld\n",start,start+n-1,steps,1LL*n*steps,1LL*n*(steps/2),1LL*n*(steps/10));
 std::printf("scheduled_rings=%llu snooze_rerings=%llu hardware_consumed=%llu edit_success=%llu edit_failure=%llu boot_healthy=%llu boot_inhibited=%llu ack_storage_error=%llu\n",rings,rerings,consumed,acceptedEdits,rejectedEdits,healthyBoots,inhibitedBoots,ackErrors);
 for(unsigned i=0;i<counts.size();++i)std::printf("action[%u]=%llu\n",i,counts[i]);
}
