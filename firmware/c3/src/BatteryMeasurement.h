#pragma once
#include <stdint.h>
namespace battery {
constexpr uint32_t kUpperOhms = 21750;
constexpr uint32_t kLowerOhms = 9960;
constexpr uint8_t kSampleCount = 5;
struct Reading {
  uint16_t adcMv;
  uint16_t batteryMv;
  bool valid;
};
// Accept only credible one-cell readings. A disconnected wire does not imply 0%.
// Actual resistor measurements (2026-12-22): 21.75k and 9.96k.
Reading evaluate(const uint16_t (&samples)[kSampleCount]);
}
