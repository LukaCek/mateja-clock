#include "RtcLinkCore.h"

namespace {

std::int64_t absoluteDifference(std::int64_t left, std::int64_t right) {
  const std::int64_t delta = left > right ? left - right : right - left;
  return delta < 0 ? -delta : delta;
}

}  // namespace

void RtcLinkCore::pushByte(std::uint8_t byte, std::int64_t nowMs) {
  handleParseStatus(parser_.push(byte), nowMs);
}

void RtcLinkCore::onTick(std::int64_t nowMs) {
  if (pendingSetRtc_ && nowMs - setRtcQueuedAtMs_ >= kSetRtcTimeoutMs) {
    lastResult_ = -2;
    failSync(nowMs);
  }
  if (syncState_ == SyncState::kVerifying &&
      nowMs - verifyStartedAtMs_ >= kSetRtcTimeoutMs) {
    lastResult_ = -2;
    failSync(nowMs);
  }

  const bool nowConnected = connected(nowMs);
  if (nowConnected && !wasConnected_) {
    wantStatusAtTick_ = true;  // Handshake (also fires on reconnect).
  }
  if (!nowConnected) {batteryStatus_ = {};diagnostic_.clear();}
  wasConnected_ = nowConnected;

  if (outLength_ != 0) {
    return;  // One frame in flight at a time.
  }
  if (firstTick_ || wantStatusAtTick_) {
    wantStatusAtTick_ = false;
    firstTick_ = false;
    emitStatus(nowMs);
  } else if (nowMs - lastStatusAtMs_ >= kStatusIntervalMs) {
    emitStatus(nowMs);
  } else if (nowMs - lastPingAtMs_ >= kPingIntervalMs) {
    emitPing(nowMs);
  } else if (nowConnected && compatible_ && nowMs - lastBatteryRequestAtMs_ >= kBatteryIntervalMs) {
    emitBatteryRequest(nowMs);
  }
}

void RtcLinkCore::sendPingNow(std::int64_t nowMs) {
  if (outLength_ == 0) {
    emitPing(nowMs);
  } else {
    wantStatusAtTick_ = false;
  }
}

void RtcLinkCore::requestStatusNow(std::int64_t) {
  wantStatusAtTick_ = true;
}

bool RtcLinkCore::setRtcTime(std::uint32_t epoch, std::int64_t nowMs) {
  if (epoch < kMinimumEpoch || epoch > kMaxRtcEpoch || outLength_ != 0 ||
      pendingSetRtc_ || syncState_ == SyncState::kVerifying ||
      !connected(nowMs) || !compatible_) {
    return false;
  }
  std::uint8_t buffer[rtclink::kMaxFrame];
  const std::uint8_t length =
      rtclink::encodeSetRtcTime(epoch, buffer, sizeof(buffer));
  if (length == 0 || !queueFrame(buffer, length)) {
    return false;
  }
  pendingSetRtc_ = true;
  setRtcQueuedAtMs_ = nowMs;
  queuedEpoch_ = epoch;
  syncState_ = SyncState::kPending;
  lastResult_ = -1;
  ++rtcWritesSent_;
  return true;
}

void RtcLinkCore::synchronize(std::int64_t trustedEpoch, std::int64_t nowMs) {
  if (trustedEpoch < kMinimumEpoch || trustedEpoch > kMaxRtcEpoch ||
      !connected(nowMs) || !compatible_ || pendingSetRtc_ ||
      syncState_ == SyncState::kVerifying) return;
  // A definite write/read-back mismatch is not a communication timeout.
  // Stop repeatedly writing an unresponsive chip. A fresh, independently
  // matching sample can recover; a maintenance sync can explicitly retry.
  if (syncState_ == SyncState::kBlocked) {
    if (rtcValid_ && nowMs >= rtcSampleAtMs_ && nowMs - rtcSampleAtMs_ < kRtcFreshnessMs &&
        absoluteDifference(rtcEpoch_ + (nowMs - rtcSampleAtMs_) / 1000, trustedEpoch) < kSyncThresholdSec) {
      syncState_ = SyncState::kVerified;
      retryDelayMs_ = kSyncRetryInitialMs;
      nextSyncAtMs_ = nowMs + kSyncIntervalMs;
    }
    return;
  }
  // A newly invalid RTC deserves immediate repair after a successful check.
  // Failed writes, however, must obey the retry deadline even if invalid.
  if (nowMs < nextSyncAtMs_ &&
      (syncState_ == SyncState::kRetry || rtcFresh(nowMs))) return;

  if (rtcFresh(nowMs) &&
      absoluteDifference(estimatedRtcEpoch(nowMs), trustedEpoch) < kSyncThresholdSec) {
    syncState_ = SyncState::kVerified;
    retryDelayMs_ = kSyncRetryInitialMs;
    nextSyncAtMs_ = nowMs + kSyncIntervalMs;
    return;
  }
  // An occupied UART frame is not a failed write; retry on the next loop.
  setRtcTime(static_cast<std::uint32_t>(trustedEpoch), nowMs);
}

