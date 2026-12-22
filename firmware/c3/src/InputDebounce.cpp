#include "InputDebounce.h"

void Debouncer::begin(bool raw, std::uint32_t nowMs) {
  raw_ = raw;
  stable_ = raw;
  rawSinceMs_ = nowMs;
  stableSinceMs_ = nowMs;
  rising_ = false;
  falling_ = false;
  changed_ = false;
}

bool Debouncer::sample(bool raw, std::uint32_t nowMs,
                       std::uint32_t debounceMs) {
  rising_ = false;
  falling_ = false;
  changed_ = false;

  if (raw != raw_) {
    raw_ = raw;
    rawSinceMs_ = nowMs;
  }

  if (raw_ != stable_ && nowMs - rawSinceMs_ >= debounceMs) {
    const bool oldStable = stable_;
    stable_ = raw_;
    stableSinceMs_ = nowMs;
    rising_ = !oldStable && stable_;
    falling_ = oldStable && !stable_;
    changed_ = true;
  }
  return changed_;
}