#pragma once

#include <cstddef>
#include <cstdint>

// Compact, persistent lifecycle record for a single alarm occurrence. The CYD
// keeps only the most recent record at /clock/alarm_audit.json so that a missed
// or silently-consumed scheduled alarm can be diagnosed after the fact. Pure
// (Arduino-free) so it is host-testable.
//
// The record answers, for the last occurrence: what triggered Ringing, whether
// audio actually started, what the physical switch was doing, which confirmation
// state machine decision was reached, and exactly which source ended (or
// snoozed) the alarm.
namespace alarmaudit {

// Upper bound on the single-line serialized record. Keep device buffers in
// sync with this constant.
constexpr std::size_t kMaxRecordBytes = 1280;

enum class Origin : std::uint8_t { None, Scheduled, Test };

enum class StopSource : std::uint8_t {
  None,
  Touch,
  Serial,
  PhysicalButton,
  ConfirmedPhysicalSwitch,
  GiftReset,
  FullReset,
};

enum class SnoozeSource : std::uint8_t {
  None,
  Touch,
  Serial,
  PhysicalButton,
};

enum class ConfirmState : std::uint8_t {
  NotApplicable,
  Idle,
  Pending,
  ConfirmedSwitch,
  BounceRejected,
  TimedOut,
};

struct SwitchObservation {
  bool valid = false;
  std::uint32_t sequence = 0;
  std::uint32_t atMs = 0;
  bool on = false;
  bool fromStatus = false;
};

struct Record {
  std::int64_t occurrenceKey = 0;
  Origin origin = Origin::None;
  int scheduledYear = 0;
  int scheduledMonth = 0;
  int scheduledDay = 0;
  int scheduledHour = 0;
  int scheduledMinute = 0;

  bool eligibleEnabled = false;
  bool eligibleDay = false;
  bool eligibleTimeValid = false;
  bool eligibleGate = false;

  bool rang = false;
  std::uint32_t ringingEntryAtMs = 0;

  char workerState[16] = {0};
  std::uint32_t workerToken = 0;

  bool photoCancelRequested = false;
  std::uint32_t photoCancelRequestedAtMs = 0;
  bool photoCancelResultKnown = false;
  bool photoCancelResultQuiescent = false;
  std::uint32_t photoCancelResultAtMs = 0;

  char sdArbiterState[24] = {0};

  bool melodyRequested = false;
  std::uint32_t melodyRequestedAtMs = 0;
  // True only once the delayed-fallback melody actually began.
  bool melodyStarted = false;
  std::uint32_t melodyStartedAtMs = 0;

  bool wavRequested = false;
  std::uint32_t wavRequestedAtMs = 0;
  bool wavConnected = false;
  std::uint32_t wavConnectedAtMs = 0;
  bool wavProved = false;
  std::uint32_t wavProvedAtMs = 0;
  char wavFailure[32] = {0};
  // Final audible path: "wav", "fallback_after_wav_timeout", or "" when the
  // episode ended (or is still) inside the silent WAV/deferral window.
  char audioPath[32] = {0};
  // Recognition -> first audible sound, ms. 0 until any audio starts.
  std::uint32_t firstAudibleMs = 0;

  SwitchObservation firstOff;
  SwitchObservation lastSwitch;
  std::uint32_t offObservationCount = 0;
  std::uint32_t onObservationCount = 0;
  ConfirmState confirmState = ConfirmState::NotApplicable;
  std::uint32_t confirmedAtMs = 0;

  StopSource stopSource = StopSource::None;
  SnoozeSource snoozeSource = SnoozeSource::None;

  std::int64_t activeOccurrenceBefore = 0;
  std::int64_t activeOccurrenceAfter = 0;
  std::int64_t handledOccurrenceBefore = 0;
  std::int64_t handledOccurrenceAfter = 0;
};

const char* originName(Origin origin);
const char* originToken(Origin origin);
bool parseOrigin(const char* token, Origin& origin);

const char* stopSourceName(StopSource source);
const char* stopSourceToken(StopSource source);
bool parseStopSource(const char* token, StopSource& source);

const char* snoozeSourceName(SnoozeSource source);
const char* snoozeSourceToken(SnoozeSource source);
bool parseSnoozeSource(const char* token, SnoozeSource& source);

const char* confirmStateName(ConfirmState state);
const char* confirmStateToken(ConfirmState state);
bool parseConfirmState(const char* token, ConfirmState& state);

// Serializes to a single-line JSON object. Returns false when the buffer is too
// small. String fields are internal constants with no quotes or escapes.
bool serialize(const Record& record, char* output, std::size_t size);

// Parses a record produced by serialize(). Unknown keys are ignored so the
// schema can grow without breaking older readers.
bool parse(const char* input, Record& record);

}  // namespace alarmaudit
