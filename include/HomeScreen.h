#pragma once

#include <Adafruit_GFX.h>
#include <Arduino.h>
#include <U8g2_for_Adafruit_GFX.h>

#include "PhotoService.h"
#include "StatusProviders.h"
#include "TimeService.h"

class HomeScreen {
 public:
  HomeScreen(Adafruit_GFX& display, U8G2_FOR_ADAFRUIT_GFX& text,
             PhotoService& photos, TimeService& time,
             const MessageStatusProvider& messages,
             const AlarmStatusProvider& alarm);

  void setPhotoStartResult(PhotoService::StartResult result);
  bool showInitial();
  bool refresh();
  bool nextPhoto();
  bool previousPhoto();
  bool randomPhoto();
  void showLibraryError();
  void refreshAlarm();
  void setBatteryPercent(int percent) { batteryPercent_ = (percent >= 0 && percent <= 100) ? percent : -1; }
  void refreshBatteryIndicator();
  void flashMessagesControl();
  void flashAlarmControl();
  bool wifiIndicatorChanged() const { return wifiOffline_ == time_.wifiConnected(); }
  uint32_t renderRevision() const { return renderRevision_; }
  uint32_t lastRenderMs() const { return lastRenderMs_; }

 private:
  bool finishPhotoRender(bool photoRendered, const char* reason);
  void drawFallback(const char* message, const char* detail = nullptr);
  void drawOverlay();
  void drawHeart();
  void drawWifiWarning();
  void drawMessages(bool pressed = false);
  void drawBatteryIndicator();
  void drawAlarm(bool pressed = false);
  void drawSnoozeIndicator();

  Adafruit_GFX& display_;
  U8G2_FOR_ADAFRUIT_GFX& text_;
  PhotoService& photos_;
  TimeService& time_;
  const MessageStatusProvider& messages_;
  const AlarmStatusProvider& alarm_;
  PhotoService::StartResult startResult_ =
      PhotoService::StartResult::kInvalidManifest;
  uint32_t lastRenderMs_ = 0;
  uint32_t renderRevision_ = 0;
  bool wifiOffline_ = false;
  int batteryPercent_ = -1;
  int drawnBatteryPercent_ = -2;
};
