#include <unity.h>

#include "PhotoProcessingRetry.h"

namespace {

photoretry::Failure safeWriteFailure(std::uint8_t attempts) {
  photoretry::Failure failure;
  failure.rasterWriteFailed = true;  // injected short write / EIO
  failure.resourcesReleased = true;
  failure.filesystemReadable = true;
  failure.alarmSafe = true;
  failure.completedAttempts = attempts;
  return failure;
}

void testFirstEioRetriesOnlyAfterCleanupAndReadonlyProbe() {
  const photoretry::Failure failure = safeWriteFailure(1);
  TEST_ASSERT_EQUAL(photoretry::Decision::kRetryFreshAttempt,
                    photoretry::decide(failure));
  TEST_ASSERT_EQUAL_UINT8(5, photoretry::kMaximumAttempts);
  TEST_ASSERT_TRUE(photoretry::kBackoffMs > 0);
}

void testFifthEioIsPermanentStorageFault() {
  const photoretry::Failure failure = safeWriteFailure(5);
  TEST_ASSERT_EQUAL(photoretry::Decision::kStorageFault,
                    photoretry::decide(failure));
}

void testOutputShortWriteUsesSameBoundedPolicy() {
  photoretry::Failure failure = safeWriteFailure(1);
  failure.rasterWriteFailed = false;
  failure.outputWriteFailed = true;  // injected encoder short write / EIO
  TEST_ASSERT_EQUAL(photoretry::Decision::kRetryFreshAttempt,
                    photoretry::decide(failure));
}

void testCancellationNeverRetries() {
  photoretry::Failure failure = safeWriteFailure(1);
  failure.cancelled = true;
  TEST_ASSERT_EQUAL(photoretry::Decision::kDoNotRetry,
                    photoretry::decide(failure));
}

void testUnsafeAlarmWindowNeverRetries() {
  photoretry::Failure failure = safeWriteFailure(1);
  failure.alarmSafe = false;
  TEST_ASSERT_EQUAL(photoretry::Decision::kStorageFault,
                    photoretry::decide(failure));
}

void testNoRetryWithoutClosedResourcesOrReadableFilesystem() {
  photoretry::Failure failure = safeWriteFailure(1);
  failure.resourcesReleased = false;
  TEST_ASSERT_EQUAL(photoretry::Decision::kStorageFault,
                    photoretry::decide(failure));
  failure.resourcesReleased = true;
  failure.filesystemReadable = false;
  TEST_ASSERT_EQUAL(photoretry::Decision::kStorageFault,
                    photoretry::decide(failure));
}

void testNonStorageFailureDoesNotRetry() {
  photoretry::Failure failure = safeWriteFailure(1);
  failure.rasterWriteFailed = false;
  TEST_ASSERT_EQUAL(photoretry::Decision::kDoNotRetry,
                    photoretry::decide(failure));
}

}  // namespace

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testFirstEioRetriesOnlyAfterCleanupAndReadonlyProbe);
  RUN_TEST(testFifthEioIsPermanentStorageFault);
  RUN_TEST(testOutputShortWriteUsesSameBoundedPolicy);
  RUN_TEST(testCancellationNeverRetries);
  RUN_TEST(testUnsafeAlarmWindowNeverRetries);
  RUN_TEST(testNoRetryWithoutClosedResourcesOrReadableFilesystem);
  RUN_TEST(testNonStorageFailureDoesNotRetry);
  return UNITY_END();
}
