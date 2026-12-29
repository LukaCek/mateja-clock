#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace ntfyowner {
enum class Event : uint8_t { None, Record, AckOk, AckFailed, InvalidCheckpoint };
class EventSlot {
 public:
  Event peek() const { return event_.load(std::memory_order_acquire); }
  bool publish(Event event) {
    if (event == Event::None) return false;
    Event expected = Event::None;
    return event_.compare_exchange_strong(expected, event, std::memory_order_release);
  }
  void consumed() { event_.store(Event::None, std::memory_order_release); }
 private:
  std::atomic<Event> event_{Event::None};
};

// Deliberately fail-closed on the stock SDK. 51,076 B was consumed by an
// INCOMPLETE loop-stack handshake. Round up; do not call this a qualified
// successful-handshake or audible-start budget. No physical RAM is reserved.
constexpr uint32_t kTlsWorkingEstimate = 52U * 1024U;
constexpr uint32_t kNewClientAllowance = 2304;
constexpr uint32_t kWavInputBytes = 16000;
constexpr uint32_t kAudioAncillaryEstimate = 2048;
constexpr uint32_t kSafetyMargin = 4096;
constexpr int kPreAlarmMinutes = 5;
inline uint32_t requiredFree(uint32_t additionalAudioBytes) {
  return kTlsWorkingEstimate + kNewClientAllowance + additionalAudioBytes + kSafetyMargin;
}
inline bool admitHandshake(uint32_t free, uint32_t largest, uint32_t audioBytes) {
  const uint32_t largestNeed = audioBytes > 16717 ? audioBytes : 16717;
  return free >= requiredFree(audioBytes) && largest >= largestNeed + 32;
}
// An intentional long offline interval needs a server replay anchor. A
// legacy empty inbox would otherwise reconnect using since=latest.
inline bool canPowerPark(uint32_t channel,const char* checkpoint){return channel!=0||(checkpoint&&*checkpoint);}
inline bool alarmGuard(bool timeValid, bool alarmActive, int minutesUntilAlarm) {
  return !timeValid || alarmActive || minutesUntilAlarm <= kPreAlarmMinutes;
}
inline bool admitWavStartup(uint32_t free, uint32_t largest, bool inputRetained) {
  const uint32_t extra = kAudioAncillaryEstimate + (inputRetained ? 0 : kWavInputBytes);
  const uint32_t contiguous = inputRetained ? kAudioAncillaryEstimate : kWavInputBytes;
  return free >= extra + kSafetyMargin && largest >= contiguous + 32;
}

// Underlying calls can block; the predicate is checked BETWEEN calls. A short
// write is progress, not success for the whole request. Zero progress is fatal.
template <class Client, class Continue>
bool writeAll(Client& client, const uint8_t* data, std::size_t length, Continue allowed) {
  std::size_t sent = 0;
  while (sent < length) {
    if (!allowed()) return false;
    const std::size_t n = client.write(data + sent, length - sent);
    if (n == 0 || n > length - sent) return false;
    sent += n;
  }
  return true;
}
}  // namespace ntfyowner
