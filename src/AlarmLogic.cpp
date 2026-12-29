#include "AlarmLogic.h"

#include <cinttypes>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <limits>

namespace alarmclock {
namespace {

bool validSample(const ClockSample& sample) {
  return sample.valid && sample.localYday >= 0 && sample.localYday <= 365 &&
         sample.tmWday >= 0 && sample.tmWday <= 6 && sample.localMonth >= 1 &&
         sample.localMonth <= 12 && sample.localDay >= 1 &&
         sample.localDay <= 31 && sample.hour >= 0 && sample.hour <= 23 &&
         sample.minute >= 0 && sample.minute <= 59;
}

std::uint8_t weekdayBit(int tmWday) {
  return static_cast<std::uint8_t>(1U << ((tmWday + 6) % 7));
}

bool parseNumber(const char* begin, const char* end, int& value) {
  const std::ptrdiff_t length = end - begin;
  if (length < 1 || length > 2) {
    return false;
  }
  value = 0;
  for (const char* current = begin; current != end; ++current) {
    if (*current < '0' || *current > '9') {
      return false;
    }
    value = value * 10 + (*current - '0');
  }
  return true;
}

void skipWhitespace(const char*& input) {
  while (*input == ' ' || *input == '\t' || *input == '\r' || *input == '\n') {
    ++input;
  }
}

bool parseString(const char*& input, const char*& begin, std::size_t& length,
                 bool& escaped) {
  skipWhitespace(input);
  if (*input != '"') {
    return false;
  }
  ++input;
  begin = input;
  escaped = false;
  while (*input != '\0' && *input != '"') {
    const unsigned char value = static_cast<unsigned char>(*input);
    if (value < 0x20) {
      return false;
    }
    if (*input == '\\') {
      escaped = true;
      ++input;
      if (*input == '\0') {
        return false;
      }
      if (*input == 'u') {
        for (int index = 0; index < 4; ++index) {
          ++input;
          const char digit = *input;
          if (!((digit >= '0' && digit <= '9') ||
                (digit >= 'a' && digit <= 'f') ||
                (digit >= 'A' && digit <= 'F'))) {
            return false;
          }
        }
      } else if (std::strchr("\"\\/bfnrt", *input) == nullptr) {
        return false;
      }
    }
    ++input;
  }
  if (*input != '"') {
    return false;
  }
  length = static_cast<std::size_t>(input - begin);
  ++input;
  return true;
}

bool keyEquals(const char* begin, std::size_t length, bool escaped,
               const char* expected) {
  return !escaped && std::strlen(expected) == length &&
         std::strncmp(begin, expected, length) == 0;
}

bool parseInteger(const char*& input, std::int64_t& value) {
  skipWhitespace(input);
  bool negative = false;
  if (*input == '-') {
    negative = true;
    ++input;
  }
  if (*input < '0' || *input > '9') {
    return false;
  }
  if (*input == '0' && input[1] >= '0' && input[1] <= '9') {
    return false;
  }
  std::uint64_t magnitude = 0;
  const std::uint64_t limit = negative
      ? static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) + 1U
      : static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
  while (*input >= '0' && *input <= '9') {
    const unsigned digit = static_cast<unsigned>(*input - '0');
    if (magnitude > (limit - digit) / 10U) {
      return false;
    }
    magnitude = magnitude * 10U + digit;
    ++input;
  }
  if (*input == '.' || *input == 'e' || *input == 'E') {
    return false;
  }
  if (negative && magnitude == limit) {
    value = std::numeric_limits<std::int64_t>::min();
  } else {
    value = negative ? -static_cast<std::int64_t>(magnitude)
                     : static_cast<std::int64_t>(magnitude);
  }
  return true;
}

bool skipValue(const char*& input, int depth);

bool skipObject(const char*& input, int depth) {
  if (depth > 16 || *input != '{') {
    return false;
  }
  ++input;
  skipWhitespace(input);
  if (*input == '}') {
    ++input;
    return true;
  }
  for (;;) {
    const char* begin = nullptr;
    std::size_t length = 0;
    bool escaped = false;
    if (!parseString(input, begin, length, escaped)) {
      return false;
    }
    skipWhitespace(input);
    if (*input != ':') {
      return false;
    }
    ++input;
    if (!skipValue(input, depth + 1)) {
      return false;
    }
    skipWhitespace(input);
    if (*input == '}') {
      ++input;
      return true;
    }
    if (*input != ',') {
      return false;
    }
    ++input;
    skipWhitespace(input);
    if (*input == '}') {
      return false;
    }
  }
}

bool skipArray(const char*& input, int depth) {
  if (depth > 16 || *input != '[') {
    return false;
  }
  ++input;
  skipWhitespace(input);
  if (*input == ']') {
    ++input;
    return true;
  }
  for (;;) {
    if (!skipValue(input, depth + 1)) {
      return false;
    }
    skipWhitespace(input);
    if (*input == ']') {
      ++input;
      return true;
    }
    if (*input != ',') {
      return false;
    }
    ++input;
    skipWhitespace(input);
    if (*input == ']') {
      return false;
    }
  }
}

bool skipValue(const char*& input, int depth) {
  skipWhitespace(input);
  if (*input == '{') {
    return skipObject(input, depth);
  }
  if (*input == '[') {
    return skipArray(input, depth);
  }
  if (*input == '"') {
    const char* begin = nullptr;
    std::size_t length = 0;
    bool escaped = false;
    return parseString(input, begin, length, escaped);
  }
  if (std::strncmp(input, "true", 4) == 0) {
    input += 4;
    return true;
  }
  if (std::strncmp(input, "false", 5) == 0) {
    input += 5;
    return true;
  }
  if (std::strncmp(input, "null", 4) == 0) {
    input += 4;
    return true;
  }
  std::int64_t value = 0;
  return parseInteger(input, value);
}

bool parseBoolean(const char*& input, bool& value) {
  skipWhitespace(input);
  if (std::strncmp(input, "true", 4) == 0) {
    input += 4;
    value = true;
    return true;
  }
  if (std::strncmp(input, "false", 5) == 0) {
    input += 5;
    value = false;
    return true;
  }
  return false;
}

bool parseAlarmObject(const char*& input, AlarmConfig& config) {
  skipWhitespace(input);
  if (*input != '{') {
    return false;
  }
  ++input;
  unsigned fields = 0;
  for (;;) {
    skipWhitespace(input);
    if (*input == '}') {
      ++input;
      return fields == 0x3F;
    }
    const char* key = nullptr;
    std::size_t length = 0;
    bool escaped = false;
    if (!parseString(input, key, length, escaped)) {
      return false;
    }
    skipWhitespace(input);
    if (*input != ':') {
      return false;
    }
    ++input;
    std::int64_t value = 0;
    unsigned bit = 0;
    if (keyEquals(key, length, escaped, "enabled")) {
      bit = 1U;
      if (!parseBoolean(input, config.softwareEnabled)) {
        return false;
      }
    } else {
      if (keyEquals(key, length, escaped, "hour")) bit = 2U;
      else if (keyEquals(key, length, escaped, "minute")) bit = 4U;
      else if (keyEquals(key, length, escaped, "daysMask")) bit = 8U;
      else if (keyEquals(key, length, escaped, "snoozeMinutes")) bit = 16U;
      else if (keyEquals(key, length, escaped, "volume")) bit = 32U;
      if (bit == 0) {
        if (!skipValue(input, 1)) return false;
      } else {
        if (!parseInteger(input, value) || value < 0 || value > 255) return false;
        std::uint8_t converted = static_cast<std::uint8_t>(value);
        if (bit == 2U) config.hour = converted;
        else if (bit == 4U) config.minute = converted;
        else if (bit == 8U) config.daysMask = converted;
        else if (bit == 16U) config.snoozeMinutes = converted;
        else config.volume = converted;
      }
    }
    if ((fields & bit) != 0) return false;
    fields |= bit;
    skipWhitespace(input);
    if (*input == ',') {
      ++input;
      skipWhitespace(input);
      if (*input == '}') return false;
    } else if (*input != '}') {
      return false;
    }
  }
}

}

