#pragma once
#include <cstdint>
#include "OtaLogic.h"
namespace autoota {
constexpr uint32_t kCheckInterval=12*60*60, kMinEpoch=1700000000U;
constexpr unsigned kStartHour=10,kEndHour=18,kMinBattery=50,kAlarmMargin=30;
inline bool safe(bool rtc,bool wifi,bool batteryValid,int battery,unsigned hour,int alarmMinutes){return rtc&&wifi&&batteryValid&&battery>=int(kMinBattery)&&battery<=100&&hour>=kStartHour&&hour<kEndHour&&alarmMinutes>int(kAlarmMargin);}
inline bool checkDue(uint32_t now,uint32_t next){return now>=kMinEpoch&&now<=UINT32_MAX-kCheckInterval&&now>=next;}
inline uint64_t versionKey(const otalogic::SemVer& v){return (uint64_t(v.major)<<32)|(uint64_t(v.minor)<<16)|v.patch;}
inline bool attemptAllowed(uint64_t version,uint64_t last){return version!=0&&version>last;}
}
