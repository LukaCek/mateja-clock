#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <algorithm>
using String=std::string;
class __FlashStringHelper;
using boolean=bool;
using byte=uint8_t;
using std::min;
using std::max;
inline void yield() {}
#ifndef PROGMEM
#define PROGMEM
#endif
inline uint32_t hostMillis=0;
inline uint32_t millis(){return hostMillis;}
inline void delay(uint32_t n){hostMillis+=n;}
struct HostSerial { template<class... A> void printf(const char*,A...) {} void println(const char*){} };
inline HostSerial Serial;
struct HostEsp {unsigned getFreeHeap() const{return 100000;}};
inline HostEsp ESP;