AlarmConfig::AlarmConfig()
    : softwareEnabled(false),
      hour(7),
      minute(0),
      daysMask(0x1F),
      snoozeMinutes(10),
      volume(65) {}

AlarmConfig::AlarmConfig(bool softwareEnabledValue, std::uint8_t hourValue,
                         std::uint8_t minuteValue,
                         std::uint8_t daysMaskValue,
                         std::uint8_t snoozeMinutesValue,
                         std::uint8_t volumeValue)
    : softwareEnabled(softwareEnabledValue),
      hour(hourValue),
      minute(minuteValue),
      daysMask(daysMaskValue),
      snoozeMinutes(snoozeMinutesValue),
      volume(volumeValue) {}

bool validateAlarmConfig(const AlarmConfig& config) {
  return config.hour <= 23 && config.minute <= 59 && config.daysMask != 0 &&
          config.daysMask <= 0x7F && config.snoozeMinutes >= 1 &&
          config.snoozeMinutes <= 60 && config.volume <= 100;
}

bool serializeSettingsJson(const AlarmConfig& config,
                            std::int64_t lastHandledOccurrenceKey, char* output,
                            std::size_t size) {
  if (!validateAlarmConfig(config) || output == nullptr || size == 0) {
    return false;
  }
  const int written = std::snprintf(
      output, size,
      "{\"version\":1,\"alarm\":{\"enabled\":%s,\"hour\":%u,\"minute\":%u,"
      "\"daysMask\":%u,\"snoozeMinutes\":%u,\"volume\":%u},"
      "\"handled_occurrence\":%" PRId64 "}",
      config.softwareEnabled ? "true" : "false",
      static_cast<unsigned>(config.hour), static_cast<unsigned>(config.minute),
      static_cast<unsigned>(config.daysMask),
      static_cast<unsigned>(config.snoozeMinutes),
      static_cast<unsigned>(config.volume), lastHandledOccurrenceKey);
  if (written < 0 || static_cast<std::size_t>(written) >= size) {
    output[0] = '\0';
    return false;
  }
  return true;
}

