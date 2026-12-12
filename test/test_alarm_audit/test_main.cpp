#include <unity.h>

#include <cstring>

#include "AlarmAudit.h"

using alarmaudit::ConfirmState;
using alarmaudit::Origin;
using alarmaudit::Record;
using alarmaudit::SnoozeSource;
using alarmaudit::StopSource;

void setUp() {}
void tearDown() {}

static void test_default_record_is_empty() {
  Record record;
  TEST_ASSERT_EQUAL(static_cast<int>(Origin::None),
                    static_cast<int>(record.origin));
  TEST_ASSERT_EQUAL(static_cast<int>(StopSource::None),
                    static_cast<int>(record.stopSource));
  TEST_ASSERT_EQUAL(static_cast<int>(SnoozeSource::None),
                    static_cast<int>(record.snoozeSource));
  TEST_ASSERT_FALSE(record.rang);
}

static void test_serialize_rejects_small_buffer() {
  Record record;
  char buffer[8];
  TEST_ASSERT_FALSE(alarmaudit::serialize(record, buffer, sizeof(buffer)));
}

static void test_serialize_parse_roundtrip_preserves_sources() {
  Record record;
  record.origin = Origin::Scheduled;
  record.occurrenceKey = 202610010825LL;
  record.scheduledYear = 2026;
  record.scheduledMonth = 10;
  record.scheduledDay = 1;
  record.scheduledHour = 8;
  record.scheduledMinute = 25;
  record.eligibleEnabled = true;
  record.eligibleDay = true;
  record.eligibleTimeValid = true;
  record.eligibleGate = true;
  record.rang = true;
  record.ringingEntryAtMs = 12345;
  std::strcpy(record.workerState, "kDecoding");
  record.workerToken = 77;
  record.photoCancelRequested = true;
  record.photoCancelRequestedAtMs = 12346;
  record.photoCancelResultKnown = true;
  record.photoCancelResultQuiescent = true;
  record.photoCancelResultAtMs = 12900;
  std::strcpy(record.sdArbiterState, "owned");
  record.melodyRequested = true;
  record.melodyStarted = true;
  record.melodyStartedAtMs = 12900;
  record.wavRequested = true;
  record.wavConnected = true;
  record.wavConnectedAtMs = 12346;
  record.wavProved = true;
  record.wavProvedAtMs = 12360;
  std::strcpy(record.wavFailure, "none");
  std::strcpy(record.audioPath, "wav");
  record.firstAudibleMs = 12360 - record.ringingEntryAtMs;
  record.firstOff.valid = true;
  record.firstOff.sequence = 5;
  record.firstOff.atMs = 12347;
  record.firstOff.on = false;
  record.lastSwitch.valid = true;
  record.lastSwitch.sequence = 7;
  record.lastSwitch.atMs = 12450;
  record.lastSwitch.on = false;
  record.lastSwitch.fromStatus = true;
  record.offObservationCount = 3;
  record.onObservationCount = 4;
  record.confirmState = ConfirmState::ConfirmedSwitch;
  record.confirmedAtMs = 12470;
  record.stopSource = StopSource::ConfirmedPhysicalSwitch;
  record.snoozeSource = SnoozeSource::None;
  record.activeOccurrenceBefore = 202610010825LL;
  record.activeOccurrenceAfter = 0;
  record.handledOccurrenceBefore = 0;
  record.handledOccurrenceAfter = 202610010825LL;

  char buffer[alarmaudit::kMaxRecordBytes];
  TEST_ASSERT_TRUE(alarmaudit::serialize(record, buffer, sizeof(buffer)));

  Record parsed;
  TEST_ASSERT_TRUE(alarmaudit::parse(buffer, parsed));
  TEST_ASSERT_EQUAL(static_cast<int>(Origin::Scheduled),
                    static_cast<int>(parsed.origin));
  TEST_ASSERT_EQUAL_INT64(202610010825LL, parsed.occurrenceKey);
  TEST_ASSERT_EQUAL_INT(2026, parsed.scheduledYear);
  TEST_ASSERT_EQUAL_INT(8, parsed.scheduledHour);
  TEST_ASSERT_EQUAL_INT(25, parsed.scheduledMinute);
  TEST_ASSERT_TRUE(parsed.rang);
  TEST_ASSERT_TRUE(parsed.eligibleGate);
  TEST_ASSERT_EQUAL_UINT32(12345, parsed.ringingEntryAtMs);
  TEST_ASSERT_EQUAL_STRING("kDecoding", parsed.workerState);
  TEST_ASSERT_EQUAL_UINT32(77, parsed.workerToken);
  TEST_ASSERT_TRUE(parsed.photoCancelResultQuiescent);
  TEST_ASSERT_EQUAL_STRING("owned", parsed.sdArbiterState);
  TEST_ASSERT_TRUE(parsed.wavConnected);
  TEST_ASSERT_EQUAL_UINT32(12346, parsed.wavConnectedAtMs);
  TEST_ASSERT_TRUE(parsed.wavProved);
  TEST_ASSERT_EQUAL_UINT32(12360, parsed.wavProvedAtMs);
  TEST_ASSERT_EQUAL_STRING("wav", parsed.audioPath);
  TEST_ASSERT_EQUAL_UINT32(12360 - 12345, parsed.firstAudibleMs);
  TEST_ASSERT_TRUE(parsed.melodyStarted);
  TEST_ASSERT_EQUAL_UINT32(12900, parsed.melodyStartedAtMs);
  TEST_ASSERT_TRUE(parsed.firstOff.valid);
  TEST_ASSERT_EQUAL_UINT32(5, parsed.firstOff.sequence);
  TEST_ASSERT_FALSE(parsed.firstOff.on);
  TEST_ASSERT_TRUE(parsed.lastSwitch.fromStatus);
  TEST_ASSERT_EQUAL_UINT32(3, parsed.offObservationCount);
  TEST_ASSERT_EQUAL(static_cast<int>(ConfirmState::ConfirmedSwitch),
                    static_cast<int>(parsed.confirmState));
  TEST_ASSERT_EQUAL(static_cast<int>(StopSource::ConfirmedPhysicalSwitch),
                    static_cast<int>(parsed.stopSource));
  TEST_ASSERT_EQUAL_INT64(202610010825LL, parsed.handledOccurrenceAfter);
}

