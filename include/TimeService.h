#pragma once

#include <Arduino.h>

#include <cstdint>
#include <ctime>
#include <functional>

#include "TimeSource.h"
#include "WifiConfig.h"

class TimeService {
 public:
  struct Snapshot {
    bool valid = false;
    time_t epochSeconds = 0;
    int year = 0;
    int yearDay = 0;
    int hour = 0;
    int minute = 0;
    int day = 0;
    int weekday = 0;
    int month = 0;
  };

  // Supplies a UTC epoch when the system/NTP clock is still unavailable
  // (e.g. the C3 DS1302 coprocessor after a fresh boot without Wi-Fi).
  using EpochProvider = std::function<std::int64_t()>;

  void begin(bool offline = false);
  void updateStation(bool alarm);
  const wificonfig::Profiles& profiles() const { return profiles_; }
  bool commitProfiles(const wificonfig::Profiles&);
  static bool associated(const wificonfig::Profile&);
  // Returns true when Home-visible time state changed.
  bool update();
  const Snapshot& snapshot() const { return snapshot_; }
  bool wifiConnected() const;
  void suspendStation();
  void resumeStation();
  // Local clock offset relative to UTC, in seconds (used for the message
  // time labels). 0 while the time is not valid.
  std::int32_t utcOffsetSeconds() const;
  // Which source is authoritative right now.
  timesource::Source source() const { return source_; }
  void printStatus() const;

  void setFallbackEpochProvider(EpochProvider provider);
  void clearFallbackEpochProvider();
  // Dev-only: force the Wi-Fi radio off/on without a reboot (acceptance
  // matrix A4: alarm must ring correctly while Wi-Fi/Immich is unavailable).
  void setRadioOff(bool off);

 private:
  enum class Station { Next, Connecting, Scanning, Backoff, Online };
  Station station_ = Station::Next;
  wificonfig::Profiles profiles_;
  wificonfig::Round round_;
  int attempt_ = -1;
  bool loaded_ = false;
  Snapshot snapshot_;
  EpochProvider fallbackProvider_;
  timesource::Source source_ = timesource::Source::kInvalid;
  uint32_t connectionStartedAt_ = 0;
  time_t displayedMinute_ = 0;
  bool ntpConfigured_ = false;
  bool radioOff_ = false;
};
