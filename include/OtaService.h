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

#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>

#include "OtaLogic.h"
#include "OtaTransferProgress.h"
#include "SoundCatalog.h"
#include <memory>
#include "PortalOtaPolicy.h"

class OtaService {
 public:
  struct Conditions {
    bool wifiConnected = false;
    bool timeValid = false;
    bool alarmActive = false;
    bool alarmAudioPlaying = false;
    bool rebootSafe = false;
    bool autoSafe = false;
  };

  void begin(bool sdMounted);
  void markSetupHealthy(bool healthy);
  void update(const Conditions& conditions);
  void updateLocalHealth() { updateFirstBootHealth(); }

  bool requestCheck();
  bool requestAutoCheck(uint32_t epoch);
  bool automaticTransferActive() const { return automatic_&&(requestPending_||busy()||rebootPending()); }
  bool setRepository(const char* repository);
  const char* repository() const { return configured_ ? repository_ : ""; }
  const char* status() const { return portalRequest_.active() ? "waiting_wifi" : stateName(state_); }
  const char* available() const { return availableVersion_; }
  const char* soundAvailable() const { return soundVersion_; }
  const char* error() const { return lastError_; }
  const char* soundResult() const { return soundResult_; }
  bool soundRequestActive() const { return soundMode_; }
  bool requestUpdate();
  otatransfer::Progress transferProgress() const;
  bool cancelTransfer();
  bool requestSound(const char* id);
  bool requestCatalog();
  size_t catalogCount() const { return catalog_ ? catalog_->count : 0; }
  const soundlogic::CatalogEntry* catalogEntry(size_t i) const {
    return catalog_ && i<catalog_->count ? &catalog_->entries[i] : nullptr;
  }
  const char* catalogTitle(const char* id) const {
    auto entry=catalog_?catalog_->find(id):nullptr; return entry?entry->title:nullptr;
  }
  soundlogic::CatalogFreshness catalogFreshness() const { return catalogFreshness_; }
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
  bool beginFirmwareDownload();
  void pumpFirmwareDownload(const Conditions& conditions);
  const char* openUrl(const char* initialUrl, std::uint32_t expectedSize,
                      bool requireLength);
  bool allowedUrl(const char* url) const;
  void finishDownload();
  void commitDownload();
  void abortDownload(const char* reason, bool cancelled);
  void fail(const char* reason);
  void closeHttp();
  void updateFirstBootHealth();
  static const char* stateName(otalogic::OtaState state);
  static const char* imageStateName(esp_ota_img_states_t state);

  char repository_[96] = {0};
  char manifestUrl_[256] = {0};
  char firmwareUrl_[256] = {0};
  bool configured_ = false;
  bool soundMode_ = false, catalogMode_ = false;
  std::unique_ptr<soundlogic::Catalog> catalog_;
  std::unique_ptr<char[]> catalogJson_;
  soundlogic::CatalogEntry pinnedSound_{};
  soundlogic::CatalogFreshness catalogFreshness_=soundlogic::CatalogFreshness::None;
  char catalogUrl_[256]{};
  bool catalogCacheCurrentValid_=false;
  void loadCatalogCache();
  bool cacheCatalog(const char* json,size_t length);
  void processCatalog();
  void staleCatalog();
  char soundVersion_[otalogic::kMaxVersionBytes]{};
  const char* soundResult_="";
  char soundId_[32]{}, soundManifestUrl_[256]{}, soundUrl_[256]{}, soundPath_[96]{};
  void processSoundManifest();
  bool beginSound();
  void finishSound();
  bool automatic_ = false, autoApproval_ = false;
  char autoUrl_[256]{};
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
  uint8_t finalizing_ = 0;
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
