#ifndef PHOTO_RESAMPLE_H
#define PHOTO_RESAMPLE_H

#include <algorithm>
#include <cstdint>

// Bounded separable triangle resampler shared by the firmware photo worker and
// the host measurement harness. Integer only, no allocation, no platform
// dependencies, so the exact code that runs on the CYD can be measured on the
// host and vice versa.
//
// The kernel is a triangle (the filter Pillow calls BILINEAR) whose support is
// the sampling ratio clamped to [1, 2] source pixels. Support 1 means classic
// 2-tap bilinear for upscaling; a wider support low-passes before decimation,
// which is what keeps the resize free of the nearest-neighbour blockiness.
// kMaxTaps bounds the window, so a streaming implementation only ever needs
// kMaxTaps consecutive source rows/columns.

namespace photo {

constexpr int kMaxTaps = 4;
constexpr uint32_t kOne16 = 65536U;  // 1.0 in Q16
constexpr uint32_t kMaxSupport16 = 2U * kOne16;
constexpr uint32_t kWeightScale = 256U;  // Q8 weights, normalised to 256

struct Tap {
  uint16_t index;   // source coordinate
  uint16_t weight;  // Q8 weight; all taps of one axis sum to 256
};

// Fixed-size, caller-owned lookup entry. Keeping the map on the worker stack
// avoids another heap allocation while TLS/decoder allocations are changing
// the largest contiguous block.
struct AxisMap {
  Tap taps[kMaxTaps];
  uint8_t count = 0;
};

inline uint32_t mulDivRound(uint32_t value, uint32_t numerator,
                            uint32_t denominator) {
  return static_cast<uint32_t>(
      (static_cast<uint64_t>(value) * numerator + denominator / 2) /
      denominator);
}

// Result of the cover/contain fit, in the same terms the worker streams with.
struct FitGeometry {
  bool portrait = false;
  uint32_t foregroundWidth = 0;
  uint32_t foregroundHeight = 0;
  uint32_t offsetX = 0;
  uint32_t offsetY = 0;
  uint32_t sourceStartX = 0;
  uint32_t sourceExtentX = 0;
  uint32_t sourceStartY = 0;
  uint32_t sourceExtentY = 0;
};

// Cover for landscape/square and contain for portrait, rounded exactly like
// Pillow's ImageOps.fit/contain. The earlier integer-percentage version
// truncated the contained size (e.g. 179x239 instead of 180x240) which left a
// one pixel strip of background at the frame edge and misregistered the
// foreground against the reference by one pixel.
inline FitGeometry computeFit(uint32_t sourceWidth, uint32_t sourceHeight,
                              uint32_t frameWidth, uint32_t frameHeight) {
  FitGeometry fit;
  fit.portrait = sourceHeight > sourceWidth;
  if (fit.portrait) {
    fit.foregroundHeight = frameHeight;
    fit.foregroundWidth =
        std::min(frameWidth,
                 mulDivRound(sourceWidth, frameHeight, sourceHeight));
    fit.sourceStartX = 0;
    fit.sourceExtentX = sourceWidth;
    fit.sourceStartY = 0;
    fit.sourceExtentY = sourceHeight;
  } else {
    fit.foregroundWidth = frameWidth;
    fit.foregroundHeight = frameHeight;
    if (static_cast<uint64_t>(sourceWidth) * frameHeight >=
        static_cast<uint64_t>(sourceHeight) * frameWidth) {
      fit.sourceExtentY = sourceHeight;
      fit.sourceExtentX = std::min(
          sourceWidth, mulDivRound(sourceHeight, frameWidth, frameHeight));
    } else {
      fit.sourceExtentX = sourceWidth;
      fit.sourceExtentY = std::min(
          sourceHeight, mulDivRound(sourceWidth, frameHeight, frameWidth));
    }
    fit.sourceStartX = (sourceWidth - fit.sourceExtentX) / 2;
    fit.sourceStartY = (sourceHeight - fit.sourceExtentY) / 2;
  }
  fit.offsetX = (frameWidth - fit.foregroundWidth) / 2;
  fit.offsetY = (frameHeight - fit.foregroundHeight) / 2;
  return fit;
}

// Largest JPEGDEC downscale whose decoded raster is still big enough to build
// the 320x240 frame without upscaling. JPEGDEC only offers 1/1, 1/2, 1/4, 1/8
// inclusive ors; 1 is the full-resolution fallback for small sources.
inline uint8_t selectDecodeScale(uint32_t sourceWidth, uint32_t sourceHeight,
                                 uint32_t frameWidth, uint32_t frameHeight) {
  const bool portrait = sourceHeight > sourceWidth;
  for (uint8_t scale = 8; scale > 1; scale = static_cast<uint8_t>(scale >> 1)) {
    const uint32_t rasterWidth = (sourceWidth + scale - 1) / scale;
    const uint32_t rasterHeight = (sourceHeight + scale - 1) / scale;
    const bool sufficient =
        portrait ? rasterHeight >= frameHeight
                 : (rasterWidth >= frameWidth && rasterHeight >= frameHeight);
    if (sufficient) return scale;
  }
  return 1;
}

// Build the taps for one output coordinate of one axis.
//
//   sourceSize    decoded raster size along the axis
//   sourceStart   first source pixel that maps to outputIndex == 0
//   sourceExtent  number of source pixels that span the whole output range
//   outputExtent  number of output pixels the extent is mapped across
//   outputIndex   output coordinate, in [0, outputExtent)
//
// Returns the number of taps written (1..kMaxTaps). Indices are clamped to the
// raster so edge weight folds onto the boundary pixel, exactly like a
// clamped-edge resize.
inline int buildAxisTaps(uint32_t sourceSize, uint32_t sourceStart,
                         uint32_t sourceExtent, uint32_t outputExtent,
                         uint32_t outputIndex, Tap* taps) {
  if (sourceSize == 0 || sourceExtent == 0 || outputExtent == 0 ||
      outputIndex >= outputExtent) {
    return 0;
  }

  const uint32_t scale = mulDivRound(sourceExtent, kOne16, outputExtent);
  uint32_t support = scale < kOne16 ? kOne16 : scale;
  if (support > kMaxSupport16) support = kMaxSupport16;

  // Pixel centres sit at (i + 0.5); work in Q16.
  const int64_t center = (static_cast<int64_t>(2U * outputIndex + 1U) * scale) / 2;

  int32_t base = static_cast<int32_t>(
      (center - static_cast<int64_t>(support)) >> 16);
  const int64_t last =
      (center + static_cast<int64_t>(support)) >> 16;
  if (base + kMaxTaps - 1 < last) base = static_cast<int32_t>(last) - (kMaxTaps - 1);
  if (base < 0) base = 0;

  uint32_t raw[kMaxTaps];
  uint32_t total = 0;
  for (int i = 0; i < kMaxTaps; ++i) {
    const int64_t position = static_cast<int64_t>(base + i) * kOne16 + 32768;
    const int64_t distance = position - center;
    const uint32_t magnitude =
        static_cast<uint32_t>(distance < 0 ? -distance : distance);
    if (magnitude >= support) {
      raw[i] = 0;
    } else {
      raw[i] = static_cast<uint32_t>(
          ((static_cast<uint64_t>(support - magnitude) << 16) / support));
    }
    total += raw[i];
  }

  const uint32_t fallback =
      sourceStart + outputIndex * sourceExtent / outputExtent;

  int count = 0;
  if (total == 0) {
    // Degenerate ratio (output far larger than the source): point sample.
    taps[0].index =
        static_cast<uint16_t>(fallback < sourceSize ? fallback : sourceSize - 1);
    taps[0].weight = static_cast<uint16_t>(kWeightScale);
    return 1;
  }

  uint32_t assigned = 0;
  for (int i = 0; i < kMaxTaps; ++i) {
    const uint32_t extentIndex = static_cast<uint32_t>(base + i);
    if (extentIndex >= sourceExtent) break;
    uint32_t weight = static_cast<uint32_t>(
        (static_cast<uint64_t>(raw[i]) * kWeightScale + total / 2) / total);
    if (weight == 0) continue;
    uint32_t absolute = sourceStart + extentIndex;
    absolute = absolute < sourceSize ? absolute : sourceSize - 1;
    taps[count].index = static_cast<uint16_t>(absolute);
    // Rounding individual Q8 weights may otherwise make their sum one unit
    // larger than 256. Saturating the final contribution is preferable to an
    // unsigned underflow during normalisation below.
    if (assigned + weight > kWeightScale) weight = kWeightScale - assigned;
    taps[count].weight = static_cast<uint16_t>(weight);
    assigned += weight;
    ++count;
  }
  if (count == 0) {
    taps[0].index =
        static_cast<uint16_t>(fallback < sourceSize ? fallback : sourceSize - 1);
    taps[0].weight = static_cast<uint16_t>(kWeightScale);
    return 1;
  }
  // Normalise to exactly 256 so the two axes compose without drift.
  taps[count - 1].weight = static_cast<uint16_t>(
      taps[count - 1].weight + (kWeightScale - assigned));
  return count;
}

inline void buildAxisMap(uint32_t sourceSize, uint32_t sourceStart,
                         uint32_t sourceExtent, uint32_t outputExtent,
                         AxisMap* map) {
  for (uint32_t output = 0; output < outputExtent; ++output) {
    map[output].count = static_cast<uint8_t>(buildAxisTaps(
        sourceSize, sourceStart, sourceExtent, outputExtent, output,
        map[output].taps));
  }
}

inline void unpack565(uint16_t color, uint32_t& red, uint32_t& green,
                      uint32_t& blue) {
  red = (color >> 11) & 0x1FU;
  green = (color >> 5) & 0x3FU;
  blue = color & 0x1FU;
}

inline uint16_t pack565(uint32_t red, uint32_t green, uint32_t blue) {
  return static_cast<uint16_t>(((red & 0x1FU) << 11) | ((green & 0x3FU) << 5) |
                               (blue & 0x1FU));
}

// Weighted blend of one 565 value per tap. Weights are Q8 and sum to 256.
inline uint16_t blend565(const uint16_t* source, const Tap* taps, int count) {
  uint32_t red = 0;
  uint32_t green = 0;
  uint32_t blue = 0;
  for (int i = 0; i < count; ++i) {
    uint32_t r;
    uint32_t g;
    uint32_t b;
    unpack565(source[taps[i].index], r, g, b);
    red += r * taps[i].weight;
    green += g * taps[i].weight;
    blue += b * taps[i].weight;
  }
  return pack565((red + 128U) >> 8, (green + 128U) >> 8, (blue + 128U) >> 8);
}

// Blend one already-unpacked channel triple; used where the caller keeps the
// taps for both axes and wants a single pass over the 4 (2x2) contributions.
struct Blend565 {
  uint32_t red = 0;
  uint32_t green = 0;
  uint32_t blue = 0;

  inline void add(uint16_t color, uint32_t weight) {
    uint32_t r;
    uint32_t g;
    uint32_t b;
    unpack565(color, r, g, b);
    red += r * weight;
    green += g * weight;
    blue += b * weight;
  }

  inline uint16_t value() const {
    return pack565((red + 128U) >> 8, (green + 128U) >> 8, (blue + 128U) >> 8);
  }
};

}  // namespace photo

#endif  // PHOTO_RESAMPLE_H
