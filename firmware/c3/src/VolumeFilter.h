#pragma once

#include <cstdint>

// Single producer for STATUS and VOLUME_CHANGED. Intermediate targets are
// private: only the latest target at a transmit opportunity is published.
class VolumeFilter {
 public:
  static constexpr std::uint32_t kSampleMs = 5;
  static constexpr std::uint32_t kReportMs = 20;

  explicit VolumeFilter(std::uint16_t initialRaw = 0, std::uint32_t nowMs = 0);
  // True exactly when the caller should send a new VOLUME_CHANGED frame.
  bool sample(std::uint16_t raw, std::uint32_t nowMs);
  std::uint8_t volume() const { return published_; }
  static std::uint16_t median(std::uint16_t a, std::uint16_t b, std::uint16_t c);
  static std::uint8_t mapToVolume(std::uint16_t raw);

 private:
  void track(std::uint16_t filtered);

  std::uint16_t older_, previous_;
  std::int32_t emaQ8_;
  std::uint16_t rest_;
  bool moving_ = false;
  std::uint16_t low_ = 0, high_ = 0;
  std::uint32_t sum_ = 0;
  std::uint8_t count_ = 0;
  std::uint8_t target_, published_;
  std::uint32_t lastReportMs_;
};
