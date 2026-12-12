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
  if (state_ != State::kProtecting && state_ != State::kConfirming) {
    return Decision::kNone;
  }
  if (haveSequence_ && !sequenceIsNewer(sequence, lastSequence_)) {
    return Decision::kNone;  // stale or duplicate observation
  }
  haveSequence_ = true;
  lastSequence_ = sequence;
  lastObservationAtMs_ = nowMs;
  lastObservationOn_ = on;

  if (on) {
    if (state_ == State::kConfirming) {
      state_ = State::kRejected;
      return Decision::kBounceRejected;
    }
    ++onCount_;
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

  ++offCount_;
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
