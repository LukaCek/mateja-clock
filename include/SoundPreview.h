#pragma once
#include <cstdint>

namespace soundpreview {
// A TLS worker may already be unwinding; don't turn an otherwise valid
// preview into an intermittent failure after only two seconds.
constexpr uint32_t kQueueTimeoutMs = 10000;
constexpr uint32_t kSelectionGraceMs = 12000;
// Briefly keep the notification socket released across successive selections.
// No indefinite pause if the user leaves this screen open.
class SelectionGrace {
 public:
  void note(uint32_t now){active_=true;at_=now;}
  bool active(uint32_t now,bool installedScreen)const{
    return installedScreen&&active_&&now-at_<kSelectionGraceMs;
  }
 private:
  bool active_=false;uint32_t at_=0;
};
constexpr uint32_t kPlaybackLimitMs = 8000;

enum class PendingAction { Wait, Begin, Cancel, Timeout };

// Nonblocking request window while existing network owners unwind. No
// pending preview may begin once an alarm or another exclusive owner wins.
class Request {
 public:
  void queue(uint32_t now) { pending_ = true; failed_ = false; queuedAt_ = now; }
  void cancel() { pending_ = false; failed_ = false; }
  void fail() { pending_ = false; failed_ = true; }
  void began() { pending_ = false; failed_ = false; }
  bool pending() const { return pending_; }
  bool failed() const { return failed_; }
  PendingAction poll(uint32_t now, bool allowed, bool ready) const {
    if (!pending_) return PendingAction::Wait;
    if (!allowed) return PendingAction::Cancel;
    if (now - queuedAt_ >= kQueueTimeoutMs) return PendingAction::Timeout;
    return ready ? PendingAction::Begin : PendingAction::Wait;
  }
 private:
  bool pending_ = false;
  bool failed_ = false;
  uint32_t queuedAt_ = 0;
};

// Separate from alarm lifecycle and audit. Duration is wrap safe and starts
// before opening the source, so file/DAC initialization consumes its budget.
class Window {
 public:
  void start(uint32_t now) { active_ = true; startedAt_ = now; }
  void stop() { active_ = false; }
  bool active() const { return active_; }
  bool expired(uint32_t now) const { return active_ && now - startedAt_ >= kPlaybackLimitMs; }
 private:
  bool active_ = false;
  uint32_t startedAt_ = 0;
};
}
