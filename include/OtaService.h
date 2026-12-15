#pragma once

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include "LazyNetworkClient.h"
#include "OwnedSecureClient.h"
#include "OwnedHttpClient.h"

#include <cstddef>
#include <cstdint>
#include <atomic>
#include <memory>
#include "MelodyUpload.h"

#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>

#include "OtaLogic.h"
#include "PortalOtaPolicy.h"

class OtaService {
 public:
  struct Conditions {
    bool wifiConnected = false;
    bool timeValid = false;
    bool alarmActive = false;
    bool alarmAudioPlaying = false;
    bool rebootSafe = false;
  };

  void begin(bool sdMounted);
  void markSetupHealthy(bool healthy);
  void update(const Conditions& conditions);
  void updateLocalHealth() { updateFirstBootHealth(); }

  bool requestCheck();
  bool setRepository(const char* repository);
  const char* repository() const { return configured_ ? repository_ : ""; }
  const char* status() const { return portalRequest_.active() ? "waiting_wifi" : stateName(state_); }
  const char* available() const { return availableVersion_; }
  const char* error() const { return lastError_; }
  bool requestUpdate();
  bool requestMelodySync();
  bool canQueuePortalRequest() const;
  bool queuePortalRequest(portalota::Action action);
  void tickPortalRequest(const Conditions&, bool stationRestored);
  void cancelPortalRequest();
  void printStatus() const;

  otalogic::OtaState state() const { return state_; }
  bool busy() const;
  bool needsNetworkExclusivity() const { return requestPending_ || busy(); }
  bool rebootPending() const;

 private:
  bool loadRepository(bool sdMounted);
  void startConnection(bool firmware);
  static void connectTask(void* context);
  void finishConnection(const Conditions& conditions);
  bool beginManifest();
  void pumpManifest(const Conditions& conditions);
  void processManifest();
  void processMelodyManifest();
  void nextMelody();
  bool beginMelodyDownload();
  void pumpMelodyDownload(const Conditions& conditions);
  void finishMelodyDownload();
  bool beginFirmwareDownload();
  void pumpFirmwareDownload(const Conditions& conditions);
  const char* openUrl(const char* initialUrl, std::uint32_t expectedSize,
                      bool requireLength);
  bool allowedUrl(const char* url) const;
  void finishDownload();
  void abortDownload(const char* reason, bool cancelled);
  void fail(const char* reason);
  void closeHttp();
  void updateFirstBootHealth();
  static const char* stateName(otalogic::OtaState state);
  static const char* imageStateName(esp_ota_img_states_t state);

  char repository_[96] = {0};
  char manifestUrl_[256] = {0};
  char firmwareUrl_[256] = {0};
  struct MelodyEntry {
    uint8_t slot=0;
    uint32_t size=0;
    char sha[65]={0};
  };
  struct MelodySession {
    MelodyEntry entries[5];
    uint8_t count=0,next=0,downloaded=0,skipped=0;
    bool file=false,nextPending=false;
    char version[24]={0},url[256]={0};
    uint8_t buffer[alarmmelody::chunkBytes];
    size_t buffered=0;
    MelodyUpload upload;
  };
  std::unique_ptr<MelodySession> melodies_;
  bool sdMounted_=false;
  bool melodySyncAfterOta_=false;
  bool configured_ = false;
  bool installRequested_ = false;
  bool requestPending_ = false;
  // Only the temporary connector touches HTTP/TLS until it publishes done.
  // Loop owns policy, OTA state, flash, the body pump and boot selection.
  bool connecting_ = false, firmwareConnection_ = false;
  std::atomic<bool> connectionDone_{false}, cancelConnection_{false};
  const char* connectionError_ = nullptr;
  const char* cancelReason_ = nullptr;
  portalota::Deferred portalRequest_;
  char manifestJson_[2049] = {0};
  std::uint32_t manifestExpected_ = 0;
  std::uint32_t manifestReceived_ = 0;

  otalogic::OtaState state_ = otalogic::OtaState::kIdle;
  otalogic::Manifest manifest_;
  char availableVersion_[otalogic::kMaxVersionBytes] = {0};
  char lastError_[128] = {0};

  LazyNetworkClient<OwnedSecureClient> tls_{NetworkOwner::Ota};
  OwnedHttpClient http_;
  WiFiClient* stream_ = nullptr;
  const esp_partition_t* target_ = nullptr;
  esp_ota_handle_t otaHandle_ = 0;
  bool otaOpen_ = false;
  std::uint32_t received_ = 0;
  std::uint32_t lastDataMs_ = 0;
  mbedtls_sha256_context sha_;
  bool shaOpen_ = false;

  bool pendingVerify_ = false;
  bool setupHealthKnown_ = false;
  bool setupHealthy_ = false;
  std::uint32_t healthStartedMs_ = 0;
  std::uint32_t healthyLoops_ = 0;
};