bool parseSettingsJson(const char* input, AlarmConfig& config,
                       std::int64_t& lastHandledOccurrenceKey, bool requireOccurrence) {
  if (input == nullptr) {
    return false;
  }
  AlarmConfig parsedConfig;
  std::int64_t parsedOccurrenceKey = 0;
  const char* current = input;
  skipWhitespace(current);
  if (*current != '{') {
    return false;
  }
  ++current;
  bool alarmSeen = false;
  bool versionSeen = false;
  bool occurrenceKeySeen = false;
  for (;;) {
    skipWhitespace(current);
    if (*current == '}') {
      ++current;
      break;
    }
    const char* key = nullptr;
    std::size_t length = 0;
    bool escaped = false;
    if (!parseString(current, key, length, escaped)) return false;
    skipWhitespace(current);
    if (*current != ':') return false;
    ++current;
    if (keyEquals(key, length, escaped, "alarm")) {
      if (alarmSeen || !parseAlarmObject(current, parsedConfig)) return false;
      alarmSeen = true;
    } else if (keyEquals(key, length, escaped, "version")) {
      std::int64_t value = 0;
      if (versionSeen || !parseInteger(current, value) || value != 1) return false;
      versionSeen = true;
    } else if (keyEquals(key, length, escaped, "handled_occurrence")) {
      std::int64_t value = 0;
      if (occurrenceKeySeen || !parseInteger(current, value) || value < 0) {
        return false;
      }
      parsedOccurrenceKey = value;
      occurrenceKeySeen = true;
    } else if (!skipValue(current, 1)) {
      return false;
    }
    skipWhitespace(current);
    if (*current == ',') {
      ++current;
      skipWhitespace(current);
      if (*current == '}') return false;
    } else if (*current != '}') {
      return false;
    }
  }
  skipWhitespace(current);
  if (*current != '\0' || !alarmSeen || !validateAlarmConfig(parsedConfig) ||
      (requireOccurrence && (!occurrenceKeySeen || !versionSeen))) {
    return false;
  }
  config = parsedConfig;
  // Legacy lastHandledDayKey is intentionally ignored: it has no scheduled
  // HH:MM identity and cannot be safely converted into an occurrence key.
  lastHandledOccurrenceKey = parsedOccurrenceKey;
  return true;
}

ClockSample::ClockSample()
    : valid(false),
      epochSeconds(0),
      localYear(0),
      localYday(0),
      tmWday(0),
      localMonth(0),
      localDay(0),
      hour(0),
      minute(0),
      monotonicMs(0) {}

ClockSample::ClockSample(bool validValue, std::int64_t epochSecondsValue,
                          int localYearValue, int localYdayValue,
                          int tmWdayValue, int localMonthValue,
                           int localDayValue, int hourValue, int minuteValue,
                           std::uint64_t monotonicMsValue)
    : valid(validValue),
      epochSeconds(epochSecondsValue),
      localYear(localYearValue),
      localYday(localYdayValue),
      tmWday(tmWdayValue),
      localMonth(localMonthValue),
      localDay(localDayValue),
      hour(hourValue),
      minute(minuteValue),
      monotonicMs(monotonicMsValue) {}

