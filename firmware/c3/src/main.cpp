// ESP32-C3 hardware coprocessor for the Mateja Clock CYD.
//
// The C3 has exactly one job: own the physical hardware the CYD cannot reach —
//   * DS1302 real-time clock (stored UTC, never a timezone)
//   * physical SNOOZE button
//   * battery voltage on GPIO0 (replaces removed ALARM switch)
//   * rear alarm-volume potentiometer
//   * reliable UART link to the CYD
//
// It is deliberately boring: no Wi-Fi, no Bluetooth, no internet, no audio,
// no UI, no timezone/priority logic. Every piece of product policy lives on
// the CYD. This firmware is an always-on poll loop (no light sleep): simple,
// deterministic, and independently resettable.
//
// Link protocol: binary and CRC-framed, shared verbatim with the CYD via the
// rtclink-common library (see RtclinkProtocol.h). Everything this side sends
// is a fixed small message; the only command it accepts is SET_RTC_TIME from
// the CYD's trusted NTP time.
//
// Link wiring (production, P1 route rejected — see docs/):
//   C3 TX GPIO21 -> CYD P3 RX GPIO35   (GPIO35 is input-only: perfect for UART RX)
//   CYD P3 TX GPIO22 -> C3 RX GPIO20
//   common GND
//
// USB CDC console logs are concise [C3] lines for diagnostics only. Debug text
// never shares the protocol UART.

#include <Arduino.h>
#include <RtcDS1302.h>
#include <ThreeWire.h>

#include <driver/uart.h>

#include "BatteryMeasurement.h"
#include "InputDebounce.h"
#include "RtcPolicy.h"
#include "RtclinkProtocol.h"
#include "VolumeFilter.h"

