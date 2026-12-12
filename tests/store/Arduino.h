#pragma once
#include <cstdint>
inline uint32_t nowMs;
inline uint32_t millis() { return nowMs; }
inline uint32_t micros() { return nowMs * 1000; }
inline struct Console {
  void println(const char*) {}
  void printf(const char*, ...) {}
} Serial;