int nextEligibleDaysOffset(int tmWday, std::uint8_t daysMask) {
  if (tmWday < 0 || tmWday > 6 || daysMask == 0 || daysMask > 0x7F) {
    return -1;
  }
  for (int offset = 0; offset < 7; ++offset) {
    if ((daysMask & weekdayBit((tmWday + offset) % 7)) != 0) {
      return offset;
    }
  }
  return -1;
}

std::int64_t makeOccurrenceKey(int localYear, int localMonth, int localDay,
                               int hour, int minute) {
  if (localYear < 1 || localMonth < 1 || localMonth > 12 || localDay < 1 ||
      localDay > 31 || hour < 0 || hour > 23 || minute < 0 || minute > 59) {
    return 0;
  }
  return static_cast<std::int64_t>(localYear) * 100000000LL +
         static_cast<std::int64_t>(localMonth) * 1000000LL +
         static_cast<std::int64_t>(localDay) * 10000LL +
         static_cast<std::int64_t>(hour) * 100LL + minute;
}

int MaintenanceAlarmGuard::minutesUntil(const ClockSample& now,
    const AlarmConfig& config, bool hardwareAllowed, std::int64_t handled) {
  if (!config.softwareEnabled || !hardwareAllowed) return kNoScheduledAlarmMinutes;
  if (!validSample(now) || now.epochSeconds < 0 || !validateAlarmConfig(config)) return 0;
  const auto minute = now.epochSeconds / 60;
  if (minute_ == minute && handled_ == handled && config_.hour == config.hour &&
      config_.minute == config.minute && config_.daysMask == config.daysMask)
    return result_;
  minute_=minute;handled_=handled;config_=config;
  result_=kNoScheduledAlarmMinutes;
  const auto instant=static_cast<std::time_t>(minute*60);
  std::tm local{};
  if(static_cast<std::int64_t>(instant)!=minute*60 || !localtime_r(&instant,&local))
    return result_=0;
  // Normalize each candidate calendar date at noon (not during a DST change),
  // then round-trip both possible DST offsets to reject nonexistent times.
  // Include yesterday for the engine's missed-occurrence grace at midnight.
  for(int day=-1;day<=7;++day){
    std::tm date=local;date.tm_mday+=day;date.tm_hour=12;
    date.tm_min=date.tm_sec=0;date.tm_isdst=-1;
    const auto noon=std::mktime(&date);
    if(noon==static_cast<std::time_t>(-1) || !localtime_r(&noon,&date))
      return result_=0;
    if(!(config.daysMask&weekdayBit(date.tm_wday)))continue;
    const auto key=makeOccurrenceKey(date.tm_year+1900,date.tm_mon+1,date.tm_mday,
                                      config.hour,config.minute);
    if(key<=handled)continue;
    for(int dst=0;dst<=1;++dst){
      std::tm target=date;target.tm_hour=config.hour;target.tm_min=config.minute;
      target.tm_sec=0;target.tm_isdst=dst;
      const auto candidate=std::mktime(&target);
      std::tm actual{};
      if(candidate==static_cast<std::time_t>(-1)||!localtime_r(&candidate,&actual))
        continue;
      if(actual.tm_year!=date.tm_year || actual.tm_mon!=date.tm_mon ||
         actual.tm_mday!=date.tm_mday || actual.tm_hour!=config.hour ||
         actual.tm_min!=config.minute)continue;
      const auto delta=static_cast<std::int64_t>(candidate)/60-minute;
      if(delta < -kMissedAlarmGraceSeconds/60)continue;
      if(delta<=0)return result_=0;
      if(delta<result_)result_=static_cast<int>(delta);
    }
  }
  return result_;
}

AlarmEngine::AlarmEngine()
    : config_(),
      hardwareAllowed_(true),
      state_(AlarmState::Armed),
      origin_(AlarmOrigin::None),
      activeOccurrenceKey_(0),
      lastHandledOccurrenceKey_(0) {}

AlarmEngine::AlarmEngine(const AlarmConfig& config)
    : config_(),
      hardwareAllowed_(true),
      state_(AlarmState::Armed),
      origin_(AlarmOrigin::None),
      activeOccurrenceKey_(0),
      lastHandledOccurrenceKey_(0) {
  setConfig(config);
}

const AlarmConfig& AlarmEngine::config() const { return config_; }

bool AlarmEngine::setConfig(const AlarmConfig& config) {
  if (!validateAlarmConfig(config)) {
    return false;
  }
  config_ = config;
  occurrenceSearchMinute_ = -1;
  return true;
}

