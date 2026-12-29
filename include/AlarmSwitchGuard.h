#pragma once

#include <cstdint>

// Debounce/confirmation for a physical-switch OFF transition observed
// immediately after a scheduled alarm starts Ringing. The C3's switch is a
// mechanical contact whose edge can bounce or glitch; a spurious OFF used to
// stop the alarm and consume the occurrence within milliseconds of Ringing.
//
// The guard only debounces OFF edges inside a short protection window that
// begins when Ringing starts. Confirmation requires several *distinct*
// observations (distinct sequence numbers) so a single cached status value can
// never satisfy the threshold. A return to ON is treated as a bounce and the
// alarm keeps ringing.
//
// A stably-OFF gate that is already OFF before the scheduled minute never rings
// in the first place (handled by the existing hardware gate), so this guard is
// only ever consulted for a live OFF edge while Ringing.
namespace alarmswitch {

enum class Decision : std::uint8_t {
  kNone,           // observation is not an actionable OFF edge
  kImmediate,      // OFF outside the protection window -> stop now
  kPending,        // OFF inside the window -> keep audio, await confirmation
  kConfirmed,      // enough distinct OFF observations -> stop normally
  kBounceRejected, // ON returned while confirming -> keep ringing
  kTimedOut,       // confirmation did not complete in time -> keep ringing
};

enum class State : std::uint8_t {
  kIdle,       // not ringing
  kProtecting, // ringing, inside the debounce window, no OFF yet
  kConfirming, // first OFF seen, collecting fresh observations
  kConfirmed,  // confirmed physical switch OFF
  kRejected,   // bounce rejected; a subsequent fresh OFF starts a new edge
  kTimedOut,   // confirmation timed out; require fresh ON before another OFF
};

class Guard {
 public:
  static constexpr std::uint32_t kProtectionWindowMs = 2000;
  static constexpr std::uint32_t kConfirmDurationMs = 350;
  static constexpr std::uint32_t kHardTimeoutMs = 1000;
  static constexpr std::uint32_t kStatusRequestIntervalMs = 120;
  static constexpr std::uint8_t kRequiredOffObservations = 3;

  // Begin a Ringing episode (scheduled or test). Resets all confirmation state
  // and starts the protection window.
  void beginRinging(std::uint32_t nowMs);

  // Leave Ringing for any reason (stop, snooze, disable). Idempotent.
  void end();

  bool ringing() const { return state_ != State::kIdle; }
  State state() const { return state_; }
  bool confirming() const { return state_ == State::kConfirming; }
  bool inProtectionWindow(std::uint32_t nowMs) const;
  std::uint8_t offObservationCount() const { return offCount_; }
  std::uint8_t onObservationCount() const { return onCount_; }
  std::uint32_t firstOffAtMs() const { return firstOffAtMs_; }
  std::uint32_t firstOffSequence() const { return firstOffSequence_; }
  std::uint32_t lastSequence() const { return lastSequence_; }
  std::uint32_t lastObservationAtMs() const { return lastObservationAtMs_; }
  bool lastObservationOn() const { return lastObservationOn_; }
  std::uint32_t lastStatusRequestAtMs() const { return lastStatusRequestAtMs_; }
  std::uint32_t confirmedAtMs() const { return confirmedAtMs_; }

  // Records that a fresh STATUS request was dispatched at nowMs. Returns true
  // when a new request is due for the current confirmation (rate-limited).
  bool statusRequestDue(std::uint32_t nowMs) const;
  void noteStatusRequest(std::uint32_t nowMs) { lastStatusRequestAtMs_ = nowMs; }

  // Feed one observation. sequence must be strictly newer than the last seen
  // sequence to count; duplicate/stale observations are ignored.
  Decision observe(std::uint32_t sequence, bool on, std::uint32_t nowMs);

  // Drive time-based transitions (confirmation completion, hard timeout)
  // without a new observation.
  Decision poll(std::uint32_t nowMs);

 private:
  Decision confirmCheck(std::uint32_t nowMs);

  State state_ = State::kIdle;
  std::uint32_t ringingStartMs_ = 0;
  std::uint32_t firstOffAtMs_ = 0;
  std::uint32_t firstOffSequence_ = 0;
  std::uint32_t lastSequence_ = 0;
  bool haveSequence_ = false;
  std::uint32_t lastObservationAtMs_ = 0;
  std::uint32_t lastStatusRequestAtMs_ = 0;
  std::uint32_t confirmedAtMs_ = 0;
  bool lastObservationOn_ = true;
  std::uint8_t offCount_ = 0;
  std::uint8_t onCount_ = 0;
};

using AlarmSwitchGuard = Guard;

}  // namespace alarmswitch
