#pragma once
#include <Arduino.h>
#include <WiFiClientSecure.h>
#include <atomic>
#include "LazyNetworkClient.h"
#include "MessageService.h"
#include "NtfyOwnerPolicy.h"
#include "NtfyChunkSize.h"
#include "OwnedSecureClient.h"

// One firmware-lifetime actor. Only taskEntry/run and worker* methods may touch
// tls_. Public methods run on loopTask and exchange bounded mailboxes only.
// MessageService and all SD/checkpoint/UI work remain on loopTask.
class NtfyClient {
 public:
  struct Config {
    const char* baseUrl;
    const char* inboxTopic;
    const char* ackTopic;
    const char* token;
    const char* caCert;
    uint32_t channel = 0;
  };
  enum class StreamState : uint8_t {
    kIdle, kConnecting, kAwaitHeader, kChunkSize, kChunkData, kChunkCrLf, kFinished
  };
  enum class AckPhase : uint8_t { kIdle, kConnecting, kPublishing, kDone };
  NtfyClient() = default;
  NtfyClient(const NtfyClient&) = delete;
  NtfyClient& operator=(const NtfyClient&) = delete;
  void begin(const Config& config, MessageService& store);
  bool parked() const { return !task_ || (paused() && parked_.load() && quiescent()); }
  void reload(const Config& config);
  void update(bool wifiConnected, bool storageAllowed = true);
  void setPaused(bool value) {
    portENTER_CRITICAL(&admissionMux_);
    paused_.store(value);
    portEXIT_CRITICAL(&admissionMux_);
  }
  bool paused() const { return paused_.load(); }
  bool hasCatchupAnchor(){
    portENTER_CRITICAL(&checkpointMux_);
    const bool ready=ntfyowner::canPowerPark(config_.channel,checkpoint_);
    portEXIT_CRITICAL(&checkpointMux_);
    return ready;
  }
  // Optional unattended work must not create receive gaps on legacy links.
  bool canParkForOptionalMaintenance(){return !task_ || hasCatchupAnchor();}
  bool quiescent() const { return quiescent_.load(); }
  void reconnectNow() { restart_.store(true); }
  void requestAck() { ackRequested_ = true; }
  void setAudioMemoryRequirement(uint32_t bytes) { audioBytes_.store(bytes); }
  bool ackBusy() const { return ackReady_.load(); }
  StreamState streamState() const { return streamState_.load(); }
  AckPhase ackPhase() const { return ackPhase_.load(); }
  bool streamActive() const {
    const auto s = streamState(); return s != StreamState::kIdle && s != StreamState::kConnecting;
  }
  bool lastSyncFailed() const { return lastSyncFailed_.load(); }
  void clearSyncFailed() { lastSyncFailed_.store(false); }
  const char* stateName() const;
  void printStatus() const;
  void sampleHeapDiagnostics(); // Existing touch task: metrics only, no client access.
  // Obsolete loop-owned/shallow-assignment experiment is intentionally inert.
  bool startLifecycleTest(uint8_t, bool) { return false; }
  bool lifecycleTestActive() const { return false; }

 private:
  static void taskEntry(void* context);
  void run();
  bool interrupted() const;
  bool workerConnect(char host[128], bool ack);
  bool workerWrite(const char* bytes, std::size_t length);
  void workerClose();
  void workerReconnect(bool failed);
  void workerStartStream();
  void workerPumpStream();
  void workerByte(uint8_t value);
  void workerStartAck();
  void workerPumpAck();
  void workerFinishAck(bool success);
  void consumeRecord();
  void publishCheckpoint();

  Config config_{}; // Immutable after begin, points to firmware-lifetime storage.
  MessageService* store_ = nullptr;
  TaskHandle_t task_ = nullptr;
  std::atomic<bool> parked_{false};
  portMUX_TYPE checkpointMux_ = portMUX_INITIALIZER_UNLOCKED;
  portMUX_TYPE admissionMux_ = portMUX_INITIALIZER_UNLOCKED;
  char checkpoint_[messagelogic::kMaxIdBytes] = {};
  struct AckCommand {
    char id[messagelogic::kMaxIdBytes];
    char preview[64];
  } ackCommand_{}; // Main writes before ackReady; worker reads until result consumed.
  std::atomic<bool> paused_{true}, wifi_{false}, restart_{false}, quiescent_{true};
  std::atomic<bool> ackReady_{false}, lastSyncFailed_{false}, diagnosticStop_{false};
  std::atomic<bool> connecting_{false}, memoryBlocked_{false};
  std::atomic<uint32_t> audioBytes_{ntfyowner::kWavInputBytes + ntfyowner::kAudioAncillaryEstimate};
  std::atomic<uint32_t> stackMinimum_{0}, minFree_{UINT32_MAX}, minLargest_{UINT32_MAX};
  std::atomic<uint32_t> minLargest8_{UINT32_MAX};
  std::atomic<StreamState> streamState_{StreamState::kIdle};
  std::atomic<AckPhase> ackPhase_{AckPhase::kIdle};
  std::atomic<unsigned> statusCode_{0};
  ntfyowner::EventSlot event_;

  // Main-only state. No worker reads MessageService or index positions.
  bool ackRequested_ = false;
  uint32_t ackRetryAtMs_ = 0, ackBackoffMs_ = 0, ackSentCount_ = 0, ackFailCount_ = 0;

  // Worker-only from here. One scratch workspace: ownership is transferred
  // to main while Event::Record is pending. Body is reused only after draining
  // that event; after POST writes it becomes the response-line buffer.
  LazyNetworkClient<OwnedSecureClient> tls_{NetworkOwner::Ntfy};
  char scratch_[messagelogic::kMaxLineBytes + 128] = {};
  std::size_t recordLength_ = 0;
  bool chunked_ = false, statusOk_ = false, recordOversize_ = false;
  uint32_t chunkRemaining_ = 0, lastDataMs_ = 0, headerStartedMs_ = 0;
  NtfyChunkSize chunkSize_;
  uint32_t reconnectAtMs_ = 0, reconnectBackoffMs_ = 0, ackDeadlineMs_ = 0;
};