namespace {

// --- Pins -----------------------------------------------------------------

// DS1302 module (3-wire).
constexpr uint8_t kDsClk = 4;  // DS1302 SCLK (CLK)
constexpr uint8_t kDsIo = 5;   // DS1302 DAT (I/O)
constexpr uint8_t kDsCe = 6;   // DS1302 RST (CE)

// UART0 link to the CYD.
constexpr gpio_num_t kLinkTx = GPIO_NUM_21;
constexpr gpio_num_t kLinkRx = GPIO_NUM_20;
constexpr uint32_t kLinkBaud = 115200;

// Inputs (active-low, internal pull-up; pressed/closed = LOW).
constexpr uint8_t kBatteryPin = 0;  // ADC1_CH0, 21.75k series / 9.96k to GND
// The physical gate has been removed. Retain the old CYD protocol and leave
// software alarm enable/disable on the CYD; this is permission, not a trigger.
constexpr bool kLegacyAlarmAllowed = true;
constexpr uint32_t kBatteryReportMs = 1000;
constexpr uint8_t kButtonPin = 3;   // SNOOZE momentary button -> GND
constexpr uint32_t kDebounceMs = 40;

// Potentiometer (wiper on GPIO1 ADC1_CH1, ends to 3V3/GND).
constexpr uint8_t kPotPin = 1;

// --- State ----------------------------------------------------------------

ThreeWire dsWire(kDsIo, kDsClk, kDsCe);  // (I/O, SCLK, CE)
RtcDS1302<ThreeWire> rtc(dsWire);

Debouncer buttonDebouncer;
VolumeFilter volumeFilter;

rtclink::FrameParser linkParser;

uint32_t lastPotSampleAtMs = 0;
uint32_t lastBatteryAtMs = 0;
battery::Reading latestBattery = {0, 0, false};

bool rtcValid = false;
uint32_t rtcEpoch = 0;

// --- UART link ------------------------------------------------------------

void sendFrame(const uint8_t* data, uint8_t length) {
  if (length == 0 || data == nullptr) {
    return;
  }
  Serial0.write(data, length);
}

void sendRtcTime() {
  uint8_t out[rtclink::kMaxFrame];
  const uint8_t n = rtclink::encodeRtcTime(rtcEpoch, out, sizeof(out));
  sendFrame(out, n);
}

void sendRtcInvalid() {
  uint8_t out[rtclink::kMaxFrame];
  const uint8_t n = rtclink::encodeRtcInvalid(out, sizeof(out));
  sendFrame(out, n);
}

void sendRtcState() {
  if (rtcValid) {
    sendRtcTime();
  } else {
    sendRtcInvalid();
  }
}

void sendAlarmSwitch(bool on) {
  uint8_t out[rtclink::kMaxFrame];
  const uint8_t n = rtclink::encodeAlarmSwitch(on, out, sizeof(out));
  sendFrame(out, n);
}

void sendVolume(uint8_t volume) {
  uint8_t out[rtclink::kMaxFrame];
  const uint8_t n = rtclink::encodeVolumeChanged(volume, out, sizeof(out));
  sendFrame(out, n);
}

void sendSnooze() {
  uint8_t out[rtclink::kMaxFrame];
  const uint8_t n = rtclink::encodeSnoozePressed(out, sizeof(out));
  sendFrame(out, n);
}

void sendPong() {
  uint8_t out[rtclink::kMaxFrame];
  const uint8_t n = rtclink::encodePong(out, sizeof(out));
  sendFrame(out, n);
}

void sendStatus() {
  rtclink::Status status;
  status.protocolVersion = rtclink::kProtocolVersion;
  status.rtcValid = rtcValid;
  status.rtcEpoch = rtcEpoch;
  status.alarmSwitchOn = kLegacyAlarmAllowed;
  status.volume = volumeFilter.volume();
  status.uptimeSeconds = static_cast<uint32_t>(millis() / 1000);
  uint8_t out[rtclink::kMaxFrame];
  const uint8_t n = rtclink::encodeStatus(status, out, sizeof(out));
  sendFrame(out, n);
}

void sendBatteryStatus() {
  rtclink::BatteryStatus status;
  status.valid = latestBattery.valid;
  status.cellMv = latestBattery.valid ? latestBattery.batteryMv : 0;
  uint8_t out[rtclink::kMaxFrame];
  const uint8_t n = rtclink::encodeBatteryStatus(status, out, sizeof(out));
  sendFrame(out, n);
}

void sendSetRtcResult(uint8_t result) {
  uint8_t out[rtclink::kMaxFrame];
  const uint8_t n = rtclink::encodeSetRtcResult(result, out, sizeof(out));
  sendFrame(out, n);
}

// --- RTC ------------------------------------------------------------------

void refreshRtcState() {
  const RtcDateTime dt = rtc.GetDateTime();
  const auto epoch =
      static_cast<std::int64_t>(rtcpolicy::civilToEpoch(
          static_cast<int>(dt.Year()), static_cast<int>(dt.Month()),
          static_cast<int>(dt.Day()), static_cast<int>(dt.Hour()),
          static_cast<int>(dt.Minute()), static_cast<int>(dt.Second())));
  if (dt.IsValid() && epoch >= 0 &&
      rtcpolicy::epochPlausible(static_cast<uint32_t>(epoch))) {
    rtcValid = true;
    rtcEpoch = static_cast<uint32_t>(epoch);
  } else {
    rtcValid = false;
    rtcEpoch = 0;
  }
}

// Applies a CYD-supplied trusted UTC epoch to the DS1302 and verifies the
// read-back, per the SET_RTC_TIME contract.
void applySetRtcTime(uint32_t epoch) {
  if (!rtcpolicy::epochPlausible(epoch)) {
    Serial.println("[C3] rtc invalid epoch");
    sendSetRtcResult(rtclink::kSetRtcInvalidEpoch);
    return;
  }

  int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
  rtcpolicy::epochToCivil(epoch, year, month, day, hour, minute, second);
  const RtcDateTime target(static_cast<uint16_t>(year),
                           static_cast<uint8_t>(month),
                           static_cast<uint8_t>(day),
                           static_cast<uint8_t>(hour),
                           static_cast<uint8_t>(minute),
                           static_cast<uint8_t>(second));

  rtc.SetDateTime(target);

  // Read back and confirm the value stuck (verifies write + BCD integrity).
  const RtcDateTime back = rtc.GetDateTime();
  const auto backEpoch = rtcpolicy::civilToEpoch(
      static_cast<int>(back.Year()), static_cast<int>(back.Month()),
      static_cast<int>(back.Day()), static_cast<int>(back.Hour()),
      static_cast<int>(back.Minute()), static_cast<int>(back.Second()));
  if (backEpoch != static_cast<std::int64_t>(epoch)) {
    Serial.println("[C3] rtc updated but read-back mismatch");
    sendSetRtcResult(rtclink::kSetRtcVerifyMismatch);
    return;
  }

  rtcValid = true;
  rtcEpoch = epoch;
  Serial.printf("[C3] rtc updated epoch=%lu\n", static_cast<unsigned long>(epoch));
  sendSetRtcResult(rtclink::kSetRtcOk);
}

void serialPrintlnMalformed() {
  Serial.println("[C3] uart malformed frame");
}

void handleLinkFrame(const rtclink::Frame& frame) {
  switch (frame.type) {
    case rtclink::Type::kPing:
      Serial.println("[C3] rx ping");
      sendPong();
      Serial.println("[C3] tx pong");
      break;
    case rtclink::Type::kRequestStatus:
      Serial.println("[C3] rx request_status");
      refreshRtcState();
      sendStatus();
      break;
    case rtclink::Type::kRequestBattery:
      if (frame.length == 0) sendBatteryStatus();
      else serialPrintlnMalformed();
      break;
    case rtclink::Type::kSetRtcTime: {
      uint32_t epoch = 0;
      if (!rtclink::decodeSetRtcTime(frame, epoch)) {
        serialPrintlnMalformed();
        sendSetRtcResult(rtclink::kSetRtcInvalidEpoch);
        break;
      }
      Serial.printf("[C3] rx set_rtc_time epoch=%lu\n",
                    static_cast<unsigned long>(epoch));
      applySetRtcTime(epoch);
      break;
    }
    default:
      break;  // C3 -> CYD messages are never valid here; ignore.
  }
}

void pumpLink() {
  while (Serial0.available() > 0) {
    const uint8_t byte = static_cast<uint8_t>(Serial0.read());
    const rtclink::ParseStatus status = linkParser.push(byte);
    switch (status) {
      case rtclink::ParseStatus::kFrame:
        handleLinkFrame(linkParser.frame());
        break;
      case rtclink::ParseStatus::kCrcError:
        Serial.println("[C3] uart crc error");
        break;
      case rtclink::ParseStatus::kVersionMismatch:
        Serial.println("[C3] protocol mismatch");
        break;
      case rtclink::ParseStatus::kMaxFrameExceeded:
        Serial.println("[C3] uart frame too long");
        break;
      case rtclink::ParseStatus::kUnknownType:
        Serial.println("[C3] uart unknown type");
        break;
      case rtclink::ParseStatus::kIncomplete:
        break;
    }
  }
}

// --- Inputs ---------------------------------------------------------------

// Calibrated millivolt reads, median of five, low duty cycle. Explicitly
// separate from the GPIO1 raw ADC potentiometer pipeline. USB console only in
// this revision plus opt-in UART response to REQUEST_BATTERY. No unsolicited
// battery frames, so legacy CYD firmware sees exactly its existing messages.
void updateBattery() {
  const uint32_t now = millis();
  if (now - lastBatteryAtMs < kBatteryReportMs) return;
  lastBatteryAtMs = now;
  uint16_t samples[battery::kSampleCount];
  for (uint8_t i = 0; i < battery::kSampleCount; ++i) {
    samples[i] = static_cast<uint16_t>(analogReadMilliVolts(kBatteryPin));
  }
  const auto reading = battery::evaluate(samples);
  latestBattery = reading;
  if (Serial.availableForWrite() >= 60) {
    Serial.printf("[C3] BAT adc=%u mV battery=%u mV valid=%u\n",
                  unsigned(reading.adcMv), unsigned(reading.batteryMv),
                  unsigned(reading.valid));
  }
}

void updateButton() {
  const bool pressed = digitalRead(kButtonPin) == LOW;
  if (buttonDebouncer.sample(pressed, millis(), kDebounceMs)) {
    if (buttonDebouncer.risingEdge()) {
      Serial.println("[C3] snooze");
      sendSnooze();
    }
  }
}

void updatePot() {
  const uint32_t nowMs = millis();
  if (nowMs - lastPotSampleAtMs < VolumeFilter::kSampleMs) {
    return;
  }
  lastPotSampleAtMs = nowMs;

  const uint16_t raw = analogRead(kPotPin);
  if (volumeFilter.sample(raw, nowMs)) {
    sendVolume(volumeFilter.volume());
    if (Serial.availableForWrite() >= 24) {
      Serial.printf("[C3] volume=%u\n", volumeFilter.volume());
    }
  }
}

}  // namespace

