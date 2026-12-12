#pragma once

#include <cstddef>
#include <cstdint>

namespace jpegvalidation {

enum class Result : std::uint8_t {
  kNeedMoreData,
  kValid,
  kInvalidArgument,
  kMissingSoi,
  kMissingSof,
  kNotBaselineJpeg,
  kMalformed,
  kTruncated,
};

enum class Subsampling : std::uint8_t {
  kUnknown,
  kGrayscale,
  k444,
  k422,
  k420,
  k440,
  k411,
  kOther,
};

struct ComponentInfo {
  std::uint8_t id = 0;
  std::uint8_t horizontalSampling = 0;
  std::uint8_t verticalSampling = 0;
};

struct JpegInfo {
  std::uint16_t width = 0;
  std::uint16_t height = 0;
  std::uint8_t precision = 0;
  std::uint8_t componentCount = 0;
  ComponentInfo components[4];
  Subsampling subsampling = Subsampling::kUnknown;
};

// Returns stable lower-case identifiers suitable for logs and API errors.
const char* resultName(Result result);

class Validator {
 public:
  Validator();

  void reset();
  Result consume(const std::uint8_t* bytes, std::size_t size);
  Result finish();
  Result result() const;
  const JpegInfo& info() const;

 private:
  enum class State : std::uint8_t {
    kSoiPrefix,
    kSoiCode,
    kMarkerPrefix,
    kMarkerCode,
    kLengthHigh,
    kLengthLow,
    kPayload,
  };

  Result fail(Result result);
  Result marker(std::uint8_t value);
  Result payloadByte(std::uint8_t value);

  State state_ = State::kSoiPrefix;
  Result result_ = Result::kNeedMoreData;
  JpegInfo info_;
  std::uint8_t marker_ = 0;
  std::uint16_t segmentLength_ = 0;
  std::uint16_t payloadRemaining_ = 0;
  std::uint16_t payloadIndex_ = 0;
};

Result validate(const std::uint8_t* bytes, std::size_t size, JpegInfo& info);

}  // namespace jpegvalidation
