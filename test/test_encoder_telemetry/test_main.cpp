#include <unity.h>

#include "EncoderTelemetry.h"

void test_cancel_before_open_has_no_measurements() {
  encodertelemetry::Snapshot value;
  TEST_ASSERT_FALSE(encodertelemetry::completedOutputValid(value, 0));
  TEST_ASSERT_FALSE(value.positionAvailable);
  TEST_ASSERT_FALSE(value.sizeAvailable);
  TEST_ASSERT_FALSE(value.reopenedSizeAvailable);
}

void test_cancel_after_open_before_write_has_no_measurements() {
  encodertelemetry::Snapshot value;
  TEST_ASSERT_FALSE(encodertelemetry::completedOutputValid(value, 1));
}

void test_partial_write_never_passes() {
  encodertelemetry::Snapshot value;
  value.writesRequested = 100;
  value.writesReturned = 40;
  value.writeFailure = true;
  TEST_ASSERT_FALSE(encodertelemetry::completedOutputValid(value, 100));
}

void test_complete_agreeing_output_passes() {
  encodertelemetry::Snapshot value;
  value.writesRequested = value.writesReturned = value.position = value.size =
      value.reopenedSize = 46601;
  value.positionAvailable = value.sizeAvailable = value.reopenedSizeAvailable = true;
  TEST_ASSERT_TRUE(encodertelemetry::completedOutputValid(value, 46601));
}

void test_close_error_or_invalid_cursor_never_passes() {
  encodertelemetry::Snapshot value;
  value.writesReturned = value.position = value.size = value.reopenedSize = 10;
  value.positionAvailable = value.sizeAvailable = value.reopenedSizeAvailable = true;
  value.positionInvalid = true;
  TEST_ASSERT_FALSE(encodertelemetry::completedOutputValid(value, 10));
}

void test_fresh_snapshot_prevents_stale_measurements() {
  encodertelemetry::Snapshot previous;
  previous.position = previous.size = previous.reopenedSize = 77;
  previous.positionAvailable = previous.sizeAvailable = previous.reopenedSizeAvailable = true;
  encodertelemetry::Snapshot next;
  TEST_ASSERT_FALSE(next.positionAvailable);
  TEST_ASSERT_FALSE(encodertelemetry::completedOutputValid(next, 77));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_cancel_before_open_has_no_measurements);
  RUN_TEST(test_cancel_after_open_before_write_has_no_measurements);
  RUN_TEST(test_partial_write_never_passes);
  RUN_TEST(test_complete_agreeing_output_passes);
  RUN_TEST(test_close_error_or_invalid_cursor_never_passes);
  RUN_TEST(test_fresh_snapshot_prevents_stale_measurements);
  return UNITY_END();
}
