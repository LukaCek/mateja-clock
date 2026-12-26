#pragma once
#include <Arduino.h>
class Print {
 public:
 virtual ~Print() = default;
 virtual size_t write(uint8_t)=0;
 size_t print(const char* s) { return write(reinterpret_cast<const uint8_t*>(s),strlen(s)); }
 size_t write(const uint8_t* p,size_t n) {
   size_t wrote=0; for(size_t i=0;i<n;++i) wrote+=write(p[i]); return wrote;
 }
};
