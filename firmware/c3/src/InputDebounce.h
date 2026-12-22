#pragma once

#include <cstdint>

// Time-based debouncer for a single digital input. Either polarity works:
// call sample(raw, nowMs, debounceMs) with the *logical* level, where the
// active state is supplied by the caller. Emits exactly one edge per stable
// transition:
//   - stable() reports the current decoupled level
//   - risingEdge() is true exactly once when the stable level turns active
//   - fallingEdge() is true exactly once when it turns inactive
//   - changed() is true exactly once for any stable transition
//
// State is only updated when the raw input has been held for the full
// debounce window, so contact bounce cannot produce spurious edges.
class Debouncer {
 public:
  // Start from a known raw level (typically the value read at boot).
  void begin(bool raw, std::uint32_t nowMs);

  // Feed one raw sample. Returns whether a stable transition occurred.
  bool sample(bool raw, std::uint32_t nowMs, std::uint32_t debounceMs);

  bool stable() const { return stable_; }
  bool risingEdge() const { return rising_; }
  bool fallingEdge() const { return falling_; }
  bool changed() const { return changed_; }

  std::uint32_t timeMs() const { return stableSinceMs_; }

 private:
  bool raw_ = false;
  bool stable_ = false;
  bool rising_ = false;
  bool falling_ = false;
  bool changed_ = false;
  std::uint32_t rawSinceMs_ = 0;
  std::uint32_t stableSinceMs_ = 0;
};