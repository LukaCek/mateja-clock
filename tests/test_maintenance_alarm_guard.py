"""Elapsed maintenance guard vs UTC-minute reference, no device."""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_elapsed_maintenance_guard_reference(tmp_path):
    src=tmp_path/"guard.cpp"
    src.write_text(r'''
#include "AlarmLogic.h"
#include <cassert>
#include <cstdlib>
#include <ctime>
#include <cstdint>
#include <cstdio>
#include <random>
using namespace alarmclock;
ClockSample at(std::time_t epoch){
 std::tm t{};assert(localtime_r(&epoch,&t));
 return {true,epoch,t.tm_year+1900,t.tm_yday,t.tm_wday,t.tm_mon+1,t.tm_mday,t.tm_hour,t.tm_min};
}
std::time_t civil(int y,int m,int d,int h,int mi,int dst=-1){
 std::tm t{};t.tm_year=y-1900;t.tm_mon=m-1;t.tm_mday=d;t.tm_hour=h;t.tm_min=mi;t.tm_isdst=dst;return std::mktime(&t);
}
int reference(ClockSample now,const AlarmConfig& cfg,std::int64_t handled){
 // Independent exhaustive UTC minute scan. Same actual civil matching as
 // production engine, but no date construction or DST-normalization guesses.
 for(int i=-10;i<kNoScheduledAlarmMinutes;++i){
   const auto atTime=at(now.epochSeconds/60*60+i*60);
   if(atTime.hour!=cfg.hour||atTime.minute!=cfg.minute||!(cfg.daysMask&(1<<((atTime.tmWday+6)%7))))continue;
   if(makeOccurrenceKey(atTime.localYear,atTime.localMonth,atTime.localDay,atTime.hour,atTime.minute)<=handled)continue;
   return i<0?0:i;
 }
 return kNoScheduledAlarmMinutes;
}
int main(){
 setenv("TZ","CET-1CEST,M3.5.0,M10.5.0/3",1);tzset();
 MaintenanceAlarmGuard guard;std::mt19937 rng(20271227);
 unsigned cases=0,engineChecks=0,cacheChecks=0;
 auto check=[&](std::time_t epoch,AlarmConfig cfg,std::int64_t handled){
   ClockSample now=at(epoch);const int expected=reference(now,cfg,handled);
   const int actual=guard.minutesUntil(now,cfg,true,handled);
   if(actual!=expected){fprintf(stderr,"Mismatch %lld h=%u m=%u mask=%u handled=%lld expected=%d actual=%d\n",(long long)epoch,cfg.hour,cfg.minute,cfg.daysMask,(long long)handled,expected,actual);abort();}
   ++cases;
   assert(guard.minutesUntil(at(epoch+59),cfg,true,handled)==expected);++cacheChecks;
   AlarmEngine engine(cfg);engine.restoreLastHandledOccurrenceKey(handled);
   assert(engine.update(now)==(expected==0));++engineChecks;
   if(expected>0&&expected<kNoScheduledAlarmMinutes){
     assert(engine.update(at(epoch+expected*60)));++engineChecks;
   }
 };
 for(int y=2025;y<2100;++y){
   for(int month:{3,10}){
     auto end=civil(y,month,31,12,0);auto endAt=at(end);
     auto d=endAt.localDay-endAt.tmWday;
     auto transition=month==3?civil(y,month,d,3,0,1):civil(y,month,d,2,0,0);
     for(int minute=0;minute<60;minute+=3){
       AlarmConfig a(true,2,minute,64,10,57);
       AlarmConfig b(true,3,minute,64,10,57);
       check(transition-5*60,a,0);check(transition-5*60,b,0);
       if(month==10)check(transition-5*60,a,makeOccurrenceKey(y,month,d,2,minute));
     }
     for(int offset=-90;offset<=90;offset+=15){
       const auto ep=transition+offset*60;
       AlarmConfig c(true,rng()%24,rng()%60,1+rng()%127,10,57);
       check(ep,c,0);
     }
   }
   for(int j=0;j<20;++j){
     auto epoch=civil(y,1+rng()%12,1+rng()%28,rng()%24,rng()%60);
     AlarmConfig a(true,rng()%24,rng()%60,1+rng()%127,10,57);
     check(epoch,a,0);
   }
 }
 printf("guard reference cases=%u engine_checks=%u cached_minute_checks=%u\n",cases,engineChecks,cacheChecks);
}
''')
    binary=tmp_path/"guard"
    subprocess.run(["g++","-std=c++17","-O2","-Wall","-Wextra","-Werror",
                    "-I",str(ROOT/"include"),str(src),str(ROOT/"src/AlarmLogic.cpp"),
                    "-o",str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