void setup() {
  Serial.begin(kLinkBaud);  // USB CDC debug console

  // Dedicated UART0 for the CYD link (never mixed with debug logs).
  // TX = GPIO21 -> CYD GPIO35 RX, RX = GPIO20 <- CYD GPIO22 TX.
  Serial0.begin(kLinkBaud, SERIAL_8N1, kLinkRx, kLinkTx);

  pinMode(kBatteryPin, INPUT); // No pull-up/down: external divider only.
  analogSetPinAttenuation(kBatteryPin, ADC_11db);
  pinMode(kButtonPin, INPUT_PULLUP);

  Serial.printf("[C3] boot protocol=%u\n", rtclink::kProtocolVersion);
  Serial.printf("[C3] uart tx=%d rx=%d\n", kLinkTx, kLinkRx);

  const auto bootMs = millis();
  buttonDebouncer.begin(digitalRead(kButtonPin) == LOW, bootMs);

  rtc.Begin();
  if (rtc.GetIsWriteProtected()) {
    Serial.println("[C3] rtc write-protect cleared");
    rtc.SetIsWriteProtected(false);
  }
  if (!rtc.GetIsRunning()) {
    Serial.println("[C3] rtc oscillator started");
    rtc.SetIsRunning(true);
  }

  refreshRtcState();
  if (rtcValid) {
    Serial.printf("[C3] rtc valid epoch=%lu\n",
                  static_cast<unsigned long>(rtcEpoch));
  } else {
    Serial.println("[C3] rtc invalid");
  }

  // Legacy CYD compatibility: physical hardware gate removed; use software alarm settings.
  sendRtcState();  // RTC_TIME or RTC_INVALID
  sendAlarmSwitch(kLegacyAlarmAllowed);
  // Prime both filter stages with a median, not a potentially noisy first read.
  const uint16_t a = analogRead(kPotPin);
  const uint16_t b = analogRead(kPotPin);
  const uint16_t c = analogRead(kPotPin);
  lastPotSampleAtMs = millis();
  volumeFilter = VolumeFilter(VolumeFilter::median(a, b, c), lastPotSampleAtMs);
  sendVolume(volumeFilter.volume());
  Serial.println("[C3] GPIO0 battery ADC, UART request/response, software alarm control");
  Serial.printf("[C3] volume=%u\n", volumeFilter.volume());

  Serial.println("[C3] ready");
}

void loop() {
  pumpLink();
  updateBattery();
  updateButton();
  updatePot();
}
