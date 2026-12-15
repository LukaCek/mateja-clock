#pragma once
#include <cstdint>

namespace portalota {
enum class Action : uint8_t { None, Check, Install, Melodies };
enum class Decision : uint8_t { Wait, Dispatch, Timeout, Alarm };
constexpr uint32_t kReconnectDeadlineMs = 120000;

// Main-loop owned, volatile intent. No automatic retry or persistent install
// flag. Unsigned time subtraction also handles millis() wraparound.
struct Deferred {
  Action action = Action::None;
  uint32_t started = 0;
  bool active() const { return action != Action::None; }
  bool queue(Action value, uint32_t now) {
    if (active() || value == Action::None) return false;
    action = value;
    started = now;
    return true;
  }
  Action take() {
    const Action value = action;
    action = Action::None;
    started = 0;
    return value;
  }
  Decision next(uint32_t now, bool stationRestored, bool wifi,
                bool timeValid, bool alarmActive, bool rebootSafe) const {
    if (!active()) return Decision::Wait;
    if (alarmActive) return Decision::Alarm;
    if (now - started >= kReconnectDeadlineMs) return Decision::Timeout;
    if (!stationRestored || !wifi || !timeValid) return Decision::Wait;
    return rebootSafe ? Decision::Dispatch : Decision::Alarm;
  }
};
}  // namespace portalota
