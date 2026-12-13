#pragma once

#include "SetupEdit.h"
#include "TimeService.h"
#include <WiFi.h>
#include <mbedtls/platform_util.h>

// Main loop only. STA belongs to the portal lease until the session closes.
class PortalWifi {
  using Result = setupportal::Result;
  setupportal::WifiEdit change_;
  bool starting_ = false;
  int before_ = -1;
  int connected_ = -1;
  uint32_t attempt_ = 0;
  uint8_t tries_ = 0;
  int trying_ = -1;

  void leaveStation() {
    if (WiFi.getMode() & WIFI_STA) WiFi.disconnect();
    WiFi.mode(WIFI_AP);
    connected_ = -1;
  }

  void finish(Result result) {
    mbedtls_platform_zeroize(&change_.candidate, sizeof(change_.candidate));
    change_.result = result;
    starting_ = false;
  }
  void publish(TimeService& clock, bool remove) {
    auto next = clock.profiles();
    const int removed = remove ? next.find(change_.candidate.ssid) : -1;
    const bool changed = remove ? next.remove(change_.candidate.ssid)
                                : next.put(change_.candidate, change_.edit);
    const bool saved = changed && clock.commitProfiles(next);
    mbedtls_platform_zeroize(&next, sizeof(next));
    if (saved && remove) {
      const int i = removed;
      if (before_ == i) before_ = -1;
      else if (before_ > i) --before_;
      if (connected_ == i) {
        leaveStation();
      } else if (connected_ > i) --connected_;
    }
    if (saved && !remove) connected_ = clock.profiles().preferred;
    if (!saved && !remove) leaveStation();
    finish(!saved ? Result::Storage : remove ? Result::Removed : Result::Saved);
  }

 public:
  bool testing() const { return change_.result == Result::Testing; }
  bool online() const { return connected_ >= 0 && WiFi.status() == WL_CONNECTED && uint32_t(WiFi.localIP()); }
  void resetAttempts() { tries_ = 0; trying_ = -1; }
  // The portal owns the radio. Never persist an opportunistic connection.
  bool exhausted(const TimeService& clock, uint32_t now) {
    const auto& list = clock.profiles();
    if (online()) return false;
    if (trying_ >= 0) {
      if (TimeService::associated(list.items[trying_])) {
        connected_ = trying_;
        return false;
      }
      if (now - attempt_ < 12000) return false;
      WiFi.disconnect();
    }
    if (tries_ >= list.count || !WiFi.mode(WIFI_AP_STA)) return true;
    trying_ = (list.preferred + tries_++) % list.count;
    const auto& item = list.items[trying_];
    WiFi.begin(item.ssid, item.password);
    attempt_ = now;
    return false;
  }
  char token[33]{};
  char json[1024]{};
  ~PortalWifi() { mbedtls_platform_zeroize(this, sizeof(*this)); }
  void renew() {
    uint8_t bytes[16];
    esp_fill_random(bytes, sizeof(bytes));
    for (unsigned i = 0; i < sizeof(bytes); ++i)
      snprintf(token + i*2, 3, "%02x", bytes[i]);
  }
  void begin(int previous) {
    before_ = previous;
    renew();
  }
  void submit(TimeService& clock, char* body) {
    if (change_.result == Result::Testing) return;
    renew();
    const Result result = change_.prepare(body, clock.profiles());
    if (result == Result::Removed) {
      publish(clock, true);
    } else if (result == Result::Testing) {
      // Drop the previous association before an edit of the same SSID.
      // Otherwise a stale GOT_IP could validate an untested password.
      leaveStation();
      if (WiFi.getMode() != WIFI_AP) { finish(Result::Failed); return; }
      change_.started = millis();
      change_.result = result;
      starting_ = true;
    } else finish(result);
  }
  void tick(TimeService& clock, uint32_t now) {
    if (connected_ >= 0 && WiFi.status() != WL_CONNECTED) connected_ = -1;
    if (change_.result != Result::Testing) return;
    if (now - change_.started >= 15000) {
      leaveStation();
      finish(Result::Failed);
    } else if (starting_) {
      // The STA_STOP event is asynchronous. Let the old netif settle.
      if (now - change_.started < 100 || WiFi.status() == WL_CONNECTED) return;
      starting_ = false;
      if (!WiFi.mode(WIFI_AP_STA)) {
        leaveStation();
        finish(Result::Failed);
        return;
      }
      WiFi.begin(change_.candidate.ssid, change_.candidate.password);
    } else if (TimeService::associated(change_.candidate)) {
      publish(clock, false);
    }
  }
  // Only public fields; never serialize a credential record or request body.
  void describe(const TimeService& clock) {
    const auto& list = clock.profiles();
    char* p = json + snprintf(json, sizeof(json),
        "{\"token\":\"%s\",\"result\":%u,\"before\":%d,\"connected\":%d,\"items\":[",
        token, unsigned(change_.result), before_, connected_);
    for (int i = 0; i < list.count; ++i) {
      const auto& item = list.items[i];
      if (i) *p++ = ',';
      *p++ = '[';
      *p++ = '"';
      for (const char* s = item.ssid; *s; ++s) {
        if (*s == '"' || *s == '\\') *p++ = '\\';
        *p++ = *s;
      }
      p += sprintf(p, "\",%u]", unsigned(item.hidden));
    }
    strcpy(p, "]}");
    static_assert(sizeof(json) >= 160 + wificonfig::kCapacity * (64+8), "SSID escaping");
  }
};
