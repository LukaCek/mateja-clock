#include <unity.h>

#include <cstdint>

#include "RtcLinkCore.h"
#include "RtclinkProtocol.h"
#include "TimeSource.h"

// ---------------------------------------------------------------------------
// TimeSource tests
// ---------------------------------------------------------------------------

namespace {

constexpr std::int64_t kFloor = 1735689600;

void testTimeSourceNtpWhenAboveFloor() {
  TEST_ASSERT_EQUAL(timesource::Source::kNtp,
                    timesource::select(kFloor + 100, kFloor, true, false, 0));
  TEST_ASSERT_EQUAL(timesource::Source::kNtp,
                    timesource::select(kFloor + 100, kFloor, true, true, kFloor));
}

void testTimeSourceRtcWhenSystemInvalid() {
  TEST_ASSERT_EQUAL(timesource::Source::kRtc,
                    timesource::select(0, kFloor, false, true, kFloor + 100));
}

void testTimeSourceInvalidWhenBothUnavailable() {
  TEST_ASSERT_EQUAL(timesource::Source::kInvalid,
                    timesource::select(0, kFloor, false, false, 0));
}

void testTimeSourceInvalidWhenRtcEpochBelowFloor() {
  TEST_ASSERT_EQUAL(timesource::Source::kInvalid,
                    timesource::select(0, kFloor, false, true, 42));
}

void testTimeSourceResolveEpoch() {
  TEST_ASSERT_EQUAL(kFloor + 100,
                    timesource::resolveEpoch(timesource::Source::kNtp,
                                             kFloor + 100, 999));
  TEST_ASSERT_EQUAL(999,
                    timesource::resolveEpoch(timesource::Source::kRtc,
                                             kFloor + 100, 999));
  TEST_ASSERT_EQUAL(0,
                    timesource::resolveEpoch(timesource::Source::kInvalid,
                                             kFloor + 100, 999));
}

// ---------------------------------------------------------------------------
// RtcLinkCore tests
// ---------------------------------------------------------------------------

// Helper: push a complete encoded frame byte-by-byte into the parser.
void pushEncodedFrame(RtcLinkCore& core, const std::uint8_t* data,
                      std::uint8_t length, std::int64_t nowMs) {
  for (std::uint8_t i = 0; i < length; ++i) {
    core.pushByte(data[i], nowMs);
  }
}

void pushRtcTime(RtcLinkCore& core, std::uint32_t epoch, std::int64_t nowMs) {
  std::uint8_t buffer[rtclink::kMaxFrame];
  const std::uint8_t len =
      rtclink::encodeRtcTime(epoch, buffer, sizeof(buffer));
  pushEncodedFrame(core, buffer, len, nowMs);
}

void pushAlarmSwitch(RtcLinkCore& core, bool on, std::int64_t nowMs) {
  std::uint8_t buffer[rtclink::kMaxFrame];
  const std::uint8_t len =
      rtclink::encodeAlarmSwitch(on, buffer, sizeof(buffer));
  pushEncodedFrame(core, buffer, len, nowMs);
}

void pushVolumeChanged(RtcLinkCore& core, std::uint8_t volume,
                       std::int64_t nowMs) {
  std::uint8_t buffer[rtclink::kMaxFrame];
  const std::uint8_t len =
      rtclink::encodeVolumeChanged(volume, buffer, sizeof(buffer));
  pushEncodedFrame(core, buffer, len, nowMs);
}

void pushSnoozePressed(RtcLinkCore& core, std::int64_t nowMs) {
  std::uint8_t buffer[rtclink::kMaxFrame];
  const std::uint8_t len =
      rtclink::encodeSnoozePressed(buffer, sizeof(buffer));
  pushEncodedFrame(core, buffer, len, nowMs);
}

void pushStatus(RtcLinkCore& core, const rtclink::Status& status,
                std::int64_t nowMs) {
  std::uint8_t buffer[rtclink::kMaxFrame];
  const std::uint8_t len =
      rtclink::encodeStatus(status, buffer, sizeof(buffer));
  pushEncodedFrame(core, buffer, len, nowMs);
}

void pushSetRtcResult(RtcLinkCore& core, std::uint8_t result,
                      std::int64_t nowMs) {
  std::uint8_t buffer[rtclink::kMaxFrame];
  const std::uint8_t len =
      rtclink::encodeSetRtcResult(result, buffer, sizeof(buffer));
  pushEncodedFrame(core, buffer, len, nowMs);
}

void testRtcTimeUpdatesState() {
  RtcLinkCore core;
  constexpr std::int64_t kNowMs = 5000;
  pushRtcTime(core, 1789482605, kNowMs);
  TEST_ASSERT_TRUE(core.rtcValid());
  TEST_ASSERT_EQUAL_UINT32(1789482605, core.rtcEpoch());
  TEST_ASSERT_EQUAL_UINT32(1, core.framesAccepted());
  TEST_ASSERT_EQUAL_UINT32(1, core.framesValid());
}

void testRtcAdvancesBetweenSamplesAndInvalidStatusClearsIt() {
  RtcLinkCore core;
  constexpr std::int64_t epoch = 1789482605;
  TEST_ASSERT_EQUAL_INT64(0, core.estimatedRtcEpoch(5000));
  pushRtcTime(core, epoch, 5000);
  pushAlarmSwitch(core, true, 7200);
  TEST_ASSERT_EQUAL_INT64(epoch + 2, core.estimatedRtcEpoch(7999));
  TEST_ASSERT_EQUAL_INT64(epoch + 3, core.estimatedRtcEpoch(8000));
  rtclink::Status status{};
  status.protocolVersion = rtclink::kProtocolVersion;
  status.rtcValid = true;
  status.rtcEpoch = epoch + 4;
  pushStatus(core, status, 9200);
  TEST_ASSERT_EQUAL_INT64(epoch + 5, core.estimatedRtcEpoch(10200));
  status.rtcValid = false;
  pushStatus(core, status, 11200);
  TEST_ASSERT_EQUAL_INT64(0, core.estimatedRtcEpoch(12000));
}

void testSwitchUpdatesState() {
  RtcLinkCore core;
  constexpr std::int64_t kNowMs = 5000;
  pushAlarmSwitch(core, true, kNowMs);
  TEST_ASSERT_TRUE(core.alarmSwitchKnown());
  TEST_ASSERT_TRUE(core.alarmSwitchOn());

  pushAlarmSwitch(core, false, kNowMs + 100);
  TEST_ASSERT_TRUE(core.alarmSwitchKnown());
  TEST_ASSERT_FALSE(core.alarmSwitchOn());
}

void testSwitchObservationSequenceAdvances() {
  RtcLinkCore core;
  TEST_ASSERT_EQUAL_UINT32(0, core.switchObservationSequence());
  pushAlarmSwitch(core, true, 1000);
  TEST_ASSERT_EQUAL_UINT32(1, core.switchObservationSequence());
  TEST_ASSERT_EQUAL_INT64(1000, core.switchObservationAtMs());
  TEST_ASSERT_FALSE(core.lastSwitchObservationFromStatus());
  // Same value again: the sequence still advances so callers never treat a
  // cached value as a fresh observation.
  pushAlarmSwitch(core, true, 1100);
  TEST_ASSERT_EQUAL_UINT32(2, core.switchObservationSequence());
  TEST_ASSERT_EQUAL_INT64(1100, core.switchObservationAtMs());
  // A STATUS frame is also a switch observation, marked as status-sourced.
  rtclink::Status status;
  status.protocolVersion = rtclink::kProtocolVersion;
  status.alarmSwitchOn = true;
  status.volume = 50;
  pushStatus(core, status, 1200);
  TEST_ASSERT_EQUAL_UINT32(3, core.switchObservationSequence());
  TEST_ASSERT_EQUAL_INT64(1200, core.switchObservationAtMs());
  TEST_ASSERT_TRUE(core.lastSwitchObservationFromStatus());
}

void testVolumeUpdatesState() {
  RtcLinkCore core;
  pushVolumeChanged(core, 42, 1000);
  TEST_ASSERT_TRUE(core.volumeKnown());
  TEST_ASSERT_EQUAL_UINT8(42, core.volumePercent());
}

void testSnoozeConsumedOnce() {
  RtcLinkCore core;
  pushSnoozePressed(core, 1000);
  pushSnoozePressed(core, 1001);
  TEST_ASSERT_EQUAL_UINT32(2, core.consumeSnoozePressed());
  TEST_ASSERT_EQUAL_UINT32(0, core.consumeSnoozePressed());
}

void testStatusFrameSetsAllState() {
  RtcLinkCore core;
  rtclink::Status status;
  status.protocolVersion = rtclink::kProtocolVersion;
  status.rtcValid = true;
  status.rtcEpoch = 1789482605;
  status.alarmSwitchOn = true;
  status.volume = 77;
  status.uptimeSeconds = 12345;
  pushStatus(core, status, 1000);
  TEST_ASSERT_TRUE(core.rtcValid());
  TEST_ASSERT_EQUAL_UINT32(1789482605, core.rtcEpoch());
  TEST_ASSERT_TRUE(core.alarmSwitchOn());
  TEST_ASSERT_EQUAL_UINT8(77, core.volumePercent());
  TEST_ASSERT_TRUE(core.protocolCompatible());
  TEST_ASSERT_EQUAL_UINT32(1, core.framesAccepted());
}

void testStatusLowProtocolVersionSetsIncompatible() {
  RtcLinkCore core;
  rtclink::Status status;
  status.protocolVersion = 0;  // mismatch
  status.rtcValid = false;
  status.rtcEpoch = 0;
  status.alarmSwitchOn = false;
  status.volume = 0;
  status.uptimeSeconds = 0;
  pushStatus(core, status, 1000);
  TEST_ASSERT_FALSE(core.protocolCompatible());
}

void testCrcErrorCountsAsRejected() {
  RtcLinkCore core;
  constexpr std::int64_t kNowMs = 5000;
  // Build a valid frame then corrupt one CRC byte.
  std::uint8_t buffer[rtclink::kMaxFrame];
  const std::uint8_t len =
      rtclink::encodePing(buffer, sizeof(buffer));
  buffer[len - 1] ^= 0xFF;  // corrupt CRC high byte.
  pushEncodedFrame(core, buffer, len, kNowMs);
  TEST_ASSERT_EQUAL_UINT32(1, core.crcErrors());
  TEST_ASSERT_EQUAL_UINT32(1, core.framesRejected());
}

void testVersionMismatchCounts() {
  RtcLinkCore core;
  constexpr std::int64_t kNowMs = 5000;
  // Send a single byte with wrong version (not kProtocolVersion).
  core.pushByte(rtclink::kSof, kNowMs);
  core.pushByte(rtclink::kProtocolVersion + 1, kNowMs);
  TEST_ASSERT_EQUAL_UINT32(1, core.versionMismatches());
  TEST_ASSERT_EQUAL_UINT32(1, core.framesRejected());
  TEST_ASSERT_FALSE(core.protocolCompatible());
}

void testConnectionTimeout() {
  RtcLinkCore core;
  pushRtcTime(core, 1789482605, 1000);
  TEST_ASSERT_TRUE(core.connected(1000));
  TEST_ASSERT_TRUE(core.connected(1000 + RtcLinkCore::kLinkTimeoutMs - 1));
  TEST_ASSERT_FALSE(core.connected(1000 + RtcLinkCore::kLinkTimeoutMs));
}

void testFirstTickEmitsStatus() {
  RtcLinkCore core;
  constexpr std::int64_t kNowMs = 100;
  core.onTick(kNowMs);
  TEST_ASSERT_TRUE(core.hasOutFrame());
  // The emitted frame should be a REQUEST_STATUS.
  TEST_ASSERT_EQUAL_HEX8(static_cast<std::uint8_t>(rtclink::Type::kRequestStatus),
                          core.outData()[2]);
  core.clearOutFrame();
  TEST_ASSERT_FALSE(core.hasOutFrame());
}

void testPeriodicPing() {
  RtcLinkCore core;
  constexpr std::int64_t kNowMs = 100;
  // First tick emits status.
  core.onTick(kNowMs);
  core.clearOutFrame();
  // After the first tick, at least 3s of silence should emit a PING.
  core.onTick(kNowMs + RtcLinkCore::kPingIntervalMs);
  TEST_ASSERT_TRUE(core.hasOutFrame());
  TEST_ASSERT_EQUAL_HEX8(static_cast<std::uint8_t>(rtclink::Type::kPing),
                          core.outData()[2]);
  core.clearOutFrame();
}

void testForceSyncQueuesSetRtcTime() {
  RtcLinkCore core;
  constexpr std::int64_t kNowMs = 100;
  core.onTick(kNowMs);       // status emitted; clear
  core.clearOutFrame();       // drain the initial status
  pushRtcTime(core, 1789482605, kNowMs);
  TEST_ASSERT_TRUE(core.forceSync(1789482605, kNowMs));
  TEST_ASSERT_TRUE(core.hasOutFrame());
  TEST_ASSERT_EQUAL_HEX8(
      static_cast<std::uint8_t>(rtclink::Type::kSetRtcTime),
      core.outData()[2]);
  TEST_ASSERT_EQUAL_UINT32(1, core.rtcWritesSent());
}

void testSynchronizeFirstEvaluation() {
  RtcLinkCore core;
  // Cannot sync before the link has ever been seen (coverage overlaps with
  // testSynchronizeSkipsWhenNotConnected).
  pushRtcTime(core, kFloor, 1000);  // valid but stale DS1302 value
  core.synchronize(kFloor + 100, 2000);  // drift 100s >= 30s threshold
  TEST_ASSERT_TRUE(core.hasOutFrame());
  // Should be SET_RTC_TIME with epoch = kFloor + 100.
  TEST_ASSERT_EQUAL_HEX8(
      static_cast<std::uint8_t>(rtclink::Type::kSetRtcTime),
      core.outData()[2]);
}

void testSynchronizeSkipsWhenDriftBelowThreshold() {
  RtcLinkCore core;
  pushRtcTime(core, kFloor + 200, 1000);  // DS1302 is valid, within threshold
  pushAlarmSwitch(core, true, 31000);   // Link is fresh, RTC sample is older.
  core.synchronize(kFloor + 230, 31000);   // 30 seconds elapsed; no actual drift.
  TEST_ASSERT_FALSE(core.hasOutFrame());   // no write
}

void testSynchronizeSkipsWhenNotConnected() {
  RtcLinkCore core;
  core.synchronize(kFloor + 100, 1000);
  TEST_ASSERT_FALSE(core.hasOutFrame());
}

void testSetRtcResultClearsPending() {
  RtcLinkCore core;
  pushRtcTime(core, 1789482605, 1000);
  TEST_ASSERT_TRUE(core.forceSync(1789482605, 1000));
  // Force an out frame; onTick won't send another while out_ is occupied.
  TEST_ASSERT_TRUE(core.hasOutFrame());
  // Simulate C3 response.
  pushSetRtcResult(core, 0, 1000);
  TEST_ASSERT_EQUAL_UINT32(1, core.setRtcResultsSeen());
}

void testBatteryRequestAndFreshInvalidState() {
  RtcLinkCore core;
  std::uint8_t buf[rtclink::kMaxFrame];
  core.onTick(1000);  // first legacy status
  core.clearOutFrame();
  auto n=rtclink::encodePong(buf,sizeof(buf));
  pushEncodedFrame(core,buf,n,1001);
  core.onTick(1001);  // handshake status
  core.clearOutFrame();
  core.onTick(5000);  // heartbeat gets priority
  core.clearOutFrame();
  core.onTick(5001);  // battery now due
  TEST_ASSERT_TRUE(core.hasOutFrame());
  TEST_ASSERT_EQUAL_UINT8(0x04,core.outData()[2]);
  core.clearOutFrame();
  rtclink::BatteryStatus status; status.valid=true; status.cellMv=4152;
  n=rtclink::encodeBatteryStatus(status,buf,sizeof(buf));
  pushEncodedFrame(core,buf,n,5002);
  TEST_ASSERT_TRUE(core.batteryKnown(5003));
  TEST_ASSERT_EQUAL_UINT16(4152,core.batteryMv());
  status.valid=false;
  n=rtclink::encodeBatteryStatus(status,buf,sizeof(buf));
  pushEncodedFrame(core,buf,n,6000);
  TEST_ASSERT_FALSE(core.batteryKnown(6001));
}
void testBatteryStaleEvenWithHealthyHeartbeat() {
  RtcLinkCore core;
  std::uint8_t buf[rtclink::kMaxFrame];
  rtclink::BatteryStatus status; status.valid=true; status.cellMv=3700;
  auto n=rtclink::encodeBatteryStatus(status,buf,sizeof(buf));
  pushEncodedFrame(core,buf,n,1000);
  n=rtclink::encodePong(buf,sizeof(buf));
  pushEncodedFrame(core,buf,n,15999);
  TEST_ASSERT_TRUE(core.batteryKnown(15999));
  TEST_ASSERT_TRUE(core.connected(16000));
  TEST_ASSERT_FALSE(core.batteryKnown(16000));
}
void testPlausibleSystemEpochRequiresSntpEvidence() {
  TEST_ASSERT_EQUAL(timesource::Source::kInvalid,
                    timesource::select(kFloor + 100, kFloor, false, false, 0));
  TEST_ASSERT_EQUAL(timesource::Source::kRtc,
                    timesource::select(kFloor + 100, kFloor, false, true, kFloor + 200));
  TEST_ASSERT_EQUAL(timesource::Source::kInvalid,
                    timesource::select(timesource::kMaxEpoch + 1, kFloor, true, false, 0));
}

void testRtcFreshnessExpiresEvenWithHeartbeat() {
  RtcLinkCore core;
  pushRtcTime(core, kFloor, 1000);
  pushAlarmSwitch(core, true, 90000);
  TEST_ASSERT_TRUE(core.connected(91000));
  TEST_ASSERT_EQUAL_INT64(kFloor + 89, core.estimatedRtcEpoch(90999));
  TEST_ASSERT_EQUAL_INT64(0, core.estimatedRtcEpoch(91000));
  pushRtcTime(core, kFloor + 90, 91001);
  TEST_ASSERT_TRUE(core.rtcFresh(91001));
}

void testBusyQueueDoesNotDelayRepair() {
  RtcLinkCore core;
  pushRtcTime(core, kFloor, 1000);
  core.onTick(1000);
  core.synchronize(kFloor+100, 1000);
  TEST_ASSERT_EQUAL_UINT32(0, core.rtcWritesSent());
  core.clearOutFrame();
  core.synchronize(kFloor+100, 1001);
  TEST_ASSERT_EQUAL_UINT32(1, core.rtcWritesSent());
}

void testMismatchBlocksAutomaticWritesAndManualVerifiesReadback() {
  RtcLinkCore core;
  pushRtcTime(core, kFloor, 1000);
  core.synchronize(kFloor + 100, 1000);
  core.clearOutFrame();
  pushSetRtcResult(core, rtclink::kSetRtcVerifyMismatch, 1010);
  TEST_ASSERT_EQUAL(RtcLinkCore::SyncState::kBlocked, core.syncState());
  TEST_ASSERT_FALSE(core.rtcFresh(1010));
  TEST_ASSERT_EQUAL_INT(rtclink::kSetRtcVerifyMismatch, core.lastSetRtcResult());
  TEST_ASSERT_EQUAL_UINT32(1, core.syncFailures());
  pushAlarmSwitch(core, true, 16000);
  core.synchronize(kFloor + 115, 16009);
  TEST_ASSERT_FALSE(core.hasOutFrame());
  core.synchronize(kFloor + 115, 16010);
  TEST_ASSERT_FALSE(core.hasOutFrame());
  TEST_ASSERT_TRUE(core.forceSync(kFloor+115,16010));
  TEST_ASSERT_TRUE(core.hasOutFrame());
  core.clearOutFrame();
  pushSetRtcResult(core, rtclink::kSetRtcOk, 16030);
  TEST_ASSERT_EQUAL(RtcLinkCore::SyncState::kVerifying, core.syncState());
  core.onTick(16031);
  TEST_ASSERT_EQUAL_HEX8(static_cast<std::uint8_t>(rtclink::Type::kRequestStatus),
                         core.outData()[2]);
  core.clearOutFrame();
  rtclink::Status status{};
  status.protocolVersion = rtclink::kProtocolVersion;
  status.rtcValid = true;
  status.rtcEpoch = kFloor + 115;
  pushStatus(core, status, 16040);
  TEST_ASSERT_EQUAL(RtcLinkCore::SyncState::kVerified, core.syncState());
  core.synchronize(kFloor+116, 17000);
  TEST_ASSERT_FALSE(core.hasOutFrame());
}

void testVerificationTimeoutAndInvalidReadback() {
  RtcLinkCore core;
  pushRtcTime(core, kFloor, 1000);
  core.synchronize(kFloor+100, 1000);
  core.clearOutFrame();
  core.onTick(6000);
  TEST_ASSERT_EQUAL(RtcLinkCore::SyncState::kRetry, core.syncState());
  TEST_ASSERT_EQUAL_INT(-2, core.lastSetRtcResult());
  core.clearOutFrame();
  pushAlarmSwitch(core, true, 21000);
  core.synchronize(kFloor+120, 21000);
  TEST_ASSERT_TRUE(core.hasOutFrame());
  core.clearOutFrame();
  pushSetRtcResult(core, rtclink::kSetRtcOk, 21020);
  rtclink::Status status{};
  status.protocolVersion = rtclink::kProtocolVersion;
  status.rtcValid = false;
  pushStatus(core, status, 21030);
  TEST_ASSERT_EQUAL(RtcLinkCore::SyncState::kBlocked, core.syncState());
  TEST_ASSERT_FALSE(core.rtcFresh(21030));
  TEST_ASSERT_EQUAL_INT(-3, core.lastSetRtcResult());
}
void testBackoffSaturatesAndManualNeedsLink() {
  RtcLinkCore core;
  TEST_ASSERT_FALSE(core.forceSync(kFloor, 1000));
  std::int64_t now = 1000;
  std::int64_t expectedDelay = RtcLinkCore::kSyncRetryInitialMs;
  for (int i = 0; i < 9; ++i) {
    pushRtcTime(core, kFloor, now);
    core.synchronize(kFloor+1000, now);
    TEST_ASSERT_TRUE(core.hasOutFrame());
    core.clearOutFrame();
    pushSetRtcResult(core, rtclink::kSetRtcWriteFailed, now+1);
    TEST_ASSERT_EQUAL_INT64(now+1+expectedDelay, core.nextSyncAtMs());
    now = core.nextSyncAtMs();
    expectedDelay *= 2;
    if (expectedDelay > RtcLinkCore::kSyncRetryMaxMs)
      expectedDelay = RtcLinkCore::kSyncRetryMaxMs;
  }
  rtclink::Status incompatible{};
  incompatible.protocolVersion = 0;
  pushStatus(core, incompatible, now);
  TEST_ASSERT_FALSE(core.forceSync(kFloor, now));
  TEST_ASSERT_EQUAL_INT64(0, core.estimatedRtcEpoch(now));
}

void testSuccessfulAckWithoutReadbackIsNotSuccess() {
  RtcLinkCore core;
  pushRtcTime(core, kFloor, 1000);
  core.synchronize(kFloor+100, 1000);
  core.clearOutFrame();
  pushSetRtcResult(core, rtclink::kSetRtcOk, 1020);
  TEST_ASSERT_EQUAL(RtcLinkCore::SyncState::kVerifying, core.syncState());
  core.onTick(6020);
  TEST_ASSERT_EQUAL(RtcLinkCore::SyncState::kRetry, core.syncState());
  TEST_ASSERT_EQUAL_INT(-2, core.lastSetRtcResult());
}
}  // namespace

