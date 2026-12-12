#pragma once

#include <stdint.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// Process-wide serialization for SD filesystem operations. This API is for
// task context only; callers must not use it from an ISR.
class SdArbiter {
 public:
  struct Diagnostics {
    bool owned;
    TaskHandle_t owner;
    uint32_t heldForMs;
    uint16_t recursionDepth;
  };

  // Waits for at most timeoutMs. Before the scheduler is running (or while it
  // is suspended), this always performs a non-blocking attempt.
  static bool take(uint32_t timeoutMs);
  static bool give();
  static Diagnostics diagnostics();

  class Guard {
   public:
    explicit Guard(uint32_t timeoutMs = 0) : acquired_(SdArbiter::take(timeoutMs)) {}
    ~Guard() {
      if (acquired_) SdArbiter::give();
    }

    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
    Guard(Guard&&) = delete;
    Guard& operator=(Guard&&) = delete;

    bool acquired() const { return acquired_; }
    explicit operator bool() const { return acquired_; }

   private:
    bool acquired_;
  };

 private:
  SdArbiter() = delete;
};
