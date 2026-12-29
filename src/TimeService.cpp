#include "TimeService.h"
#include "DiagnosticLog.h"

#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_sntp.h>
#include <atomic>
#include <time.h>

#include <utility>

#include "DeviceStore.h"
#include "MessageLogic.h"

namespace {

constexpr char kTimezone[] = "CET-1CEST,M3.5.0,M10.5.0/3";
constexpr char kNtpPrimary[] = "pool.ntp.org";
constexpr char kNtpSecondary[] = "time.cloudflare.com";
constexpr uint32_t kConnectTimeoutMs = 15000;
constexpr uint32_t kReconnectIntervalMs = 60000;
constexpr time_t kMinimumValidEpoch = 1735689600;
// SNTP callback executes on the TCP/IP task. Keep the durable in-boot proof
// separate from Wi-Fi association and an arbitrary plausible system epoch.
std::atomic<bool> ntpSynchronized{false};
void onNtpSync(struct timeval* tv) {
  if (tv && tv->tv_sec >= kMinimumValidEpoch)
    ntpSynchronized.store(true, std::memory_order_release);
}


}  // namespace

void TimeService::begin(bool offline) {
  setenv("TZ", kTimezone, 1);
  tzset();
  if (offline) return;
  sntp_set_time_sync_notification_cb(onNtpSync);
  loaded_ = storage::loadWifi(profiles_);
  Serial.printf("[WIFI] profiles=%u loaded=%u\n", profiles_.count, loaded_);
  resumeStation();
}

bool TimeService::commitProfiles(const wificonfig::Profiles& next) {
  if (!loaded_ || !storage::saveWifi(next)) return false;
  profiles_ = next;
  return true;
}

bool TimeService::associated(const wificonfig::Profile& profile) {
  wifi_ap_record_t info{};
  return WiFi.status() == WL_CONNECTED && uint32_t(WiFi.localIP()) &&
         esp_wifi_sta_get_ap_info(&info) == ESP_OK &&
         !strcmp(reinterpret_cast<const char*>(info.ssid), profile.ssid) &&
         (profile.password[0] ? info.authmode >= WIFI_AUTH_WPA2_PSK
                              : info.authmode == WIFI_AUTH_OPEN);
}

void TimeService::updateStation(bool alarm) {
  if (radioOff_ || !profiles_.count) return;
  const uint32_t elapsed = millis() - connectionStartedAt_;
  if (station_ == Station::Online) {
    if (WiFi.status() == WL_CONNECTED) return;
    ntpConfigured_ = false;
    station_ = Station::Next;
    round_ = {};
  }
  if (alarm) {
    if (station_ == Station::Scanning) {
      esp_wifi_scan_stop();
      WiFi.scanDelete();
    }
    if (station_ == Station::Connecting) WiFi.disconnect();
    round_ = {};
    station_ = Station::Next;
    return;
  }
  if (station_ == Station::Connecting) {
    if (associated(profiles_.items[attempt_])) {
      station_ = Station::Online;
      if (profiles_.preferred != attempt_) {
        profiles_.preferred = attempt_;
        if (!storage::saveWifi(profiles_)) Serial.println("[WIFI] preference volatile");
      }
      return;
    }
    if (elapsed < kConnectTimeoutMs) return;
    WiFi.disconnect();
    station_ = Station::Next;
    if (attempt_ == profiles_.preferred && profiles_.count > 1 &&
        WiFi.scanNetworks(true, true, false, 180) == WIFI_SCAN_RUNNING) {
      station_ = Station::Scanning;
    }
    return;
  }
  if (station_ == Station::Scanning) {
    const int count = WiFi.scanComplete();
    if (count == WIFI_SCAN_RUNNING) return;
    for (int i = 0; i < count && i < 255; ++i)
      round_.observe(profiles_, WiFi.SSID(i).c_str(), WiFi.RSSI(i));
    WiFi.scanDelete();
    station_ = Station::Next;
  }
  if (station_ == Station::Backoff) {
    if (elapsed < kReconnectIntervalMs) return;
    round_ = {};
  }
  connectionStartedAt_ = millis();
  attempt_ = round_.next(profiles_);
  if (attempt_ < 0) {
    station_ = Station::Backoff;
    return;
  }
  const auto& item = profiles_.items[attempt_];
  WiFi.begin(item.ssid, item.password);
  station_ = Station::Connecting;
}

void TimeService::suspendStation() {
  radioOff_ = true;
  if (station_ == Station::Scanning) {
    esp_wifi_scan_stop();
    WiFi.scanDelete();
  }
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
}