void setUp() {}
void tearDown() {}

int main() {
  UNITY_BEGIN();
  RUN_TEST(testBackoffSaturatesAndManualNeedsLink);
  RUN_TEST(testSuccessfulAckWithoutReadbackIsNotSuccess);
  RUN_TEST(testPlausibleSystemEpochRequiresSntpEvidence);
  RUN_TEST(testRtcFreshnessExpiresEvenWithHeartbeat);
  RUN_TEST(testBusyQueueDoesNotDelayRepair);
  RUN_TEST(testMismatchBlocksAutomaticWritesAndManualVerifiesReadback);
  RUN_TEST(testVerificationTimeoutAndInvalidReadback);
  RUN_TEST(testBatteryRequestAndFreshInvalidState);
  RUN_TEST(testBatteryStaleEvenWithHealthyHeartbeat);
  // TimeSource
  RUN_TEST(testTimeSourceNtpWhenAboveFloor);
  RUN_TEST(testTimeSourceRtcWhenSystemInvalid);
  RUN_TEST(testTimeSourceInvalidWhenBothUnavailable);
  RUN_TEST(testTimeSourceInvalidWhenRtcEpochBelowFloor);
  RUN_TEST(testTimeSourceResolveEpoch);
  // RtcLinkCore
  RUN_TEST(testRtcTimeUpdatesState);
  RUN_TEST(testRtcAdvancesBetweenSamplesAndInvalidStatusClearsIt);
  RUN_TEST(testSwitchUpdatesState);
  RUN_TEST(testSwitchObservationSequenceAdvances);
  RUN_TEST(testVolumeUpdatesState);
  RUN_TEST(testSnoozeConsumedOnce);
  RUN_TEST(testStatusFrameSetsAllState);
  RUN_TEST(testStatusLowProtocolVersionSetsIncompatible);
  RUN_TEST(testCrcErrorCountsAsRejected);
  RUN_TEST(testVersionMismatchCounts);
  RUN_TEST(testConnectionTimeout);
  RUN_TEST(testFirstTickEmitsStatus);
  RUN_TEST(testPeriodicPing);
  RUN_TEST(testForceSyncQueuesSetRtcTime);
  RUN_TEST(testSynchronizeFirstEvaluation);
  RUN_TEST(testSynchronizeSkipsWhenDriftBelowThreshold);
  RUN_TEST(testSynchronizeSkipsWhenNotConnected);
  RUN_TEST(testSetRtcResultClearsPending);
  return UNITY_END();
}
