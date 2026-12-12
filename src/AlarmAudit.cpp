#include "AlarmAudit.h"

#include <cstdio>
#include <cstring>
#include <cstdarg>

namespace alarmaudit {
namespace {

const char* kOriginTokens[] = {"none", "scheduled", "test"};
const char* kStopTokens[] = {"none",      "touch",    "serial",
                             "button",    "confirmed_switch",
                             "gift_reset", "full_reset"};
const char* kSnoozeTokens[] = {"none", "touch", "serial", "button"};
const char* kConfirmTokens[] = {"na",       "idle",    "pending",
                                "confirmed", "bounced", "timeout"};

bool tokenEquals(const char* token, const char* expected) {
  return token != nullptr && std::strcmp(token, expected) == 0;
}

struct Writer {
  Writer(char* output, std::size_t capacity) : out(output), cap(capacity) {}

  char* out;
  std::size_t cap;
  std::size_t used = 0;
  bool ok = true;

  void raw(const char* text) {
    if (!ok) return;
    const std::size_t length = std::strlen(text);
    if (used + length + 1 > cap) {
      ok = false;
      return;
    }
    std::memcpy(out + used, text, length);
    used += length;
    out[used] = '\0';
  }

  void fmt(const char* format, ...) {
    if (!ok) return;
    va_list args;
    va_start(args, format);
    const int written = std::vsnprintf(out + used, cap - used, format, args);
    va_end(args);
    if (written < 0 || used + static_cast<std::size_t>(written) >= cap) {
      ok = false;
      return;
    }
    used += static_cast<std::size_t>(written);
  }
};

const char* findValue(const char* json, const char* key) {
  if (json == nullptr) {
    return nullptr;
  }
  char pattern[48];
  const int built = std::snprintf(pattern, sizeof(pattern), "\"%s\"", key);
  if (built <= 0 || static_cast<std::size_t>(built) >= sizeof(pattern)) {
    return nullptr;
  }
  const std::size_t patternLength = static_cast<std::size_t>(built);
  const char* cursor = json;
  while ((cursor = std::strstr(cursor, pattern)) != nullptr) {
    const char* value = cursor + patternLength;
    while (*value == ' ' || *value == '\t' || *value == '\n' || *value == '\r') {
      ++value;
    }
    if (*value != ':') {
      cursor += patternLength;
      continue;
    }
    ++value;
    while (*value == ' ' || *value == '\t' || *value == '\n' || *value == '\r') {
      ++value;
    }
    return value;
  }
  return nullptr;
}

const char* skipWhitespace(const char* value) {
  while (*value == ' ' || *value == '\t' || *value == '\n' || *value == '\r') {
    ++value;
  }
  return value;
}

bool parseSigned(const char* input, std::int64_t& value) {
  const char* cursor = skipWhitespace(input);
  bool negative = false;
  if (*cursor == '-') {
    negative = true;
    ++cursor;
  }
  if (*cursor < '0' || *cursor > '9') {
    return false;
  }
  std::int64_t result = 0;
  while (*cursor >= '0' && *cursor <= '9') {
    result = result * 10 + (*cursor - '0');
    ++cursor;
  }
  value = negative ? -result : result;
  return true;
}

bool parseBool(const char* input, bool& value) {
  const char* cursor = skipWhitespace(input);
  if (std::strncmp(cursor, "true", 4) == 0) {
    value = true;
    return true;
  }
  if (std::strncmp(cursor, "false", 5) == 0) {
    value = false;
    return true;
  }
  return false;
}

bool parseToken(const char* input, char* destination, std::size_t size) {
  const char* cursor = skipWhitespace(input);
  if (*cursor != '"') {
    return false;
  }
  ++cursor;
  std::size_t length = 0;
  while (*cursor != '\0' && *cursor != '"') {
    if (length + 1 >= size) {
      return false;
    }
    destination[length++] = *cursor++;
  }
  if (*cursor != '"') {
    return false;
  }
  destination[length] = '\0';
  return true;
}

bool readInt(const char* json, const char* key, std::int64_t& value) {
  const char* found = findValue(json, key);
  return found != nullptr && parseSigned(found, value);
}

bool readBool(const char* json, const char* key, bool& value) {
  const char* found = findValue(json, key);
  return found != nullptr && parseBool(found, value);
}

bool readToken(const char* json, const char* key, char* destination,
               std::size_t size) {
  const char* found = findValue(json, key);
  return found != nullptr && parseToken(found, destination, size);
}

template <typename T>
bool readEnum(const char* json, const char* key, const char* const* tokens,
              std::size_t count, T& value) {
  char buffer[32];
  if (!readToken(json, key, buffer, sizeof(buffer))) {
    return false;
  }
  for (std::size_t index = 0; index < count; ++index) {
    if (tokenEquals(buffer, tokens[index])) {
      value = static_cast<T>(index);
      return true;
    }
  }
  return false;
}

void writeObservation(Writer& writer, const char* prefix,
                      const SwitchObservation& observation) {
  writer.fmt("\"%s_valid\":%s,", prefix, observation.valid ? "true" : "false");
  writer.fmt("\"%s_seq\":%lu,", prefix,
             static_cast<unsigned long>(observation.sequence));
  writer.fmt("\"%s_ms\":%lu,", prefix,
             static_cast<unsigned long>(observation.atMs));
  writer.fmt("\"%s_on\":%s,", prefix, observation.on ? "true" : "false");
  writer.fmt("\"%s_src\":\"%s\",", prefix,
             observation.fromStatus ? "status" : "switch");
}

void readObservation(const char* json, const char* prefix,
                     SwitchObservation& observation) {
  char key[32];
  std::int64_t number = 0;
  bool flag = false;
  std::snprintf(key, sizeof(key), "%s_valid", prefix);
  if (readBool(json, key, flag)) observation.valid = flag;
  std::snprintf(key, sizeof(key), "%s_seq", prefix);
  if (readInt(json, key, number)) observation.sequence = static_cast<std::uint32_t>(number);
  std::snprintf(key, sizeof(key), "%s_ms", prefix);
  if (readInt(json, key, number)) observation.atMs = static_cast<std::uint32_t>(number);
  std::snprintf(key, sizeof(key), "%s_on", prefix);
  if (readBool(json, key, flag)) observation.on = flag;
  char source[16];
  std::snprintf(key, sizeof(key), "%s_src", prefix);
  if (readToken(json, key, source, sizeof(source))) {
    observation.fromStatus = tokenEquals(source, "status");
  }
}

}  // namespace

const char* originName(Origin origin) {
  switch (origin) {
    case Origin::None: return "none";
    case Origin::Scheduled: return "scheduled";
    case Origin::Test: return "test";
  }
  return "unknown";
}

const char* originToken(Origin origin) {
  return kOriginTokens[static_cast<std::size_t>(origin)];
}

bool parseOrigin(const char* token, Origin& origin) {
  for (std::size_t index = 0; index < 3; ++index) {
    if (tokenEquals(token, kOriginTokens[index])) {
      origin = static_cast<Origin>(index);
      return true;
    }
  }
  return false;
}

const char* stopSourceName(StopSource source) {
  switch (source) {
    case StopSource::None: return "none";
    case StopSource::Touch: return "touch";
    case StopSource::Serial: return "serial";
    case StopSource::PhysicalButton: return "physical_button";
    case StopSource::ConfirmedPhysicalSwitch: return "confirmed_physical_switch";
    case StopSource::GiftReset: return "gift_reset";
    case StopSource::FullReset: return "full_reset";
  }
  return "unknown";
}

const char* stopSourceToken(StopSource source) {
  return kStopTokens[static_cast<std::size_t>(source)];
}

bool parseStopSource(const char* token, StopSource& source) {
  for (std::size_t index = 0; index < 7; ++index) {
    if (tokenEquals(token, kStopTokens[index])) {
      source = static_cast<StopSource>(index);
      return true;
    }
  }
  return false;
}

const char* snoozeSourceName(SnoozeSource source) {
  switch (source) {
    case SnoozeSource::None: return "none";
    case SnoozeSource::Touch: return "touch";
    case SnoozeSource::Serial: return "serial";
    case SnoozeSource::PhysicalButton: return "physical_button";
  }
  return "unknown";
}

const char* snoozeSourceToken(SnoozeSource source) {
  return kSnoozeTokens[static_cast<std::size_t>(source)];
}

bool parseSnoozeSource(const char* token, SnoozeSource& source) {
  for (std::size_t index = 0; index < 4; ++index) {
    if (tokenEquals(token, kSnoozeTokens[index])) {
      source = static_cast<SnoozeSource>(index);
      return true;
    }
  }
  return false;
}

const char* confirmStateName(ConfirmState state) {
  switch (state) {
    case ConfirmState::NotApplicable: return "not_applicable";
    case ConfirmState::Idle: return "idle";
    case ConfirmState::Pending: return "pending";
    case ConfirmState::ConfirmedSwitch: return "confirmed_switch";
    case ConfirmState::BounceRejected: return "bounce_rejected";
    case ConfirmState::TimedOut: return "timed_out";
  }
  return "unknown";
}

const char* confirmStateToken(ConfirmState state) {
  return kConfirmTokens[static_cast<std::size_t>(state)];
}

bool parseConfirmState(const char* token, ConfirmState& state) {
  for (std::size_t index = 0; index < 6; ++index) {
    if (tokenEquals(token, kConfirmTokens[index])) {
      state = static_cast<ConfirmState>(index);
      return true;
    }
  }
  return false;
}

bool serialize(const Record& record, char* output, std::size_t size) {
  if (output == nullptr || size == 0) {
    return false;
  }
  output[0] = '\0';
  Writer writer{output, size};
  writer.raw("{\"version\":3,");
  writer.fmt("\"origin\":\"%s\",", originToken(record.origin));
  writer.fmt("\"occurrence\":%lld,", static_cast<long long>(record.occurrenceKey));
  writer.fmt("\"sched\":\"%04d-%02d-%02d %02d:%02d\",", record.scheduledYear,
             record.scheduledMonth, record.scheduledDay, record.scheduledHour,
             record.scheduledMinute);
  writer.fmt("\"elig_enabled\":%s,", record.eligibleEnabled ? "true" : "false");
  writer.fmt("\"elig_day\":%s,", record.eligibleDay ? "true" : "false");
  writer.fmt("\"elig_time\":%s,", record.eligibleTimeValid ? "true" : "false");
  writer.fmt("\"elig_gate\":%s,", record.eligibleGate ? "true" : "false");
  writer.fmt("\"rang\":%s,", record.rang ? "true" : "false");
  writer.fmt("\"ringing_entry_ms\":%lu,",
             static_cast<unsigned long>(record.ringingEntryAtMs));
  writer.fmt("\"worker_state\":\"%s\",", record.workerState);
  writer.fmt("\"worker_token\":%lu,",
             static_cast<unsigned long>(record.workerToken));
  writer.fmt("\"cancel_req\":%s,", record.photoCancelRequested ? "true" : "false");
  writer.fmt("\"cancel_req_ms\":%lu,",
             static_cast<unsigned long>(record.photoCancelRequestedAtMs));
  writer.fmt("\"cancel_known\":%s,",
             record.photoCancelResultKnown ? "true" : "false");
  writer.fmt("\"cancel_quiescent\":%s,",
             record.photoCancelResultQuiescent ? "true" : "false");
  writer.fmt("\"cancel_result_ms\":%lu,",
             static_cast<unsigned long>(record.photoCancelResultAtMs));
  writer.fmt("\"sd_state\":\"%s\",", record.sdArbiterState);
  writer.fmt("\"melody_req\":%s,", record.melodyRequested ? "true" : "false");
  writer.fmt("\"melody_req_ms\":%lu,",
             static_cast<unsigned long>(record.melodyRequestedAtMs));
  writer.fmt("\"melody_start\":%s,", record.melodyStarted ? "true" : "false");
  writer.fmt("\"melody_start_ms\":%lu,",
             static_cast<unsigned long>(record.melodyStartedAtMs));
  writer.fmt("\"wav_req\":%s,", record.wavRequested ? "true" : "false");
  writer.fmt("\"wav_req_ms\":%lu,",
             static_cast<unsigned long>(record.wavRequestedAtMs));
  writer.fmt("\"wav_connected\":%s,", record.wavConnected ? "true" : "false");
  writer.fmt("\"wav_connected_ms\":%lu,",
             static_cast<unsigned long>(record.wavConnectedAtMs));
  writer.fmt("\"wav_proved\":%s,", record.wavProved ? "true" : "false");
  writer.fmt("\"wav_proved_ms\":%lu,",
             static_cast<unsigned long>(record.wavProvedAtMs));
  writer.fmt("\"wav_failure\":\"%s\",", record.wavFailure);
  writer.fmt("\"audio_path\":\"%s\",", record.audioPath);
  writer.fmt("\"first_audible_ms\":%lu,",
             static_cast<unsigned long>(record.firstAudibleMs));
  writeObservation(writer, "first_off", record.firstOff);
  writeObservation(writer, "last_switch", record.lastSwitch);
  writer.fmt("\"off_count\":%lu,",
             static_cast<unsigned long>(record.offObservationCount));
  writer.fmt("\"on_count\":%lu,",
             static_cast<unsigned long>(record.onObservationCount));
  writer.fmt("\"confirm\":\"%s\",", confirmStateToken(record.confirmState));
  writer.fmt("\"confirmed_ms\":%lu,",
             static_cast<unsigned long>(record.confirmedAtMs));
  writer.fmt("\"stop_source\":\"%s\",", stopSourceToken(record.stopSource));
  writer.fmt("\"snooze_source\":\"%s\",", snoozeSourceToken(record.snoozeSource));
  writer.fmt("\"active_before\":%lld,",
             static_cast<long long>(record.activeOccurrenceBefore));
  writer.fmt("\"active_after\":%lld,",
             static_cast<long long>(record.activeOccurrenceAfter));
  writer.fmt("\"handled_before\":%lld,",
             static_cast<long long>(record.handledOccurrenceBefore));
  writer.fmt("\"handled_after\":%lld}",
             static_cast<long long>(record.handledOccurrenceAfter));
  return writer.ok;
}

bool parse(const char* input, Record& record) {
  if (input == nullptr || findValue(input, "version") == nullptr) {
    return false;
  }
  Record parsed;
  char token[32];
  std::int64_t number = 0;
  bool flag = false;

  if (readToken(input, "origin", token, sizeof(token))) {
    parseOrigin(token, parsed.origin);
  }
  if (readInt(input, "occurrence", number)) {
    parsed.occurrenceKey = number;
  }
  if (readToken(input, "sched", token, sizeof(token))) {
    std::sscanf(token, "%d-%d-%d %d:%d", &parsed.scheduledYear,
                &parsed.scheduledMonth, &parsed.scheduledDay,
                &parsed.scheduledHour, &parsed.scheduledMinute);
  }
  if (readBool(input, "elig_enabled", flag)) parsed.eligibleEnabled = flag;
  if (readBool(input, "elig_day", flag)) parsed.eligibleDay = flag;
  if (readBool(input, "elig_time", flag)) parsed.eligibleTimeValid = flag;
  if (readBool(input, "elig_gate", flag)) parsed.eligibleGate = flag;
  if (readBool(input, "rang", flag)) parsed.rang = flag;
  if (readInt(input, "ringing_entry_ms", number))
    parsed.ringingEntryAtMs = static_cast<std::uint32_t>(number);
  readToken(input, "worker_state", parsed.workerState, sizeof(parsed.workerState));
  if (readInt(input, "worker_token", number))
    parsed.workerToken = static_cast<std::uint32_t>(number);
  if (readBool(input, "cancel_req", flag)) parsed.photoCancelRequested = flag;
  if (readInt(input, "cancel_req_ms", number))
    parsed.photoCancelRequestedAtMs = static_cast<std::uint32_t>(number);
  if (readBool(input, "cancel_known", flag)) parsed.photoCancelResultKnown = flag;
  if (readBool(input, "cancel_quiescent", flag))
    parsed.photoCancelResultQuiescent = flag;
  if (readInt(input, "cancel_result_ms", number))
    parsed.photoCancelResultAtMs = static_cast<std::uint32_t>(number);
  readToken(input, "sd_state", parsed.sdArbiterState, sizeof(parsed.sdArbiterState));
  if (readBool(input, "melody_req", flag)) parsed.melodyRequested = flag;
  if (readInt(input, "melody_req_ms", number))
    parsed.melodyRequestedAtMs = static_cast<std::uint32_t>(number);
  if (readBool(input, "melody_start", flag)) parsed.melodyStarted = flag;
  if (readInt(input, "melody_start_ms", number))
    parsed.melodyStartedAtMs = static_cast<std::uint32_t>(number);
  if (readBool(input, "wav_req", flag)) parsed.wavRequested = flag;
  if (readInt(input, "wav_req_ms", number))
    parsed.wavRequestedAtMs = static_cast<std::uint32_t>(number);
  // v3 renamed wav_start -> wav_connected; keep reading the old keys so older
  // records still parse.
  if (readBool(input, "wav_connected", flag)) parsed.wavConnected = flag;
  if (readInt(input, "wav_connected_ms", number))
    parsed.wavConnectedAtMs = static_cast<std::uint32_t>(number);
  if (readBool(input, "wav_start", flag)) parsed.wavConnected = flag;
  if (readInt(input, "wav_start_ms", number))
    parsed.wavConnectedAtMs = static_cast<std::uint32_t>(number);
  if (readBool(input, "wav_proved", flag)) parsed.wavProved = flag;
  if (readInt(input, "wav_proved_ms", number))
    parsed.wavProvedAtMs = static_cast<std::uint32_t>(number);
  readToken(input, "wav_failure", parsed.wavFailure, sizeof(parsed.wavFailure));
  readToken(input, "audio_path", parsed.audioPath, sizeof(parsed.audioPath));
  if (readInt(input, "first_audible_ms", number))
    parsed.firstAudibleMs = static_cast<std::uint32_t>(number);
  readObservation(input, "first_off", parsed.firstOff);
  readObservation(input, "last_switch", parsed.lastSwitch);
  if (readInt(input, "off_count", number))
    parsed.offObservationCount = static_cast<std::uint32_t>(number);
  if (readInt(input, "on_count", number))
    parsed.onObservationCount = static_cast<std::uint32_t>(number);
  readEnum(input, "confirm", kConfirmTokens, 6, parsed.confirmState);
  if (readInt(input, "confirmed_ms", number))
    parsed.confirmedAtMs = static_cast<std::uint32_t>(number);
  readEnum(input, "stop_source", kStopTokens, 7, parsed.stopSource);
  readEnum(input, "snooze_source", kSnoozeTokens, 4, parsed.snoozeSource);
  if (readInt(input, "active_before", number)) parsed.activeOccurrenceBefore = number;
  if (readInt(input, "active_after", number)) parsed.activeOccurrenceAfter = number;
  if (readInt(input, "handled_before", number))
    parsed.handledOccurrenceBefore = number;
  if (readInt(input, "handled_after", number)) parsed.handledOccurrenceAfter = number;

  record = parsed;
  return true;
}

}  // namespace alarmaudit
