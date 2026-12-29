#pragma once

#include "SetupPolicy.h"
#include <Adafruit_GFX.h>
#include <U8g2_for_Adafruit_GFX.h>

class TimeService;

class SetupPortal {
 public:
  void menu(Adafruit_GFX& display, U8G2_FOR_ADAFRUIT_GFX& text, bool busy, int batteryPercent);
  void updateBattery(Adafruit_GFX& display, U8G2_FOR_ADAFRUIT_GFX& text, int batteryPercent);
  void updateClockStatus(Adafruit_GFX& display, U8G2_FOR_ADAFRUIT_GFX& text, bool timeValid, bool rtcValid);
  bool request(bool ota, bool alarm, bool restart = false);
  void printStatus() const;
  void printCredentials() const;
  bool active() const { return session_.state != setupportal::Step::Idle; }
  bool stationRestored() const { return !active() && !resume_; }
  void cancel() { cancel_ = true; userClose_ = false; }
  void closeByUser() { if (active()) { cancel_ = true; userClose_ = true; } }
  void preempt();
  bool takeAnniversaryPreview(){const bool ready=anniversaryPreviewReady_;anniversaryPreviewReady_=false;return ready;}
  // Returns true once on ordinary closure, for the caller to redraw Home.
  bool update(bool ready, bool alarm, TimeService& clock, uint16_t photos,
              Adafruit_GFX& display, U8G2_FOR_ADAFRUIT_GFX& text);
 private:
  struct Server;
  Server* server_ = nullptr;
  setupportal::Session session_;
  bool cancel_ = false, userClose_ = false, resume_ = false;
  bool anniversaryPreviewReady_=false;
  uint32_t stoppedAt_ = 0;
  uint32_t lastSeconds_ = 0;
  int drawnBatteryPercent_ = -2;
  int drawnClockState_ = -1;
  void stop();
};