void AlarmEngine::suppressOverdueConfigChange(const AlarmConfig& previous,
                                             const ClockSample& sample) {
  const bool enabling = !previous.softwareEnabled && config_.softwareEnabled;
  const bool disabling = previous.softwareEnabled && !config_.softwareEnabled;
  const bool editedSchedule = previous.hour != config_.hour ||
                              previous.minute != config_.minute ||
                              previous.daysMask != config_.daysMask;
  if (!enabling && !disabling && (!config_.softwareEnabled || !editedSchedule)) {
    return;
  }
  const auto key = eligibleOccurrence(sample);
  if (key > lastHandledOccurrenceKey_ &&
      (enabling || disabling || sample.epochSeconds - candidateEpoch_ >= 60)) {
    // An edit can set a future alarm, but must not retrospectively arm a
    // missed one. Time edits still work in their matching minute as before.
    lastHandledOccurrenceKey_ = key;
  }
}

bool AlarmEngine::hardwareAllowed() const { return hardwareAllowed_; }

void AlarmEngine::setHardwareAllowed(bool allowed) {
  hardwareAllowed_ = allowed;
}

AlarmState AlarmEngine::state() const { return state_; }

AlarmOrigin AlarmEngine::origin() const { return origin_; }

std::int64_t AlarmEngine::activeOccurrenceKey() const {
  return activeOccurrenceKey_;
}

std::int64_t AlarmEngine::lastHandledOccurrenceKey() const {
  return lastHandledOccurrenceKey_;
}

void AlarmEngine::restoreLastHandledOccurrenceKey(
    std::int64_t occurrenceKey) {
  lastHandledOccurrenceKey_ = occurrenceKey > 0 ? occurrenceKey : 0;
}

std::uint64_t AlarmEngine::snoozeDeadlineMs() const { return snoozeDeadlineMs_; }

void AlarmEngine::findOccurrence(std::int64_t epochMinute) {
  occurrenceSearchMinute_ = epochMinute;
  candidateKey_ = 0;
  // Walk elapsed UTC minutes and match their actual local representations.
  // This includes yesterday across midnight and never invents missing DST
  // times. Both folds of a repeated local minute share the same identity.
  for (std::int64_t offset = 0; offset <= kMissedAlarmGraceSeconds / 60; ++offset) {
    const std::int64_t epoch = (epochMinute - offset) * 60;
    const auto instant = static_cast<std::time_t>(epoch);
    std::tm local{};
    if (static_cast<std::int64_t>(instant) == epoch &&
        localtime_r(&instant, &local) != nullptr &&
        local.tm_hour == config_.hour && local.tm_min == config_.minute &&
        (config_.daysMask & weekdayBit(local.tm_wday)) != 0) {
      candidateKey_ = makeOccurrenceKey(local.tm_year + 1900, local.tm_mon + 1,
                                        local.tm_mday, config_.hour, config_.minute);
      candidateEpoch_ = epoch;
      return;
    }
  }
}

std::int64_t AlarmEngine::eligibleOccurrence(const ClockSample& sample) {
  if (!validSample(sample) || sample.epochSeconds < 0) return 0;
  const auto epochMinute = sample.epochSeconds / 60;
  if (epochMinute != occurrenceSearchMinute_) findOccurrence(epochMinute);
  return sample.epochSeconds - candidateEpoch_ <= kMissedAlarmGraceSeconds
             ? candidateKey_ : 0;
}

bool AlarmEngine::update(const ClockSample& sample) {
  if (state_ == AlarmState::Snoozed && hardwareAllowed_ &&
      sample.monotonicMs >= snoozeDeadlineMs_) {
    state_ = AlarmState::Ringing;
    snoozeDeadlineMs_ = 0;
    return true;
  }
  if (state_ != AlarmState::Armed || !config_.softwareEnabled) {
    return false;
  }
  const std::int64_t occurrenceKey = eligibleOccurrence(sample);
  // The persisted key is a civil high-water mark. Rolling the clock back
  // across a later dismissal must not replay an older occurrence.
  if (occurrenceKey <= lastHandledOccurrenceKey_) {
    return false;
  }
  if (!hardwareAllowed_) {
    // A closed hardware gate consumes only the matching scheduled occurrence.
    lastHandledOccurrenceKey_ = occurrenceKey;
    return false;
  }
  activeOccurrenceKey_ = occurrenceKey;
  origin_ = AlarmOrigin::Scheduled;
  state_ = AlarmState::Ringing;
  return true;
}

