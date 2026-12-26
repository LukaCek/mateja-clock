#pragma once
#include <Arduino.h>
// Fixture for renderer-only test; no actual NTP/RTC.
class TimeService {
 public:
 struct Snapshot { bool valid=false; int64_t epochSeconds=0; int year=0,yearDay=0,hour=0,minute=0,day=0,weekday=0,month=0; };
 Snapshot value{};
 bool online=true;
 int32_t offset=3600;
 const Snapshot& snapshot() const{return value;}
 bool wifiConnected() const{return online;}
 int32_t utcOffsetSeconds() const{return offset;}
};
