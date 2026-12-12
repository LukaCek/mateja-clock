#pragma once

#include <cstdint>

// Small, platform-independent policy for a *new* processing attempt after a
// storage write failure. It deliberately has no retry loop: the service owns
// cleanup, a read-only filesystem probe, and scheduling the later attempt.
namespace photoretry {

constexpr std::uint8_t kMaximumAttempts = 5;
constexpr std::uint32_t kBackoffMs = 750;

enum class Decision : std::uint8_t {
  kDoNotRetry,
  kRetryFreshAttempt,
  kStorageFault,
};

struct Failure {
  bool cancelled = false;
  bool rasterWriteFailed = false;  // includes a short write / EIO
  bool outputWriteFailed = false;  // includes encoder short write / EIO
  bool resourcesReleased = false;
  bool filesystemReadable = false;
  bool alarmSafe = false;          // includes the >30-minute exclusion
  std::uint8_t completedAttempts = 0;
};

inline bool isStorageWriteFailure(const Failure& failure) {
  return failure.rasterWriteFailed || failure.outputWriteFailed;
}

inline Decision decide(const Failure& failure) {
  if (failure.cancelled || !isStorageWriteFailure(failure)) {
    return Decision::kDoNotRetry;
  }
  if (failure.completedAttempts >= kMaximumAttempts) {
    return Decision::kStorageFault;
  }
  if (!failure.resourcesReleased || !failure.filesystemReadable ||
      !failure.alarmSafe) {
    return Decision::kStorageFault;
  }
  return Decision::kRetryFreshAttempt;
}

}  // namespace photoretry