static void test_parse_rejects_garbage() {
  Record record;
  TEST_ASSERT_FALSE(alarmaudit::parse("not json", record));
  TEST_ASSERT_FALSE(alarmaudit::parse("", record));
  TEST_ASSERT_FALSE(alarmaudit::parse(nullptr, record));
}

static void test_parse_ignores_unknown_keys() {
  Record record;
  const char* json =
      "{\"version\":1,\"origin\":\"test\",\"future_field\":123,"
      "\"occurrence\":0,\"stop_source\":\"touch\"}";
  TEST_ASSERT_TRUE(alarmaudit::parse(json, record));
  TEST_ASSERT_EQUAL(static_cast<int>(Origin::Test),
                    static_cast<int>(record.origin));
  TEST_ASSERT_EQUAL(static_cast<int>(StopSource::Touch),
                    static_cast<int>(record.stopSource));
}

static void test_parse_v2_wav_start_keys_map_to_connected() {
  Record record;
  const char* json =
      "{\"version\":2,\"wav_req\":true,\"wav_start\":true,"
      "\"wav_start_ms\":100,\"wav_failure\":\"wav_timeout\"}";
  TEST_ASSERT_TRUE(alarmaudit::parse(json, record));
  TEST_ASSERT_TRUE(record.wavRequested);
  TEST_ASSERT_TRUE(record.wavConnected);
  TEST_ASSERT_EQUAL_UINT32(100, record.wavConnectedAtMs);
  TEST_ASSERT_EQUAL_STRING("wav_timeout", record.wavFailure);
}

static void test_fallback_path_roundtrip() {
  Record record;
  record.origin = Origin::Scheduled;
  record.wavRequested = true;
  record.wavConnected = true;
  record.wavConnectedAtMs = 100;
  std::strcpy(record.wavFailure, "wav_timeout");
  std::strcpy(record.audioPath, "fallback_after_wav_timeout");
  record.melodyStarted = true;
  record.melodyStartedAtMs = 10200;
  record.firstAudibleMs = 10200;
  record.ringingEntryAtMs = 100;

  char buffer[alarmaudit::kMaxRecordBytes];
  TEST_ASSERT_TRUE(alarmaudit::serialize(record, buffer, sizeof(buffer)));

  Record parsed;
  TEST_ASSERT_TRUE(alarmaudit::parse(buffer, parsed));
  TEST_ASSERT_EQUAL_STRING("fallback_after_wav_timeout", parsed.audioPath);
  TEST_ASSERT_EQUAL_STRING("wav_timeout", parsed.wavFailure);
  TEST_ASSERT_TRUE(parsed.wavConnected);
  TEST_ASSERT_TRUE(parsed.melodyStarted);
  TEST_ASSERT_EQUAL_UINT32(10200, parsed.firstAudibleMs);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_default_record_is_empty);
  RUN_TEST(test_serialize_rejects_small_buffer);
  RUN_TEST(test_serialize_parse_roundtrip_preserves_sources);
  RUN_TEST(test_parse_rejects_garbage);
  RUN_TEST(test_parse_ignores_unknown_keys);
  RUN_TEST(test_parse_v2_wav_start_keys_map_to_connected);
  RUN_TEST(test_fallback_path_roundtrip);
  return UNITY_END();
}
