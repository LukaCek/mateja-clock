#pragma once

#include <cstdint>

// Pure debounce policy used by the dedicated touch sampler. Sampling is moved
// off the main loop so a bounded TLS handshake cannot make a complete tap
// invisible; handling/rendering still occurs only in the main loop.
namespace touchlogic {

constexpr std::uint8_t kPressedSamples = 3;
constexpr std::uint8_t kReleasedSamples = 4;
constexpr std::uint32_t kMinimumTapMs = 60;
constexpr std::uint32_t kCooldownMs = 250;

struct Event {
  std::uint16_t x = 0;
  std::uint16_t y = 0;
  std::uint32_t durationMs = 0;
};

class Debouncer {
 public:
  bool sample(bool pressed, std::uint16_t x, std::uint16_t y,
              std::uint32_t now, Event& event) {
    if (pressed) {
      released_ = 0;
      if (stable_) return false;
      if (++pressed_ < kPressedSamples) return false;
      pressed_ = 0;
      stable_ = true;
      eligible_ = now - lastActionAt_ >= kCooldownMs;
      x_ = x;
      y_ = y;
      downAt_ = now;
      return false;
    }
    pressed_ = 0;
    if (!stable_ || ++released_ < kReleasedSamples) return false;
    released_ = 0;
    stable_ = false;
    const std::uint32_t duration = now - downAt_;
    if (!eligible_ || duration < kMinimumTapMs) return false;
    lastActionAt_ = now;
    event.x = x_;
    event.y = y_;
    event.durationMs = duration;
    return true;
  }

  bool stable() const { return stable_; }
  std::uint16_t x() const { return x_; }
  std::uint16_t y() const { return y_; }

 private:
  bool stable_ = false;
  bool eligible_ = false;
  std::uint8_t pressed_ = 0;
  std::uint8_t released_ = 0;
  std::uint16_t x_ = 0;
  std::uint16_t y_ = 0;
  std::uint32_t downAt_ = 0;
  std::uint32_t lastActionAt_ = 0;
};

}  // namespace touchlogic
