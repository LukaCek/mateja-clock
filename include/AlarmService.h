#pragma once

#include <Arduino.h>

#include "AlarmLogic.h"
#include "StatusProviders.h"
#include "TimeService.h"

class AlarmService final : public AlarmStatusProvider {
 public:
  void begin(bool sdMounted);

  const alarmclock::AlarmConfig& config() const;
  alarmclock::AlarmState state() const;
  alarmclock::AlarmOrigin origin() const;
  std::int64_t activeOccurrenceKey() const;
  home::AlarmStatus status() const override;
  bool snoozeActive() const override;

  bool update(const TimeService::Snapshot& snapshot);
  bool applyConfig(const alarmclock::AlarmConfig& config);
#if defined(MATEJA_RTC_SCHEDULE_DIAGNOSTIC)
  bool setRamTestSchedule(const alarmclock::AlarmConfig& config);
#endif
#if defined(MATEJA_GRACE_DIAGNOSTIC)
  bool removeTestSettings();
#endif
  bool setEnabled(bool enabled);
  bool setTime(uint8_t hour, uint8_t minute);
  bool setDays(uint8_t daysMask);
  bool setSnoozeMinutes(uint8_t snoozeMinutes);
  bool setVolume(uint8_t volume);

  void testRing(const TimeService::Snapshot& snapshot);
  bool snooze(const TimeService::Snapshot& snapshot);
  bool stop(const TimeService::Snapshot& snapshot);
  void setHardwareAllowed(bool allowed);
  bool hardwareAllowed() const;
  std::int64_t handledOccurrence() const;
  bool resetHandledDay();
  void printStatus() const;

 private:
  static alarmclock::ClockSample clockSample(
      const TimeService::Snapshot& snapshot);
  bool load(const char* path, alarmclock::AlarmConfig& config,
             int64_t& lastHandledOccurrenceKey) const;
  bool save(const alarmclock::AlarmConfig& config,
            int64_t lastHandledOccurrenceKey) const;
  bool ensureConfigDirectory() const;
  bool persistHandledOccurrenceKey() const;

  alarmclock::AlarmEngine engine_;
  alarmclock::ClockSample lastClock_;
  bool sdMounted_ = false;
#if defined(MATEJA_RTC_SCHEDULE_DIAGNOSTIC)
  bool ramTestSchedule_ = false;
#endif
  bool invalidTimeLogged_ = false;
  int64_t lastEvalMinuteKey_ = -1;
  alarmclock::AlarmState lastEvalState_ = alarmclock::AlarmState::Armed;
  bool lastEvalHardwareAllowed_ = true;
  int64_t lastEvalHandledOccurrenceKey_ = 0;
  bool evalStateKnown_ = false;
};