bool RtcLinkCore::forceSync(std::int64_t trustedEpoch, std::int64_t nowMs) {
  if (trustedEpoch < kMinimumEpoch || trustedEpoch > kMaxRtcEpoch) return false;
  return setRtcTime(static_cast<std::uint32_t>(trustedEpoch), nowMs);
}

void RtcLinkCore::failSync(std::int64_t nowMs) {
  pendingSetRtc_ = false;
  syncState_ = SyncState::kRetry;
  ++syncFailures_;
  nextSyncAtMs_ = nowMs + retryDelayMs_;
  retryDelayMs_ = retryDelayMs_ >= kSyncRetryMaxMs / 2
      ? kSyncRetryMaxMs : retryDelayMs_ * 2;
}

void RtcLinkCore::blockSync() {
  pendingSetRtc_ = false;
  syncState_ = SyncState::kBlocked;
  rtcValid_ = false;
  rtcEpoch_ = 0;
  ++syncFailures_;
  nextSyncAtMs_ = 0;
}

void RtcLinkCore::observeRtc(bool valid, std::uint32_t epoch, std::int64_t nowMs) {
  rtcValid_ = valid && epoch >= kMinimumEpoch && epoch <= kMaxRtcEpoch;
  rtcEpoch_ = rtcValid_ ? epoch : 0;
  rtcSampleAtMs_ = nowMs;
  if (syncState_ == SyncState::kVerifying) verifySync(nowMs);
}

void RtcLinkCore::verifySync(std::int64_t nowMs) {
  const auto expected = queuedEpoch_ + (nowMs - setRtcQueuedAtMs_) / 1000;
  if (!rtcValid_ || absoluteDifference(rtcEpoch_, expected) > 3) {
    lastResult_ = -3;
    blockSync();
    return;
  }
  syncState_ = SyncState::kVerified;
  retryDelayMs_ = kSyncRetryInitialMs;
  nextSyncAtMs_ = nowMs + kSyncIntervalMs;
}

const char* RtcLinkCore::syncStateName(SyncState state) {
  switch (state) {
    case SyncState::kIdle: return "idle";
    case SyncState::kPending: return "pending";
    case SyncState::kVerifying: return "verifying";
    case SyncState::kVerified: return "verified";
    case SyncState::kRetry: return "retry";
    case SyncState::kBlocked: return "blocked";
  }
  return "unknown";
}

bool RtcLinkCore::connected(std::int64_t nowMs) const {
  return lastSeenAtMs_ != 0 && nowMs - lastSeenAtMs_ < kLinkTimeoutMs;
}

bool RtcLinkCore::rtcFresh(std::int64_t nowMs) const {
  return syncState_ != SyncState::kBlocked && compatible_ && rtcValid_ && nowMs >= rtcSampleAtMs_ &&
         nowMs - rtcSampleAtMs_ < kRtcFreshnessMs;
}

std::int64_t RtcLinkCore::estimatedRtcEpoch(std::int64_t nowMs) const {
  if (!rtcFresh(nowMs)) return 0;
  const std::int64_t sinceSample = nowMs - rtcSampleAtMs_;
  return rtcEpoch_ + (sinceSample > 0 ? sinceSample / 1000 : 0);
}

bool RtcLinkCore::batteryKnown(std::int64_t nowMs) const {
  return connected(nowMs) && compatible_ && batteryStatus_.valid &&
         nowMs >= lastBatteryAtMs_ && nowMs - lastBatteryAtMs_ < kBatteryTimeoutMs;
}

std::uint32_t RtcLinkCore::consumeSnoozePressed() {
  const std::uint32_t count = snoozePending_;
  snoozePending_ = 0;
  return count;
}

void RtcLinkCore::handleParseStatus(rtclink::ParseStatus status,
                                    std::int64_t nowMs) {
  switch (status) {
    case rtclink::ParseStatus::kFrame:
      ++framesValid_;
      // Diagnostic frames never count as a heartbeat or alter RTC/inputs.
      if(parser_.frame().type==rtclink::Type::kDiagSubscribe){if(!diagnostic_.receive(parser_.frame(),uint32_t(nowMs)))++framesRejected_;return;}
      if(parser_.frame().type==rtclink::Type::kDiagEvent){++framesRejected_;return;}
      lastSeenAtMs_ = nowMs;
      handleFrame(parser_.frame(), nowMs);
      break;
    case rtclink::ParseStatus::kCrcError:
      ++crcErrors_;
      ++framesRejected_;
      break;
    case rtclink::ParseStatus::kUnknownType:
      ++unknownTypes_;
      ++framesRejected_;
      break;
    case rtclink::ParseStatus::kVersionMismatch:
      ++versionMismatches_;
      ++framesRejected_;
      compatible_ = false;
      break;
    case rtclink::ParseStatus::kMaxFrameExceeded:
      ++tooLongFrames_;
      ++framesRejected_;
      break;
    case rtclink::ParseStatus::kIncomplete:
      break;
  }
}

