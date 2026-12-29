#include <unity.h>

#include <cstdint>

#include "BatteryMeasurement.h"
#include "RtclinkProtocol.h"
#include "InputDebounce.h"
#include "RtcPolicy.h"
#include "RtcConsole.h"
#include "VolumeFilter.h"

namespace {

// --- RtcPolicy ------------------------------------------------------------

void testCivilEpochRoundTrip() {
  int y = 0, m = 0, d = 0, h = 0, mi = 0, s = 0;
  const std::int64_t epoch = rtcpolicy::civilToEpoch(2026, 9, 15, 14, 30, 5);
  rtcpolicy::epochToCivil(epoch, y, m, d, h, mi, s);
  TEST_ASSERT_EQUAL(2026, y);
  TEST_ASSERT_EQUAL(9, m);
  TEST_ASSERT_EQUAL(15, d);
  TEST_ASSERT_EQUAL(14, h);
  TEST_ASSERT_EQUAL(30, mi);
  TEST_ASSERT_EQUAL(5, s);
}

void testEpochCivilRoundTrip() {
  const std::int64_t epoch = 1789482605;  // 2026-09-15 14:30:05 UTC
  int y = 0, m = 0, d = 0, h = 0, mi = 0, s = 0;
  rtcpolicy::epochToCivil(epoch, y, m, d, h, mi, s);
  TEST_ASSERT_EQUAL(1789482605,
                    rtcpolicy::civilToEpoch(y, m, d, h, mi, s));
  TEST_ASSERT_EQUAL(2026, y);
}

void testEpochPlausibleBounds() {
  const auto minEpoch = rtcpolicy::civilToEpoch(rtcpolicy::kMinYear, 1, 1, 0, 0, 0);
  const auto maxEpoch = rtcpolicy::civilToEpoch(rtcpolicy::kMaxYear, 12, 31, 23, 59, 59);
  TEST_ASSERT_TRUE(rtcpolicy::epochPlausible(static_cast<uint32_t>(minEpoch)));
  TEST_ASSERT_TRUE(rtcpolicy::epochPlausible(static_cast<uint32_t>(maxEpoch)));
  TEST_ASSERT_TRUE(rtcpolicy::epochPlausible(1789482605));
}

void testEpochPlausibleRejectsOutOfRange() {
  const auto beforeMin = rtcpolicy::civilToEpoch(2024, 12, 31, 23, 59, 59);
  const auto afterMax = rtcpolicy::civilToEpoch(2100, 1, 1, 0, 0, 0);
  TEST_ASSERT_FALSE(rtcpolicy::epochPlausible(static_cast<uint32_t>(beforeMin)));
  TEST_ASSERT_FALSE(rtcpolicy::epochPlausible(static_cast<uint32_t>(afterMax)));
  TEST_ASSERT_FALSE(rtcpolicy::epochPlausible(0));
}

// --- Debouncer ------------------------------------------------------------

// Simulates a bouncy button: unstable LOW for < debounceMs then settles.
void testButtonDebounceSinglePress() {
  Debouncer db;
  db.begin(false, 0);
  uint32_t nowMs = 0;
  const uint32_t debounceMs = 40;

  nowMs += 5;
  TEST_ASSERT_FALSE(db.sample(true, nowMs, debounceMs));  // bounce LOW
  nowMs += 5;
  TEST_ASSERT_FALSE(db.sample(false, nowMs, debounceMs));  // bounce back
  nowMs += 10;
  TEST_ASSERT_FALSE(db.sample(true, nowMs, debounceMs));   // bounce LOW
  nowMs += 45;
  TEST_ASSERT_TRUE(db.sample(true, nowMs, debounceMs));    // settles LOW
  TEST_ASSERT_TRUE(db.stable());
  TEST_ASSERT_TRUE(db.risingEdge());   // active = pressed

  // After settling, no further edges while held.
  nowMs += 100;
  TEST_ASSERT_FALSE(db.sample(true, nowMs, debounceMs));

  nowMs += 5;
  TEST_ASSERT_FALSE(db.sample(false, nowMs, debounceMs));  // release bounce
  nowMs += 5;
  TEST_ASSERT_FALSE(db.sample(true, nowMs, debounceMs));
  nowMs += 45;
  TEST_ASSERT_FALSE(db.sample(false, nowMs, debounceMs));  // release begins
  nowMs += 45;
  TEST_ASSERT_TRUE(db.sample(false, nowMs, debounceMs));   // settles released
  TEST_ASSERT_FALSE(db.stable());
  TEST_ASSERT_TRUE(db.fallingEdge());
}

void testDebouncerNoEdgeBeforeWindow() {
  Debouncer db;
  db.begin(false, 0);
  uint32_t nowMs = 0;
  const uint32_t debounceMs = 40;

  nowMs += 30;
  TEST_ASSERT_FALSE(db.sample(true, nowMs, debounceMs));
  TEST_ASSERT_FALSE(db.changed());
  nowMs += 10;  // still < 40ms of continuous HIGH
  TEST_ASSERT_FALSE(db.sample(true, nowMs, debounceMs));
  TEST_ASSERT_FALSE(db.changed());
  nowMs += 30;  // 70ms continuous HIGH total from first true sample
  TEST_ASSERT_TRUE(db.sample(true, nowMs, debounceMs));
  TEST_ASSERT_TRUE(db.changed());
}

void testSwitchDebounceBothWays() {
  Debouncer db;
  db.begin(false, 0);  // boot reads OFF
  uint32_t nowMs = 0;
  const uint32_t debounceMs = 40;

  nowMs += 10;
  TEST_ASSERT_FALSE(db.sample(true, nowMs, debounceMs));  // ON begins
  nowMs += 50;  // held long enough
  TEST_ASSERT_TRUE(db.sample(true, nowMs, debounceMs));
  TEST_ASSERT_TRUE(db.risingEdge());
  TEST_ASSERT_TRUE(db.stable());

  nowMs += 10;
  TEST_ASSERT_FALSE(db.sample(false, nowMs, debounceMs));  // OFF begins
  nowMs += 50;
  TEST_ASSERT_TRUE(db.sample(false, nowMs, debounceMs));
  TEST_ASSERT_TRUE(db.fallingEdge());
  TEST_ASSERT_FALSE(db.stable());
}

// --- VolumeFilter ---------------------------------------------------------

void testAdcMappingLow() {
  TEST_ASSERT_EQUAL_UINT8(0, VolumeFilter::mapToVolume(0));
}

void testAdcMappingMid() {
  const uint8_t mid = VolumeFilter::mapToVolume(2048);
  TEST_ASSERT_TRUE(mid >= 45 && mid <= 55);
}

void testAdcMappingHigh() {
  TEST_ASSERT_EQUAL_UINT8(100, VolumeFilter::mapToVolume(4095));
}

void testAdcMappingClamped() {
  // Raw values are 12-bit but guard against anything wider.
  TEST_ASSERT_EQUAL_UINT8(100, VolumeFilter::mapToVolume(65535));
}

void testStepAndEndpoints() {
  VolumeFilter vf;
  for (unsigned t = 5; t <= 100; t += 5) {
    vf.sample(t == 5 ? 3960 : 4095, t);
    if (t == 40) TEST_ASSERT_TRUE(vf.volume() >= 95);
  }
  TEST_ASSERT_EQUAL_UINT8(100, vf.volume());
  for (unsigned t = 105; t <= 200; t += 5) {
    vf.sample(0, t);
    if (t == 140) TEST_ASSERT_TRUE(vf.volume() <= 5);
  }
  TEST_ASSERT_EQUAL_UINT8(0, vf.volume());
}

void testUnexpectedFullScaleDropout() {
  VolumeFilter vf(2048);
  for (unsigned t = 5; t <= 5000; t += 5) {
    TEST_ASSERT_FALSE(vf.sample(4095, t));
    TEST_ASSERT_EQUAL_UINT8(50, vf.volume());
  }
  for (unsigned t = 5005; t <= 5100; t += 5) vf.sample(1638, t);
  TEST_ASSERT_EQUAL_UINT8(40, vf.volume());
  TEST_ASSERT_EQUAL_UINT8(100, VolumeFilter(4095).volume());
}

void testReversalAndReportCadence() {
  const uint32_t start = UINT32_MAX - 110;  // millis() wraps during motion
  VolumeFilter vf(800, start);
  unsigned last = 0;
  uint8_t sent = vf.volume(), peak = 0;
  for (unsigned t = 5; t <= 400; t += 5) {
    const unsigned raw = 800 + 12 * (t <= 200 ? t : 400 - t);
    if (vf.sample(raw, start + t)) {
      TEST_ASSERT_TRUE(t - last >= 20);
      TEST_ASSERT_NOT_EQUAL(sent, vf.volume());
      if (t > 220) TEST_ASSERT_TRUE(vf.volume() < sent);
      last = t;
      sent = vf.volume();
    }
    TEST_ASSERT_EQUAL_UINT8(sent, vf.volume());  // STATUS never runs ahead
    if (t == 200) peak = sent;
    if (t == 240) TEST_ASSERT_TRUE(sent < peak);
  }
  // The last sample may fall between report slots. Hold at the endpoint
  // for one more slot and check the pending value is the latest one.
  for (unsigned t = 405; t <= 420; t += 5) vf.sample(800, start + t);
  TEST_ASSERT_TRUE(peak > 70 && vf.volume() < 25);
}

void testOnePointBothWays() {
  VolumeFilter vf(2048);
  for (unsigned t = 5; t <= 200; t += 5) {
    vf.sample(t <= 100 ? 2089 : 2048, t);
    if (t == 50) TEST_ASSERT_EQUAL_UINT8(51, vf.volume());
  }
  TEST_ASSERT_EQUAL_UINT8(50, vf.volume());
}

void testNoiseAtRoundingBoundary() {
  VolumeFilter vf(2068);  // 50/51 boundary
  for (unsigned i = 1; i <= 10000; ++i) {
    const uint16_t raw = i % 53 ? 2054 + (i * 13) % 29 : 4095;
    TEST_ASSERT_FALSE(vf.sample(raw, i * 5));
  }
}

void testSettledCorrectionLatches() {
  VolumeFilter vf(0);
  // Approach 50.66% from below. Tracking hysteresis would leave 50%.
  for (unsigned t = 5; t <= 100; t += 5) vf.sample(2074, t);
  TEST_ASSERT_EQUAL_UINT8(51, vf.volume());
  for (unsigned t = 105; t <= 2000; t += 5) {
    TEST_ASSERT_FALSE(vf.sample(t % 10 ? 2064 : 2084, t));
  }
}

// Startup state generation: a switch read OFF at boot stays OFF until a stable
// change, and begin() from the boot read never fabricates an edge.
void testStartupStateNoFabricatedEdge() {
  Debouncer db;
  db.begin(false, 0);  // boot reads switch OFF
  uint32_t nowMs = 0;
  const uint32_t debounceMs = 40;
  for (uint32_t t = 0; t < 1000; t += 10) {
    nowMs = t;
    TEST_ASSERT_FALSE(db.sample(false, nowMs, debounceMs));
    TEST_ASSERT_FALSE(db.changed());
    TEST_ASSERT_FALSE(db.risingEdge());
    TEST_ASSERT_FALSE(db.stable());
  }
  // Switch closed later must produce exactly one edge after the full window.
  nowMs = 1010;
  TEST_ASSERT_FALSE(db.sample(true, nowMs, debounceMs));  // window starts
  nowMs = 1060;  // held >= 40 ms
  TEST_ASSERT_TRUE(db.sample(true, nowMs, debounceMs));
  TEST_ASSERT_TRUE(db.risingEdge());
  TEST_ASSERT_TRUE(db.changed());
  nowMs = 1070;
  TEST_ASSERT_FALSE(db.sample(true, nowMs, debounceMs));
  TEST_ASSERT_FALSE(db.risingEdge());
  TEST_ASSERT_TRUE(db.stable());
}

void testBatteryMeasuredDividerAndMedian() {
  const uint16_t samples[5] = {1319, 0, 1320, 2500, 1318};
  const auto r = battery::evaluate(samples);
  TEST_ASSERT_EQUAL_UINT16(1319, r.adcMv);
  TEST_ASSERT_EQUAL_UINT16(4199, r.batteryMv);
  TEST_ASSERT_TRUE(r.valid);
}
void testBatteryDisconnectedAndOutOfRange() {
  const uint16_t zero[5] = {0, 0, 0, 0, 10};
  TEST_ASSERT_FALSE(battery::evaluate(zero).valid);
  const uint16_t high[5] = {2500, 2500, 2500, 2500, 2500};
  TEST_ASSERT_FALSE(battery::evaluate(high).valid);
}
void testBatteryLowAndNominal() {
  const uint16_t low[5] = {950, 950, 950, 950, 950};
  TEST_ASSERT_EQUAL_UINT16(3025, battery::evaluate(low).batteryMv);
  TEST_ASSERT_TRUE(battery::evaluate(low).valid);
  const uint16_t nominal[5] = {1162, 1162, 1162, 1162, 1162};
  TEST_ASSERT_EQUAL_UINT16(3700, battery::evaluate(nominal).batteryMv);
  TEST_ASSERT_TRUE(battery::evaluate(nominal).valid);
}
rtclink::ParseStatus parsePacket(rtclink::FrameParser& parser, const uint8_t* buf, uint8_t n) {
  rtclink::ParseStatus result = rtclink::ParseStatus::kIncomplete;
  for (uint8_t i=0; i<n; ++i) result=parser.push(buf[i]);
  return result;
}
void testBatteryRequestAndLegacyPing() {
  uint8_t buf[rtclink::kMaxFrame];
  rtclink::FrameParser parser;
  auto n=rtclink::encodeRequestBattery(buf,sizeof(buf));
  TEST_ASSERT_EQUAL_UINT8(6,n);
  TEST_ASSERT_EQUAL_UINT8(0x04,buf[2]);
  TEST_ASSERT_TRUE(parsePacket(parser,buf,n)==rtclink::ParseStatus::kFrame);
  TEST_ASSERT_TRUE(parser.frame().type==rtclink::Type::kRequestBattery);
  TEST_ASSERT_EQUAL_UINT8(0,parser.frame().length);
  n=rtclink::encodePing(buf,sizeof(buf));
  TEST_ASSERT_TRUE(parsePacket(parser,buf,n)==rtclink::ParseStatus::kFrame);
  TEST_ASSERT_TRUE(parser.frame().type==rtclink::Type::kPing);
}
void testBatteryWireRoundTrip() {
  uint8_t buf[rtclink::kMaxFrame];
  rtclink::FrameParser parser;
  rtclink::BatteryStatus status, decoded;
  status.valid=true; status.cellMv=4152;
  auto n=rtclink::encodeBatteryStatus(status,buf,sizeof(buf));
  TEST_ASSERT_EQUAL_UINT8(9,n);
  TEST_ASSERT_EQUAL_UINT8(0x19,buf[2]);
  TEST_ASSERT_TRUE(parsePacket(parser,buf,n)==rtclink::ParseStatus::kFrame);
  TEST_ASSERT_TRUE(rtclink::decodeBatteryStatus(parser.frame(),decoded));
  TEST_ASSERT_TRUE(decoded.valid);
  TEST_ASSERT_EQUAL_UINT16(4152,decoded.cellMv);
  status.valid=false;
  n=rtclink::encodeBatteryStatus(status,buf,sizeof(buf));
  TEST_ASSERT_TRUE(parsePacket(parser,buf,n)==rtclink::ParseStatus::kFrame);
  TEST_ASSERT_TRUE(rtclink::decodeBatteryStatus(parser.frame(),decoded));
  TEST_ASSERT_FALSE(decoded.valid);
  TEST_ASSERT_EQUAL_UINT16(0,decoded.cellMv);
}
void testBatteryMalformedAndBadCrc() {
  uint8_t buf[rtclink::kMaxFrame];
  rtclink::FrameParser parser;
  rtclink::BatteryStatus decoded;
  const uint8_t badFlag[]={2,0,0};
  auto n=rtclink::encodeFrame(rtclink::Type::kBatteryStatus,badFlag,3,buf,sizeof(buf));
  TEST_ASSERT_TRUE(parsePacket(parser,buf,n)==rtclink::ParseStatus::kFrame);
  TEST_ASSERT_FALSE(rtclink::decodeBatteryStatus(parser.frame(),decoded));
  const uint8_t invalidNonzero[]={0,1,0};
  n=rtclink::encodeFrame(rtclink::Type::kBatteryStatus,invalidNonzero,3,buf,sizeof(buf));
  TEST_ASSERT_TRUE(parsePacket(parser,buf,n)==rtclink::ParseStatus::kFrame);
  TEST_ASSERT_FALSE(rtclink::decodeBatteryStatus(parser.frame(),decoded));
  n=rtclink::encodeRequestBattery(buf,sizeof(buf));
  buf[n-1]^=1;
  TEST_ASSERT_TRUE(parsePacket(parser,buf,n)==rtclink::ParseStatus::kCrcError);
  n=rtclink::encodePing(buf,sizeof(buf));
  TEST_ASSERT_TRUE(parsePacket(parser,buf,n)==rtclink::ParseStatus::kFrame);
}
rtcconsole::Command feed(rtcconsole::Parser& p, const char* line) {
  rtcconsole::Command result = {rtcconsole::Action::None, 0};
  for (; *line; ++line) result = p.push(static_cast<unsigned char>(*line));
  return result;
}
void testUsbRtcReadAndSet() {
  rtcconsole::Parser p;
  TEST_ASSERT_TRUE(feed(p, "!rtc\r").action == rtcconsole::Action::Read);
  TEST_ASSERT_TRUE(p.push('\n').action == rtcconsole::Action::None);
  auto cmd = feed(p, "!rtc set 1789482605\n");
  TEST_ASSERT_TRUE(cmd.action == rtcconsole::Action::Set);
  TEST_ASSERT_EQUAL_UINT32(1789482605u, cmd.epoch);
}
void testUsbRtcRejectsMalformedAndRecovers() {
  rtcconsole::Parser p;
  const char* invalid[] = {"!rtc set 0\n", "!rtc set 42949672960\n", "!rtc set -1789482605\n", "!rtc set 1789482605x\n", "!rtc set 1789482605 extra\n", "!rtc set \n", "!rtc set 99999999999999999999999999999999999999999\n", "other\n"};
  for (const char* command : invalid) {
    TEST_ASSERT_TRUE(feed(p, command).action == rtcconsole::Action::Invalid);
    TEST_ASSERT_TRUE(feed(p, "!rtc\n").action == rtcconsole::Action::Read);
  }
  feed(p, "!rtc set 1789482605");
  p.push(0);
  TEST_ASSERT_TRUE(p.push('\n').action == rtcconsole::Action::Invalid);
  TEST_ASSERT_TRUE(feed(p, "!rtc\n").action == rtcconsole::Action::Read);
}
void testUsbRtcPartialDoesNotExecute() {
  rtcconsole::Parser p;
  TEST_ASSERT_TRUE(feed(p, "!rtc set 1789482605").action == rtcconsole::Action::None);
  TEST_ASSERT_TRUE(p.push('\n').action == rtcconsole::Action::Set);
}
}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_TEST(testUsbRtcReadAndSet);
  RUN_TEST(testUsbRtcRejectsMalformedAndRecovers);
  RUN_TEST(testUsbRtcPartialDoesNotExecute);
  RUN_TEST(testBatteryRequestAndLegacyPing);
  RUN_TEST(testBatteryWireRoundTrip);
  RUN_TEST(testBatteryMalformedAndBadCrc);
  RUN_TEST(testBatteryMeasuredDividerAndMedian);
  RUN_TEST(testBatteryDisconnectedAndOutOfRange);
  RUN_TEST(testBatteryLowAndNominal);
  RUN_TEST(testCivilEpochRoundTrip);
  RUN_TEST(testEpochCivilRoundTrip);
  RUN_TEST(testEpochPlausibleBounds);
  RUN_TEST(testEpochPlausibleRejectsOutOfRange);
  RUN_TEST(testButtonDebounceSinglePress);
  RUN_TEST(testDebouncerNoEdgeBeforeWindow);
  RUN_TEST(testSwitchDebounceBothWays);
  RUN_TEST(testAdcMappingLow);
  RUN_TEST(testAdcMappingMid);
  RUN_TEST(testAdcMappingHigh);
  RUN_TEST(testAdcMappingClamped);
  RUN_TEST(testStepAndEndpoints);
  RUN_TEST(testUnexpectedFullScaleDropout);
  RUN_TEST(testReversalAndReportCadence);
  RUN_TEST(testOnePointBothWays);
  RUN_TEST(testNoiseAtRoundingBoundary);
  RUN_TEST(testSettledCorrectionLatches);
  RUN_TEST(testStartupStateNoFabricatedEdge);
  return UNITY_END();
}
