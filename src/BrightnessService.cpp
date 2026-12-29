#include "BrightnessService.h"
#include "DiagnosticLog.h"

#include "hardware_pins.h"

void BrightnessService::begin(uint8_t initialBrightness) {
  pinMode(pins::kLightSensor, INPUT);
  ledcSetup(kPwmChannel, 5000, 8);
  ledcAttachPin(pins::kBacklight, kPwmChannel);
  set(initialBrightness);
}

void BrightnessService::update() {
  const uint32_t now = millis();
  if (hasAmbientSample_ && now - lastSampleAt_ < 1000) {
    return;
  }
  const uint16_t sample = analogRead(pins::kLightSensor);
  ambientRaw_ = hasAmbientSample_
                    ? static_cast<uint16_t>((ambientRaw_ * 7UL + sample) / 8)
                    : sample;
  hasAmbientSample_ = true;
  lastSampleAt_ = now;
}

void BrightnessService::set(uint8_t brightness) {
  brightness_ = brightness;
  if (!screenBlanked_) {
    ledcWrite(kPwmChannel, effectiveValue());
  }
}

void BrightnessService::blankScreen() {
  batteryBlanked_ = false;
  screenBlanked_ = true;
  ledcWrite(kPwmChannel, 0);
}

void BrightnessService::wakeScreen() {
  batteryBlanked_ = false;
  screenBlanked_ = false;
  ledcWrite(kPwmChannel, effectiveValue());
}

void BrightnessService::setPowerPercent(uint8_t percent) {
  if(percent>100)percent=100;
  if(powerPercent_==percent)return;
  powerPercent_=percent;
  if(!screenBlanked_)ledcWrite(kPwmChannel,effectiveValue());
}

void BrightnessService::blankForBattery(){
  if(screenBlanked_)return; // manual blank always wins
  batteryBlanked_=true;screenBlanked_=true;ledcWrite(kPwmChannel,0);
}

void BrightnessService::printStatus() const {
  DIAG_PRINTF("[BRIGHTNESS] value=%u ambient_raw=%u blanked=%s\n",
                static_cast<unsigned>(brightness_),
                static_cast<unsigned>(ambientRaw_),
                screenBlanked_ ? "yes" : "no");
}
