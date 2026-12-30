#pragma once
#include <cstdint>
namespace sdstartup {
constexpr uint32_t kFallbackHz=4000000;
constexpr uint32_t kRecoveryClockHz=250000;
constexpr unsigned kRecoveryBytes=64;
constexpr uint32_t kRecoverySettleMs=200;
constexpr uint32_t kFinalSettleMs=350;
// Both finite retries are startup-only; never reset a mounted filesystem or a
// shared/runtime bus. The low-level driver owns its own bounded mount tries.
template<class Mount,class Recover,class Cleanup>
bool mount(uint32_t preferred,uint32_t& actual,Mount attempt,Recover recover,Cleanup cleanup){
  actual=preferred;
  if(attempt(1,actual))return true;
  recover(kRecoverySettleMs);
  actual=preferred<kFallbackHz?preferred:kFallbackHz;
  if(attempt(2,actual))return true;
  recover(kFinalSettleMs);
  if(attempt(3,actual))return true;
  cleanup();return false;
}
}
