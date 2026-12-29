#pragma once
#include <cstdint>
namespace otaadmission {
// Same measured TLS reserve as the independent local-memory/NTFY actor.
// This OTA worker reserves its existing, larger stack before connecting.
constexpr uint32_t kStackBytes = 14336;
constexpr uint32_t kTlsFree = 60U*1024U;
constexpr uint32_t kTlsLargest = 34U*1024U;
constexpr uint32_t kStackFree = 2048U;
constexpr uint32_t kTaskOverhead = 2048U;
inline bool beforeTask(uint32_t free,uint32_t largest){
  return free>=kTlsFree+kStackBytes+kTaskOverhead&&largest>=kTlsLargest;
}
inline bool beforeTls(uint32_t free,uint32_t largest,uint32_t stack){
  return free>=kTlsFree&&largest>=kTlsLargest&&stack>=kStackFree;
}
}
