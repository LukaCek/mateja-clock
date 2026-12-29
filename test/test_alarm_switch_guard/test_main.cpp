#include <unity.h>

#include "AlarmSwitchGuard.h"

using alarmswitch::Decision;
using alarmswitch::Guard;
using alarmswitch::State;

void setUp() {}
void tearDown() {}

static void test_on_within_window_is_ignored() {
  Guard guard;
  guard.beginRinging(1000);
  TEST_ASSERT_TRUE(guard.ringing());
  TEST_ASSERT_EQUAL(Decision::kNone, guard.observe(1, true, 1050));
  TEST_ASSERT_EQUAL_UINT8(1, guard.onObservationCount());
  TEST_ASSERT_EQUAL(State::kProtecting, guard.state());
}

static void test_off_within_window_starts_confirmation() {
  Guard guard;
  guard.beginRinging(1000);
  TEST_ASSERT_EQUAL(Decision::kPending, guard.observe(1, false, 1100));
  TEST_ASSERT_EQUAL(State::kConfirming, guard.state());
  TEST_ASSERT_EQUAL_UINT8(1, guard.offObservationCount());
  TEST_ASSERT_EQUAL_UINT32(1100, guard.firstOffAtMs());
  TEST_ASSERT_EQUAL_UINT32(1, guard.firstOffSequence());
}

static void test_three_distinct_off_observations_confirm() {
  Guard guard;
  guard.beginRinging(1000);
  TEST_ASSERT_EQUAL(Decision::kNone, guard.observe(1, true, 1050));
  TEST_ASSERT_EQUAL(Decision::kPending, guard.observe(2, false, 1100));
  TEST_ASSERT_EQUAL(Decision::kPending, guard.observe(3, false, 1250));
  // Third distinct OFF observation but still inside the confirmation duration.
  TEST_ASSERT_EQUAL(Decision::kPending, guard.observe(4, false, 1400));
  TEST_ASSERT_EQUAL_UINT8(3, guard.offObservationCount());
  // Confirmation duration elapsed: the next poll confirms the physical switch.
  TEST_ASSERT_EQUAL(Decision::kConfirmed, guard.poll(1500));
  TEST_ASSERT_EQUAL(State::kConfirmed, guard.state());
  TEST_ASSERT_EQUAL_UINT32(1500, guard.confirmedAtMs());
}

static void test_stale_sequence_does_not_count() {
  Guard guard;
  guard.beginRinging(1000);
  TEST_ASSERT_EQUAL(Decision::kPending, guard.observe(5, false, 1100));
  // Same sequence (cached value) must be ignored entirely.
  TEST_ASSERT_EQUAL(Decision::kNone, guard.observe(5, false, 1150));
  TEST_ASSERT_EQUAL(Decision::kNone, guard.observe(5, false, 1200));
  TEST_ASSERT_EQUAL_UINT8(1, guard.offObservationCount());
  // An older sequence is also ignored.
  TEST_ASSERT_EQUAL(Decision::kNone, guard.observe(4, false, 1250));
  TEST_ASSERT_EQUAL_UINT8(1, guard.offObservationCount());
}

static void test_bounce_rejects_pending_off() {
  Guard guard;
  guard.beginRinging(1000);
  TEST_ASSERT_EQUAL(Decision::kPending, guard.observe(1, false, 1100));
  TEST_ASSERT_EQUAL(Decision::kBounceRejected, guard.observe(2, true, 1200));
  TEST_ASSERT_EQUAL(State::kRejected, guard.state());
  // A new distinct OFF after the returned ON is a fresh edge. It has
  // to satisfy its own full protection window confirmation, not reuse counts.
  TEST_ASSERT_EQUAL(Decision::kNone, guard.observe(2, false, 1250));
  TEST_ASSERT_EQUAL(Decision::kPending, guard.observe(3, false, 1300));
  TEST_ASSERT_EQUAL_UINT8(1, guard.offObservationCount());
  TEST_ASSERT_EQUAL(Decision::kPending, guard.poll(1400));
  TEST_ASSERT_EQUAL(Decision::kPending, guard.observe(4, false, 1450));
  TEST_ASSERT_EQUAL(Decision::kConfirmed, guard.observe(5, false, 1650));
}

static void test_confirmation_timeout_keeps_ringing() {
  Guard guard;
  guard.beginRinging(1000);
  TEST_ASSERT_EQUAL(Decision::kPending, guard.observe(1, false, 1100));
  // Only one OFF observation: the confirmation duration may elapse but the
  // minimum observation count is not met, so it stays pending.
  TEST_ASSERT_EQUAL(Decision::kPending, guard.poll(1500));
  // The hard timeout finally gives up and keeps the alarm ringing.
  TEST_ASSERT_EQUAL(Decision::kTimedOut, guard.poll(2200));
  TEST_ASSERT_EQUAL(State::kTimedOut, guard.state());
  // Stable OFF observations after timeout do not represent a new user edge.
  TEST_ASSERT_EQUAL(Decision::kNone, guard.observe(2, false, 2500));
  TEST_ASSERT_EQUAL(Decision::kNone, guard.observe(3, true, 3000));
  TEST_ASSERT_EQUAL(Decision::kNone, guard.observe(3, false, 3100));
  TEST_ASSERT_EQUAL(Decision::kImmediate, guard.observe(4, false, 3200));
}

static void test_off_after_protection_window_is_immediate() {
  Guard guard;
  guard.beginRinging(1000);
  // No OFF inside the two-second window; the first OFF arrives well after it.
  TEST_ASSERT_EQUAL(Decision::kImmediate, guard.observe(1, false, 3100));
}

static void test_status_request_rate_limited() {
  Guard guard;
  guard.beginRinging(1000);
  TEST_ASSERT_FALSE(guard.statusRequestDue(1000));  // not confirming yet
  guard.observe(1, false, 1100);
  TEST_ASSERT_TRUE(guard.statusRequestDue(1100));  // first request due
  guard.noteStatusRequest(1100);
  TEST_ASSERT_FALSE(guard.statusRequestDue(1150));
  TEST_ASSERT_TRUE(guard.statusRequestDue(1300));
}

static void test_begin_ringing_resets_previous_episode() {
  Guard guard;
  guard.beginRinging(1000);
  guard.observe(1, false, 1100);
  guard.observe(2, false, 1200);
  guard.end();
  TEST_ASSERT_EQUAL(State::kIdle, guard.state());
  guard.beginRinging(9000);
  TEST_ASSERT_EQUAL(State::kProtecting, guard.state());
  TEST_ASSERT_EQUAL_UINT8(0, guard.offObservationCount());
  TEST_ASSERT_EQUAL_UINT32(0, guard.firstOffAtMs());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_on_within_window_is_ignored);
  RUN_TEST(test_off_within_window_starts_confirmation);
  RUN_TEST(test_three_distinct_off_observations_confirm);
  RUN_TEST(test_stale_sequence_does_not_count);
  RUN_TEST(test_bounce_rejects_pending_off);
  RUN_TEST(test_confirmation_timeout_keeps_ringing);
  RUN_TEST(test_off_after_protection_window_is_immediate);
  RUN_TEST(test_status_request_rate_limited);
  RUN_TEST(test_begin_ringing_resets_previous_episode);
  return UNITY_END();
}