void RtcLinkCore::handleFrame(const rtclink::Frame& frame, std::int64_t nowMs) {
  switch (frame.type) {
    case rtclink::Type::kRtcTime: {
      std::uint32_t epoch = 0;
      if (rtclink::decodeRtcTime(frame, epoch)) {
        observeRtc(true, epoch, nowMs);
        ++framesAccepted_;
      } else {
        ++framesRejected_;
      }
      break;
    }
    case rtclink::Type::kRtcInvalid:
      observeRtc(false, 0, nowMs);
      break;
    case rtclink::Type::kAlarmSwitchOn:
      switchOn_ = true;
      switchKnown_ = true;
      ++switchObservationSequence_;
      switchObservationAtMs_ = nowMs;
      lastSwitchObservationFromStatus_ = false;
      break;
    case rtclink::Type::kAlarmSwitchOff:
      switchOn_ = false;
      switchKnown_ = true;
      ++switchObservationSequence_;
      switchObservationAtMs_ = nowMs;
      lastSwitchObservationFromStatus_ = false;
      break;
    case rtclink::Type::kVolumeChanged: {
      std::uint8_t volume = 0;
      if (rtclink::decodeVolumeChanged(frame, volume)) {
        volume_ = volume;
        volumeKnown_ = true;
      } else {
        ++framesRejected_;
      }
      break;
    }
    case rtclink::Type::kSnoozePressed:
      ++snoozePending_;
      break;
    case rtclink::Type::kStatus: {
      rtclink::Status status;
      if (rtclink::decodeStatus(frame, status)) {
        compatible_ = status.protocolVersion == rtclink::kProtocolVersion;
        observeRtc(compatible_ && status.rtcValid, status.rtcEpoch, nowMs);
        switchOn_ = status.alarmSwitchOn;
        switchKnown_ = true;
        ++switchObservationSequence_;
        switchObservationAtMs_ = nowMs;
        lastSwitchObservationFromStatus_ = true;
        if (status.volume <= 100) {
          volume_ = status.volume;
          volumeKnown_ = true;
        }
        ++framesAccepted_;
      } else {
        ++framesRejected_;
      }
      break;
    }
    case rtclink::Type::kBatteryStatus: {
      rtclink::BatteryStatus battery;
      if (rtclink::decodeBatteryStatus(frame, battery)) {
        batteryStatus_ = battery;
        lastBatteryAtMs_ = nowMs;
        ++framesAccepted_;
      } else {
        ++framesRejected_;
      }
      break;
    }
    case rtclink::Type::kPong:
      break;
    case rtclink::Type::kSetRtcResult: {
      std::uint8_t result = 0;
      if (rtclink::decodeSetRtcResult(frame, result)) {
        ++setRtcResultsSeen_;
        if (pendingSetRtc_) {
          lastResult_ = result;
          pendingSetRtc_ = false;
          if (result == rtclink::kSetRtcOk) {
            syncState_ = SyncState::kVerifying;
            verifyStartedAtMs_ = nowMs;
            wantStatusAtTick_ = true;
          } else if (result == rtclink::kSetRtcVerifyMismatch) {
            blockSync();
          } else {
            failSync(nowMs);
          }
        }
      } else {
        ++framesRejected_;
      }
      break;
    }
    // The C3 should never send CYD-direction request frames.
    default:
      ++framesRejected_;
      break;
  }
}

void RtcLinkCore::emitStatus(std::int64_t nowMs) {
  std::uint8_t buffer[rtclink::kMaxFrame];
  const std::uint8_t length =
      rtclink::encodeRequestStatus(buffer, sizeof(buffer));
  if (length != 0 && queueFrame(buffer, length)) {
    lastStatusAtMs_ = nowMs;
    ++statusesSent_;
  }
}

void RtcLinkCore::emitPing(std::int64_t nowMs) {
  std::uint8_t buffer[rtclink::kMaxFrame];
  const std::uint8_t length = rtclink::encodePing(buffer, sizeof(buffer));
  if (length != 0 && queueFrame(buffer, length)) {
    lastPingAtMs_ = nowMs;
    ++pingsSent_;
  }
}

void RtcLinkCore::emitBatteryRequest(std::int64_t nowMs) {
  std::uint8_t buffer[rtclink::kMaxFrame];
  const std::uint8_t length = rtclink::encodeRequestBattery(buffer, sizeof(buffer));
  if (length && queueFrame(buffer, length)) lastBatteryRequestAtMs_ = nowMs;
}

bool RtcLinkCore::queueFrame(const std::uint8_t* data, std::uint8_t length) {
  if (length == 0 || outLength_ != 0 || length > sizeof(out_)) {
    return false;
  }
  for (std::uint8_t index = 0; index < length; ++index) {
    out_[index] = data[index];
  }
  outLength_ = length;
  return true;
}
