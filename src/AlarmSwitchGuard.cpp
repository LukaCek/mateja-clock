#include "AlarmSwitchGuard.h"

namespace alarmswitch {
namespace {

bool sequenceIsNewer(std::uint32_t candidate, std::uint32_t previous) {
  return static_cast<std::int32_t>(candidate - previous) > 0;
}

}  // namespace

void Guard::beginRinging(std::uint32_t nowMs) {
  state_ = State::kProtecting;
  ringingStartMs_ = nowMs;
  firstOffAtMs_ = 0;
  firstOffSequence_ = 0;
  lastSequence_ = 0;
  haveSequence_ = false;
  lastObservationAtMs_ = 0;
  lastStatusRequestAtMs_ = 0;
  confirmedAtMs_ = 0;
  lastObservationOn_ = true;
  offCount_ = 0;
  onCount_ = 0;
}

void Guard::end() { state_ = State::kIdle; }

bool Guard::inProtectionWindow(std::uint32_t nowMs) const {
  return state_ == State::kProtecting &&
         (nowMs - ringingStartMs_) <= kProtectionWindowMs;
}

bool Guard::statusRequestDue(std::uint32_t nowMs) const {
  if (state_ != State::kConfirming) {
    return false;
  }
  if (lastStatusRequestAtMs_ == 0) {
    return true;
  }
  return (nowMs - lastStatusRequestAtMs_) >= kStatusRequestIntervalMs;
}

Decision Guard::observe(std::uint32_t sequence, bool on,
                               std::uint32_t nowMs) {
  if (state_ == State::kIdle || state_ == State::kConfirmed) {
    return Decision::kNone;
  }
  if (haveSequence_ && !sequenceIsNewer(sequence, lastSequence_)) {
    return Decision::kNone;  // stale or duplicate observation
  }
  haveSequence_ = true;
  lastSequence_ = sequence;
  lastObservationAtMs_ = nowMs;
  lastObservationOn_ = on;

  // A rejected bounce already observed a fresh ON. A timed-out OFF has
  // not, so ignore subsequent OFF until a new ON proves a fresh edge.
  // Never leave an entire ongoing alarm permanently unable to stop.
  if (state_ == State::kTimedOut && !on) return Decision::kNone;
  if (state_ == State::kRejected || state_ == State::kTimedOut) {
    state_ = State::kProtecting;
    offCount_ = 0;
    firstOffAtMs_ = firstOffSequence_ = lastStatusRequestAtMs_ = 0;
  }

  if (on) {
    if (state_ == State::kConfirming) {
      state_ = State::kRejected;
      return Decision::kBounceRejected;
    }
    if (onCount_ < UINT8_MAX) ++onCount_;
    return Decision::kNone;
  }

  if (state_ == State::kProtecting) {
    if ((nowMs - ringingStartMs_) > kProtectionWindowMs) {
      return Decision::kImmediate;
    }
    state_ = State::kConfirming;
    firstOffAtMs_ = nowMs;
    firstOffSequence_ = sequence;
    offCount_ = 1;
    return Decision::kPending;
  }

  // An incoming observation may precede the loop's poll(). Apply the same
  // hard deadline here, so a late frame cannot confirm a timed-out edge.
  if ((nowMs - firstOffAtMs_) >= kHardTimeoutMs) {
    state_ = State::kTimedOut;
    return Decision::kTimedOut;
  }
  if (offCount_ < UINT8_MAX) ++offCount_;
  return confirmCheck(nowMs);
}

Decision Guard::poll(std::uint32_t nowMs) {
  if (state_ != State::kConfirming) {
    return Decision::kNone;
  }
  if ((nowMs - firstOffAtMs_) >= kHardTimeoutMs) {
    state_ = State::kTimedOut;
    return Decision::kTimedOut;
  }
  return confirmCheck(nowMs);
}

Decision Guard::confirmCheck(std::uint32_t nowMs) {
  if (offCount_ >= kRequiredOffObservations &&
      (nowMs - firstOffAtMs_) >= kConfirmDurationMs) {
    state_ = State::kConfirmed;
    confirmedAtMs_ = nowMs;
    return Decision::kConfirmed;
  }
  return Decision::kPending;
}

}  // namespace alarmswitch