bool AlarmEngine::snooze(const ClockSample& sample) {
  if (state_ != AlarmState::Ringing || !hardwareAllowed_) {
    return false;
  }
  snoozeDeadlineMs_ = sample.monotonicMs +
                      static_cast<std::uint64_t>(config_.snoozeMinutes) * 60000;
  state_ = AlarmState::Snoozed;
  return true;
}

bool AlarmEngine::stop(const ClockSample&) {
  if (state_ != AlarmState::Ringing && state_ != AlarmState::Snoozed) {
    return false;
  }
  if (origin_ == AlarmOrigin::Scheduled &&
      activeOccurrenceKey_ > lastHandledOccurrenceKey_) {
    lastHandledOccurrenceKey_ = activeOccurrenceKey_;
  }
  snoozeDeadlineMs_ = 0;
  activeOccurrenceKey_ = 0;
  origin_ = AlarmOrigin::None;
  state_ = AlarmState::Armed;
  return true;
}

void AlarmEngine::testRing(const ClockSample&) {
  // An audition must never replace a real ringing or snoozed occurrence.
  if (!hardwareAllowed_ || state_ != AlarmState::Armed) {
    return;
  }
  state_ = AlarmState::Ringing;
  snoozeDeadlineMs_ = 0;
  activeOccurrenceKey_ = 0;
  origin_ = AlarmOrigin::Test;
}

AlarmSerialCommand::AlarmSerialCommand()
    : type(AlarmSerialCommandType::Invalid), hour(0), minute(0), daysMask(0),
      snoozeMinutes(0) {}

AlarmSerialCommand parseAlarmSerialCommand(const char* command) {
  AlarmSerialCommand result;
  if (command == nullptr) {
    return result;
  }
  if (std::strcmp(command, "alarm") == 0) {
    result.type = AlarmSerialCommandType::Status;
  } else if (std::strcmp(command, "alarm on") == 0) {
    result.type = AlarmSerialCommandType::Enable;
  } else if (std::strcmp(command, "alarm off") == 0) {
    result.type = AlarmSerialCommandType::Disable;
  } else if (std::strcmp(command, "alarm test") == 0) {
    result.type = AlarmSerialCommandType::Test;
  } else if (std::strcmp(command, "alarm snooze") == 0) {
    result.type = AlarmSerialCommandType::Snooze;
  } else if (std::strcmp(command, "alarm stop") == 0) {
    result.type = AlarmSerialCommandType::Stop;
#ifndef MATEJA_BETA_REVISION
  } else if (std::strcmp(command, "alarm reset-day") == 0) {
    result.type = AlarmSerialCommandType::ResetHandledDay;
#endif
  } else if (std::strncmp(command, "alarm snooze-min ", 17) == 0) {
    const char* valueBegin = command + 17;
    int snoozeMinutes = 0;
    if (std::strchr(valueBegin, ' ') == nullptr &&
        parseNumber(valueBegin, command + std::strlen(command), snoozeMinutes) &&
        snoozeMinutes >= 1 && snoozeMinutes <= 60) {
      result.type = AlarmSerialCommandType::SetSnoozeMinutes;
      result.snoozeMinutes = static_cast<std::uint8_t>(snoozeMinutes);
    }
  } else if (std::strncmp(command, "alarm set ", 10) == 0) {
    const char* hourBegin = command + 10;
    const char* space = std::strchr(hourBegin, ' ');
    int hour = 0;
    int minute = 0;
    if (space != nullptr && std::strchr(space + 1, ' ') == nullptr &&
        parseNumber(hourBegin, space, hour) &&
        parseNumber(space + 1, command + std::strlen(command), minute) &&
        hour <= 23 && minute <= 59) {
      result.type = AlarmSerialCommandType::SetTime;
      result.hour = static_cast<std::uint8_t>(hour);
      result.minute = static_cast<std::uint8_t>(minute);
    }
  } else if (std::strncmp(command, "alarm days ", 11) == 0 &&
             std::strlen(command) == 18) {
    std::uint8_t mask = 0;
    bool valid = true;
    for (int index = 0; index < 7; ++index) {
      const char value = command[11 + index];
      if (value != '0' && value != '1') {
        valid = false;
      } else if (value == '1') {
        mask = static_cast<std::uint8_t>(mask | (1U << index));
      }
    }
    if (valid && mask != 0) {
      result.type = AlarmSerialCommandType::SetDays;
      result.daysMask = mask;
    }
  }
  return result;
}

}
