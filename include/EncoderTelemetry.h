#pragma once

#include <cstdint>

namespace encodertelemetry {

struct Snapshot {
  std::uint32_t writesRequested = 0;
  std::uint32_t writesReturned = 0;
  std::uint32_t position = 0;
  std::uint32_t size = 0;
  std::uint32_t reopenedSize = 0;
  bool positionAvailable = false;
  bool sizeAvailable = false;
  bool reopenedSizeAvailable = false;
  bool writeFailure = false;
  bool positionInvalid = false;
};

// A completed output is trustworthy only when every independent observation
// exists and agrees. Cancelled/unavailable observations cannot pass.
inline bool completedOutputValid(const Snapshot& value,
                                 std::uint32_t encoderClaim) {
  return encoderClaim != 0 && !value.writeFailure && !value.positionInvalid &&
         value.positionAvailable && value.sizeAvailable &&
         value.reopenedSizeAvailable && encoderClaim == value.writesReturned &&
         value.position == value.writesReturned &&
         value.size == value.writesReturned &&
         value.reopenedSize == value.writesReturned;
}

}  // namespace encodertelemetry
