#pragma once

#include <cstdint>

// Own only the temporary modem-sleep override we actually applied. Driver
// get/set operate on the RAM-only power-saving mode; no credential writes.
// A nonzero mode may be MIN or MAX modem sleep. Never block alarm startup on
// a network error, and don't overwrite a different policy selected later.
class AudioWifiSleepGuard {
 public:
  static constexpr uint8_t kNone = 0;
  bool held() const { return held_; }

  template<class Driver> bool acquire(Driver& d) {
    if (!d.connected()) return false;
    uint8_t current = kNone;
    if (!d.get(current)) return false;
    if (held_ && current == kNone) return true;
    held_ = false;
    if (current == kNone) return true; // Already disabled by another owner.
    if (!d.set(kNone)) return false;
    previous_ = current;
    held_ = true;
    return true;
  }

  template<class Driver> bool release(Driver& d) {
    if (!held_) return true;
    uint8_t current = kNone;
    // Driver may have gone offline; retain pending restoration for idle retry.
    if (!d.get(current)) return false;
    if (current != kNone) { held_ = false; return true; }
    if (!d.set(previous_)) return false;
    held_ = false;
    return true;
  }
 private:
  uint8_t previous_ = kNone;
  bool held_ = false;
};
