#include "JpegValidation.h"

namespace jpegvalidation {
namespace {

bool isNonBaselineSof(std::uint8_t marker) {
  return (marker >= 0xC1 && marker <= 0xC3) ||
         (marker >= 0xC5 && marker <= 0xC7) ||
         (marker >= 0xC9 && marker <= 0xCB) ||
         (marker >= 0xCD && marker <= 0xCF);
}

Subsampling classifySubsampling(const JpegInfo& info) {
  if (info.componentCount == 1) {
    return Subsampling::kGrayscale;
  }
  if (info.componentCount != 3) {
    return Subsampling::kOther;
  }

  const ComponentInfo& luma = info.components[0];
  const ComponentInfo& cb = info.components[1];
  const ComponentInfo& cr = info.components[2];
  if (cb.horizontalSampling != cr.horizontalSampling ||
      cb.verticalSampling != cr.verticalSampling) {
    return Subsampling::kOther;
  }
  if (luma.horizontalSampling == cb.horizontalSampling &&
      luma.verticalSampling == cb.verticalSampling) {
    return Subsampling::k444;
  }
  if (luma.horizontalSampling == 2 * cb.horizontalSampling &&
      luma.verticalSampling == cb.verticalSampling) {
    return Subsampling::k422;
  }
  if (luma.horizontalSampling == 2 * cb.horizontalSampling &&
      luma.verticalSampling == 2 * cb.verticalSampling) {
    return Subsampling::k420;
  }
  if (luma.horizontalSampling == cb.horizontalSampling &&
      luma.verticalSampling == 2 * cb.verticalSampling) {
    return Subsampling::k440;
  }
  if (luma.horizontalSampling == 4 * cb.horizontalSampling &&
      luma.verticalSampling == cb.verticalSampling) {
    return Subsampling::k411;
  }
  return Subsampling::kOther;
}

}  // namespace

const char* resultName(Result result) {
  switch (result) {
    case Result::kNeedMoreData:
      return "need_more_data";
    case Result::kValid:
      return "valid";
    case Result::kInvalidArgument:
      return "invalid_argument";
    case Result::kMissingSoi:
      return "missing_soi";
    case Result::kMissingSof:
      return "missing_sof";
    case Result::kNotBaselineJpeg:
      return "not_baseline_jpeg";
    case Result::kMalformed:
      return "malformed_jpeg";
    case Result::kTruncated:
      return "truncated_jpeg";
  }
  return "unknown";
}

Validator::Validator() { reset(); }

void Validator::reset() {
  state_ = State::kSoiPrefix;
  result_ = Result::kNeedMoreData;
  info_ = JpegInfo();
  marker_ = 0;
  segmentLength_ = 0;
  payloadRemaining_ = 0;
  payloadIndex_ = 0;
}

Result Validator::fail(Result result) {
  result_ = result;
  return result_;
}

Result Validator::marker(std::uint8_t value) {
  marker_ = value;
  if (value == 0x00) {
    return fail(Result::kMalformed);
  }
  if (value == 0xD9 || value == 0xDA) {
    return fail(Result::kMissingSof);
  }
  if (isNonBaselineSof(value)) {
    return fail(Result::kNotBaselineJpeg);
  }
  if (value == 0xD8 || value == 0x01 ||
      (value >= 0xD0 && value <= 0xD7)) {
    return fail(Result::kMalformed);
  }
  state_ = State::kLengthHigh;
  segmentLength_ = 0;
  return result_;
}

Result Validator::payloadByte(std::uint8_t value) {
  if (marker_ == 0xC0) {
    if (payloadIndex_ == 0) {
      info_.precision = value;
      if (value != 8) {
        return fail(Result::kMalformed);
      }
    } else if (payloadIndex_ == 1) {
      info_.height = static_cast<std::uint16_t>(value) << 8;
    } else if (payloadIndex_ == 2) {
      info_.height = static_cast<std::uint16_t>(info_.height | value);
    } else if (payloadIndex_ == 3) {
      info_.width = static_cast<std::uint16_t>(value) << 8;
    } else if (payloadIndex_ == 4) {
      info_.width = static_cast<std::uint16_t>(info_.width | value);
    } else if (payloadIndex_ == 5) {
      info_.componentCount = value;
      if (value == 0 || value > 4 ||
          segmentLength_ != static_cast<std::uint16_t>(8 + 3 * value) ||
          info_.width == 0 || info_.height == 0) {
        return fail(Result::kMalformed);
      }
    } else {
      const std::uint16_t componentByte = payloadIndex_ - 6;
      const std::uint8_t component = static_cast<std::uint8_t>(componentByte / 3);
      const std::uint8_t field = static_cast<std::uint8_t>(componentByte % 3);
      if (component >= info_.componentCount) {
        return fail(Result::kMalformed);
      }
      if (field == 0) {
        for (std::uint8_t index = 0; index < component; ++index) {
          if (info_.components[index].id == value) {
            return fail(Result::kMalformed);
          }
        }
        info_.components[component].id = value;
      } else if (field == 1) {
        const std::uint8_t horizontal = value >> 4;
        const std::uint8_t vertical = value & 0x0F;
        if (horizontal == 0 || horizontal > 4 || vertical == 0 || vertical > 4) {
          return fail(Result::kMalformed);
        }
        info_.components[component].horizontalSampling = horizontal;
        info_.components[component].verticalSampling = vertical;
      } else if (value > 3) {
        return fail(Result::kMalformed);
      }
    }
  }

  ++payloadIndex_;
  --payloadRemaining_;
  if (payloadRemaining_ == 0) {
    if (marker_ == 0xC0) {
      if (info_.componentCount == 0) {
        return fail(Result::kMalformed);
      }
      info_.subsampling = classifySubsampling(info_);
      result_ = Result::kValid;
    } else {
      state_ = State::kMarkerPrefix;
    }
  }
  return result_;
}

Result Validator::consume(const std::uint8_t* bytes, std::size_t size) {
  if (result_ != Result::kNeedMoreData) {
    return result_;
  }
  if (bytes == nullptr && size != 0) {
    return fail(Result::kInvalidArgument);
  }

  for (std::size_t index = 0; index < size; ++index) {
    const std::uint8_t value = bytes[index];
    switch (state_) {
      case State::kSoiPrefix:
        if (value != 0xFF) {
          return fail(Result::kMissingSoi);
        }
        state_ = State::kSoiCode;
        break;
      case State::kSoiCode:
        if (value != 0xD8) {
          return fail(Result::kMissingSoi);
        }
        state_ = State::kMarkerPrefix;
        break;
      case State::kMarkerPrefix:
        if (value != 0xFF) {
          return fail(Result::kMalformed);
        }
        state_ = State::kMarkerCode;
        break;
      case State::kMarkerCode:
        if (value != 0xFF) {
          const Result markerResult = marker(value);
          if (markerResult != Result::kNeedMoreData) {
            return markerResult;
          }
        }
        break;
      case State::kLengthHigh:
        segmentLength_ = static_cast<std::uint16_t>(value) << 8;
        state_ = State::kLengthLow;
        break;
      case State::kLengthLow:
        segmentLength_ = static_cast<std::uint16_t>(segmentLength_ | value);
        if (segmentLength_ < 2) {
          return fail(Result::kMalformed);
        }
        payloadRemaining_ = segmentLength_ - 2;
        payloadIndex_ = 0;
        if (payloadRemaining_ == 0) {
          if (marker_ == 0xC0) {
            return fail(Result::kMalformed);
          }
          state_ = State::kMarkerPrefix;
        } else {
          state_ = State::kPayload;
        }
        break;
      case State::kPayload: {
        const Result payloadResult = payloadByte(value);
        if (payloadResult != Result::kNeedMoreData) {
          return payloadResult;
        }
        break;
      }
    }
  }
  return result_;
}

Result Validator::finish() {
  if (result_ != Result::kNeedMoreData) {
    return result_;
  }
  if (state_ == State::kSoiPrefix) {
    return fail(Result::kMissingSoi);
  }
  if (state_ == State::kMarkerPrefix) {
    return fail(Result::kMissingSof);
  }
  return fail(Result::kTruncated);
}

Result Validator::result() const { return result_; }

const JpegInfo& Validator::info() const { return info_; }

Result validate(const std::uint8_t* bytes, std::size_t size, JpegInfo& info) {
  Validator validator;
  Result result = validator.consume(bytes, size);
  if (result == Result::kNeedMoreData) {
    result = validator.finish();
  }
  info = validator.info();
  return result;
}

}  // namespace jpegvalidation
