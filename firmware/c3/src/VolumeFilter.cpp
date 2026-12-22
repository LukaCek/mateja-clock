#include "VolumeFilter.h"

#include <algorithm>
#include <cstdlib>

namespace {
// One percentage point spans about 41 ADC counts. Measure motion relative
// to the resting ADC position, not a rounding boundary between two labels.
constexpr int kWakeCounts = 26;
constexpr int kTrackingCounts = 32;
constexpr int kStableSpan = 20;
constexpr int kStableSamples = 10;  // 50 ms
// A real sweep reaches the upper range before clipping. On this unit an
// intermittent input also reads exactly 4095, sometimes for several seconds.
constexpr int kNearFullScale = 3890;  // 95%
}

VolumeFilter::VolumeFilter(std::uint16_t initialRaw, std::uint32_t nowMs)
    : older_(initialRaw), previous_(initialRaw), emaQ8_(initialRaw << 8),
      rest_(initialRaw), target_(mapToVolume(initialRaw)), published_(target_),
      lastReportMs_(nowMs) {}

std::uint8_t VolumeFilter::mapToVolume(std::uint16_t raw) {
  const std::uint32_t scaled = static_cast<std::uint32_t>(raw) * 100 + 2047;
  return static_cast<std::uint8_t>(std::min<std::uint32_t>(scaled / 4095, 100));
}

std::uint16_t VolumeFilter::median(std::uint16_t a, std::uint16_t b, std::uint16_t c) {
  if (a > b) std::swap(a, b);
  return std::max(a, std::min(b, c));
}

bool VolumeFilter::sample(std::uint16_t raw, std::uint32_t nowMs) {
  // Don't feed an implausible rail jump into the history. Continue settling
  // on the last good input; resume immediately on the next measurable sample.
  if (raw == 4095 && previous_ < kNearFullScale) raw = previous_;
  const auto middle = median(older_, previous_, raw);
  older_ = previous_;
  previous_ = raw;
  emaQ8_ += ((middle << 8) - emaQ8_) / 2;
  track(static_cast<std::uint16_t>((emaQ8_ + 128) >> 8));

  if (target_ == published_ || nowMs - lastReportMs_ < kReportMs) return false;
  published_ = target_;
  lastReportMs_ = nowMs;
  return true;
}

void VolumeFilter::track(std::uint16_t filtered) {
  if (!moving_) {
    if (std::abs(filtered - rest_) < kWakeCounts) return;
    moving_ = true;
  }

  const int center = (target_ * 4095 + 50) / 100;
  if (std::abs(filtered - center) >= kTrackingCounts) {
    target_ = mapToVolume(filtered);
  }

  low_ = std::min(low_, filtered);
  high_ = std::max(high_, filtered);
  if (!count_ || high_ - low_ > kStableSpan) {
    low_ = high_ = filtered;
    sum_ = 0;
    count_ = 0;
  }
  sum_ += filtered;
  if (++count_ == kStableSamples) {
    // Resolve the last fraction of a step once, then latch the result even
    // when the resting value straddles a percentage boundary.
    rest_ = (sum_ + count_ / 2) / count_;
    target_ = mapToVolume(rest_);
    count_ = 0;
    moving_ = false;
  }
}
