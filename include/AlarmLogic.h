#pragma once

#include <cstddef>
#include <cstdint>

namespace alarmclock {

struct AlarmConfig {
  AlarmConfig();
  AlarmConfig(bool softwareEnabledValue, std::uint8_t hourValue,
              std::uint8_t minuteValue, std::uint8_t daysMaskValue,
              std::uint8_t snoozeMinutesValue, std::uint8_t volumeValue);

  bool softwareEnabled;
  std::uint8_t hour;
  std::uint8_t minute;
  std::uint8_t daysMask;
  std::uint8_t snoozeMinutes;
  std::uint8_t volume;
};

bool validateAlarmConfig(const AlarmConfig& config);
bool serializeSettingsJson(const AlarmConfig& config,
                            std::int64_t lastHandledOccurrenceKey, char* output,
                            std::size_t size);
bool parseSettingsJson(const char* input, AlarmConfig& config,
                       std::int64_t& lastHandledOccurrenceKey,
                       bool requireOccurrence = false);

enum class AlarmState {
  Armed,
  Ringing,
  Snoozed,
};

enum class AlarmOrigin {
  None,
  Scheduled,
  Test,
};

struct ClockSample {
  ClockSample();
  ClockSample(bool validValue, std::int64_t epochSecondsValue,
              int localYearValue, int localYdayValue, int tmWdayValue,
                            int localMonthValue, int localDayValue, int hourValue,
              int minuteValue, std::uint64_t monotonicMsValue = 0);

  bool valid;
  std::int64_t epochSeconds;
  int localYear;
  int localYday;
  int tmWday;
  int localMonth;
  int localDay;
  int hour;
  int minute;
  std::uint64_t monotonicMs;
};

constexpr std::int64_t kMissedAlarmGraceSeconds = 600;

int nextEligibleDaysOffset(int tmWday, std::uint8_t daysMask);
std::int64_t makeOccurrenceKey(int localYear, int localMonth, int localDay,
                               int hour, int minute);

// Maintenance admission uses elapsed time to the same actual civil occurrence
// as AlarmEngine, not naïve wall-clock minute arithmetic. Cache is minute keyed
// (grace intentionally conservatively covers the full last minute).
constexpr int kNoScheduledAlarmMinutes = 7 * 24 * 60;
class MaintenanceAlarmGuard {
 public:
  int minutesUntil(const ClockSample& now, const AlarmConfig& config,
                   bool hardwareAllowed, std::int64_t handledOccurrenceKey);
 private:
  std::int64_t minute_=-1,handled_=-1;
  int result_=0;
  AlarmConfig config_{};
};
class AlarmEngine {
 public:
  AlarmEngine();
  explicit AlarmEngine(const AlarmConfig& config);

  const AlarmConfig& config() const;
  bool setConfig(const AlarmConfig& config);
  void suppressOverdueConfigChange(const AlarmConfig& previous,
                                  const ClockSample& sample);
  bool hardwareAllowed() const;
  void setHardwareAllowed(bool allowed);
  AlarmState state() const;
  AlarmOrigin origin() const;
  std::int64_t activeOccurrenceKey() const;
  std::int64_t lastHandledOccurrenceKey() const;
  void restoreLastHandledOccurrenceKey(std::int64_t occurrenceKey);
  std::uint64_t snoozeDeadlineMs() const;
  std::int64_t eligibleOccurrence(const ClockSample& sample);

  bool update(const ClockSample& sample);
  bool snooze(const ClockSample& sample);
  bool stop(const ClockSample& sample);
  void testRing(const ClockSample& sample);

 private:
  void findOccurrence(std::int64_t epochMinute);
  AlarmConfig config_;
  bool hardwareAllowed_;
  AlarmState state_;
  AlarmOrigin origin_;
  std::int64_t activeOccurrenceKey_;
  std::int64_t lastHandledOccurrenceKey_;
  std::uint64_t snoozeDeadlineMs_ = 0;
  std::int64_t occurrenceSearchMinute_ = -1;
  std::int64_t candidateKey_ = 0;
  std::int64_t candidateEpoch_ = 0;
};

enum class AlarmSerialCommandType {
  Invalid,
  Status,
  Enable,
  Disable,
  SetTime,
  SetDays,
  Test,
  Snooze,
  Stop,
  ResetHandledDay,
  SetSnoozeMinutes,
};

struct AlarmSerialCommand {
  AlarmSerialCommand();

  AlarmSerialCommandType type;
  std::uint8_t hour;
  std::uint8_t minute;
  std::uint8_t daysMask;
  std::uint8_t snoozeMinutes;
};

AlarmSerialCommand parseAlarmSerialCommand(const char* command);

}