void TimeService::resumeStation() {
  radioOff_ = false;
  ntpConfigured_ = false;
  station_ = Station::Next;
  round_ = {};
  if (!profiles_.count) return;
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
}

void TimeService::setRadioOff(bool off) {
  if (radioOff_ == off) {
    DIAG_PRINTF("[TIME] Wi-Fi radio already %s\n", off ? "off" : "on");
    return;
  }
  if (off) {
    suspendStation();
    WiFi.disconnect(true);
    DIAG_PRINTLN("[TIME] Wi-Fi radio forced off (dev)");
    return;
  }
  resumeStation();
  DIAG_PRINTLN("[TIME] Wi-Fi radio restored (dev)");
}

bool TimeService::update() {
  if (wifiConnected() && !ntpConfigured_) {
    configTzTime(kTimezone, kNtpPrimary, kNtpSecondary);
    ntpConfigured_ = true;
    DIAG_PRINTF("[TIME] Wi-Fi connected rssi=%d; NTP configured\n",
                  WiFi.RSSI());
  }

  const time_t systemNow = time(nullptr);
  const std::int64_t fallback =
      fallbackProvider_ ? fallbackProvider_() : 0;
  const auto oldSource = source_;
  source_ = timesource::select(systemNow, kMinimumValidEpoch,
                               ntpSynchronized.load(std::memory_order_acquire),
                               fallback > 0, fallback);
  const time_t now = static_cast<time_t>(
      timesource::resolveEpoch(source_, systemNow, fallback));
  if (source_ == timesource::Source::kInvalid) {
    if (!snapshot_.valid) {
      return false;
    }
    snapshot_ = Snapshot{};
    displayedMinute_ = 0;
    return true;
  }

  struct tm localTime {};
  localtime_r(&now, &localTime);
  const time_t minute = now / 60;
  snapshot_.epochSeconds = now;
  if (snapshot_.valid && minute == displayedMinute_ && oldSource == source_) {
    return false;
  }

  snapshot_.valid = true;
  snapshot_.year = localTime.tm_year + 1900;
  snapshot_.yearDay = localTime.tm_yday;
  snapshot_.hour = localTime.tm_hour;
  snapshot_.minute = localTime.tm_min;
  snapshot_.day = localTime.tm_mday;
  snapshot_.weekday = localTime.tm_wday;
  snapshot_.month = localTime.tm_mon;
  displayedMinute_ = minute;
  DIAG_PRINTF(
      "[TIME] local=%02d:%02d day=%d weekday=%d month=%d source=%s\n",
      snapshot_.hour, snapshot_.minute, snapshot_.day, snapshot_.weekday,
      snapshot_.month,
      source_ == timesource::Source::kNtp ? "ntp"
      : source_ == timesource::Source::kRtc ? "ds1302"
                                           : "invalid");
  return true;
}

bool TimeService::wifiConnected() const {
  return !radioOff_ && station_ == Station::Online && WiFi.status() == WL_CONNECTED;
}

std::int32_t TimeService::utcOffsetSeconds() const {
  if (!snapshot_.valid) {
    return 0;
  }
  const std::int64_t localFloor =
      messagelogic::daysFromCivil(snapshot_.year, snapshot_.month+1,
                                  snapshot_.day) *
          86400 +
      static_cast<std::int64_t>(snapshot_.hour) * 3600 +
      static_cast<std::int64_t>(snapshot_.minute) * 60;
  const std::int64_t utcFloor =
      (snapshot_.epochSeconds / 60) * 60;
  return static_cast<std::int32_t>(localFloor - utcFloor);
}

void TimeService::printStatus() const {
  Serial.printf(
      "[TIME_STATUS] wifi=%s ntp=%s valid=%s source=%s time=%02d:%02d ntp_verified=%s\n",
      wifiConnected() ? "connected" : "offline",
      ntpConfigured_ ? "configured" : "not_configured",
      snapshot_.valid ? "yes" : "no",
      source_ == timesource::Source::kNtp ? "ntp"
      : source_ == timesource::Source::kRtc ? "ds1302"
                                           : "none",
      snapshot_.hour, snapshot_.minute,
      ntpSynchronized.load(std::memory_order_acquire) ? "yes" : "no");
}

void TimeService::setFallbackEpochProvider(EpochProvider provider) {
  fallbackProvider_ = std::move(provider);
}

void TimeService::clearFallbackEpochProvider() {
  fallbackProvider_ = nullptr;
}
