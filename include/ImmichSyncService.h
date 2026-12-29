#pragma once

#include <Arduino.h>
#include <HTTPClient.h>
#include <SD.h>
#include <WiFiClientSecure.h>
#include "LazyNetworkClient.h"
#include "OwnedSecureClient.h"
#include "OwnedHttpClient.h"
#include "TransientAssetIds.h"

#include "ImmichConfig.h"
#include "ImmichSyncLogic.h"
#include "PhotoProcessingWorker.h"
#include "PhotoProcessingRetry.h"

class PhotoService;

// Runtime state is versioned NDJSON at /clock/immich_sync.json. Line one is
// {"version":1,"last_successful_remote_count":N,"records":N}; following
// lines are {"id":"...","version":"sha256","filename":"photo_NNNN.jpg"}.
class ImmichSyncService {
 public:
  static bool completeCachedMembership(const char* path,uint16_t expected,const char* id,bool& present);
  enum class RequestReason : uint8_t {
    kManual,
    kAnniversary,
    kInvitationRefresh,
  };

  struct Completion {
    uint32_t sequence = 0;
    RequestReason reason = RequestReason::kManual;
    bool success = false;
    bool changed = false;
    uint16_t remoteCount = 0;
    uint16_t newCount = 0;
    const char* error = "none";
  };

  struct Conditions : immichsync::SafetyConditions {
    bool abortNow = false;
    bool browsing = false;
    bool invitationVisible = false;
  };

  explicit ImmichSyncService(PhotoService& photos);
  void begin(bool sdMounted);
  void reloadSettings(const immichconfig::Config& verified) {
    adoptRemoteRequested_ = adoptMode_ = false;
    config_ = verified;
    config_.version = 1;
    config_.valid = configured_ = true;
  }
  const char* syncError() const { return lastError_; }
  uint32_t lastSuccessMs() const { return lastSyncMs_; }
  void update(const Conditions& conditions, bool otaExclusive);
  void requestSync();
  bool requestSync(RequestReason reason);
  bool requestAdoptRemote();
  bool abortForReset();
  void requestProcessingCancel(const char* reason);
  bool processingActive() const;
  // Includes the pre-worker allocation window: NTFY must release its TLS
  // buffers before the worker task stack is created.
  bool needsProcessingMemoryExclusivity() const;
  bool processingQuiescent() const;
  PhotoProcessingWorker::State workerState() const;
  const char* workerStateName() const;
  static const char* workerStateName(PhotoProcessingWorker::State state);
  BaseType_t workerCore() const;
  UBaseType_t workerPriority() const;
  uint32_t workerJobToken() const { return processingJobToken_; }
  bool workerResultAvailable() const { return workerResultAvailable_; }
  const PhotoProcessingWorker::Result& workerDiagnostics() const {
    return workerResult_;
  }
  bool processingCancelPending() const { return processingCancelPending_; }
  bool terminalStorageFault() const { return storageFaultThisSession_; }
  uint32_t lastProcessingCancelMs() const { return lastProcessingCancelMs_; }
  uint32_t lastProcessingMs() const { return lastProcessingMs_; }
  uint32_t workerStackMinimumBytes() const { return workerStackMinimumBytes_; }
  void setWorkerDevelopmentDelay(PhotoProcessingWorker::State phase,
                                 uint32_t delayMs);
  bool requestWorkerSelfTest(uint16_t activePhotoNumber = 1);
  bool requestWorkerFileSelfTest(const char* inputPath);
  bool requestWorkerStageSelfTest(const char* inputPath,
                                   PhotoProcessingWorker::DevelopmentStage stage);
  // Development diagnostic: cancel a cached-file self-test only once it has
  // entered the requested real processing phase. It never invokes alarm/audio
  // state and is unavailable from production command handling.
  bool requestWorkerPhaseCancellation(const char* inputPath,
                                      PhotoProcessingWorker::State phase);
  bool renderWorkerSelfTest();
  // RAM-only development isolation. It suppresses only automatically-due
  // metadata polls; manual !photos sync semantics and all alarm guards remain.
  void setMaintenanceIsolation(bool enabled);
  bool maintenanceIsolation() const { return maintenanceIsolation_; }
  // Development-only caller exposes this only in the diagnostic build. This
  // performs one authenticated GET and parses a minimal response in RAM; it
  // never enters the sync, staging, download, or activation state machine.
  bool requestDiagnosticReadOnlyProbe();
  bool requestDevelopmentBusy(const char* phase);
  void printStatus() const;

  bool active() const;
  const Completion& completion() const { return completion_; }
  const char* newAssetId(uint16_t index) const;
  // Caller has copied completion IDs into the atomic anniversary state.
  void releaseCompletionIds() { transactionNewIds_.clear(); }
  uint16_t progressAssetIndex() const { return recordIndex_; }
  uint16_t progressAssetCount() const { return remoteCount_; }
  bool initialAnniversaryActive() const {
    return active() && activeReason_ == RequestReason::kAnniversary;
  }
  // Metadata has no decoder ownership; its file operations use SdArbiter.
  bool galleryDecoderAvailable() const { return fetching_ || processingQuiescent(); }
  bool pending() const {
    return requestPending_ || workerSelfTestRequested_;
  }
  bool ownsNetwork() const {
    return active() || processingActive() || workerSelfTestRequested_ ||
           diagnosticReadOnlyProbePending_;
  }

  static bool recoverStorage();

 private:
  enum class Phase : uint8_t {
    kIdle, kAlbum, kMetadata, kPrepare, kDownload, kProcess, kActivate
  };

  bool loadConfig();
  bool startFetch();
  void finishFetch();
  bool startDownload();
  bool fetching_ = false;
  uint16_t fetchedCount_ = 0;
  char fetchError_[64] = "none";
  bool fetchAlbum();
  bool fetchMetadataPage();
  bool fetchEditDigest(const char* assetId, char digest[65]);
  bool prepareStage();
  bool compareNextRecord();
  File comparison_;
  uint16_t compared_ = 0;
  bool beginNextRecord();
  void pumpDownload(const Conditions& conditions);
  bool finishDownload();
  bool processDownloaded(const Conditions& conditions);
  bool submitProcessing();
  bool startWorkerSelfTest();
  void cleanupProcessingFiles(bool removeDownload = true);
  uint16_t retryCheckCount_ = 0;
  photoretry::Failure retryCheck_;
  enum class Publication : uint8_t {
    Manifest, Staged, Prepare, MoveOld, MoveNew, Promote, Active, Reload, Cleanup, Done
  };
  Publication publication_ = Publication::Manifest;
  uint16_t checked_ = 0;
  uint32_t publicationStart_ = 0;
  bool activate();
  void completeNoChange();
  void deferActive(const char* reason);
  void fail(const char* error);
  void closeHttp();
  bool openGet(const char* path, const char* expectedType = nullptr);
  bool postJson(const char* path, const char* body);

  PhotoService& photos_;
  PhotoProcessingWorker processingWorker_;
  PhotoProcessingWorker::Result workerResult_;
  immichconfig::Config config_;
  Phase phase_ = Phase::kIdle;
  bool configured_ = false;
  bool requestPending_ = false;
  RequestReason requestReason_ = RequestReason::kManual;
  RequestReason activeReason_ = RequestReason::kManual;
  // Adopt-remote transaction. adoptRemoteRequested_ is the consumed once by
  // the next sync cycle start; adoptMode_ lives exactly as long as that cycle.
  // Both are RAM-only: success, failure, cancel, reset, reboot and OTA all
  // clear them, so no persistent force mode can ever exist.
  bool adoptRemoteRequested_ = false;
  bool adoptMode_ = false;
  uint32_t lastSyncMs_ = 0;
  char albumId_[48] = {0};
  unsigned localReconcileSlot_=0;
  uint16_t remoteCount_ = 0;
  uint16_t localCount_ = 0;
  uint16_t page_ = 1;
  uint16_t accumulated_ = 0;
  uint16_t recordIndex_ = 0;
  uint16_t changed_ = 0;
  uint16_t downloaded_ = 0;
  uint16_t processed_ = 0;
  uint16_t transactionNewCount_ = 0;
  TransientAssetIds<immichsync::kMaxAssets, immichsync::kMaxAssetIdBytes>
      transactionNewIds_;
  Completion completion_;
  uint16_t lastSuccessfulRemoteCount_ = 0;
  // Set only for the current sync transaction when the atomically-promoted
  // local generation predates kPhotoPipelineVersion.
  bool pipelineMigration_ = false;
  bool terminalPage_ = false;
  bool currentNeedsDownload_ = false;
  char currentId_[48] = {0};
  char currentVersion_[65] = {0};
  char currentFilename_[24] = {0};
  char processingPartPath_[128] = {0};
  char processingRasterPath_[128] = {0};
  char processingCancelReason_[64] = {0};
  char lastError_[64] = "none";
  uint32_t processingJobToken_ = 0;
  uint32_t lastSubmittedWorkerToken_ = 0;
  uint32_t lastProcessingCancelMs_ = 0;
  uint32_t lastProcessingMs_ = 0;
  uint32_t workerStackMinimumBytes_ = 0;
  char incompatibleSourceId_[48] = {0};
  char incompatibleSourceVersion_[65] = {0};
  uint8_t processingAttempts_ = 0;
  uint32_t processingRetryAtMs_ = 0;
  bool storageFaultThisSession_ = false;
  bool workerStarted_ = false;
  bool workerResultAvailable_ = false;
  bool processingResultPending_ = false;
  bool processingCancelPending_ = false;
  bool workerSelfTestActive_ = false;
  bool workerSelfTestOutputReady_ = false;
  bool workerSelfTestRequested_ = false;
  bool workerDevelopmentBusy_ = false;
  bool diagnosticCancelArmed_ = false;
  PhotoProcessingWorker::State diagnosticCancelPhase_ =
      PhotoProcessingWorker::State::kIdle;
  uint32_t diagnosticCancelStartedMs_ = 0;
  uint32_t diagnosticCancelPhaseEnteredMs_ = 0;
  uint32_t diagnosticCancelObservedMs_ = 0;
  bool maintenanceIsolation_ = false;
  bool diagnosticReadOnlyProbePending_ = false;
  bool workerReclaimPending_ = false;
  uint32_t workerReclaimObservedMs_ = 0;
  uint16_t workerSelfTestPhoto_ = 1;
  char workerSelfTestInputPath_[128] = {0};
  char workerSelfTestPhase_[8] = {0};
  PhotoProcessingWorker::DevelopmentStage workerSelfTestStage_ =
      PhotoProcessingWorker::DevelopmentStage::kComplete;
  LazyNetworkClient<OwnedSecureClient> tls_{NetworkOwner::Immich};
  OwnedHttpClient http_;
  WiFiClient* stream_ = nullptr;
  File downloadFile_;
  uint32_t downloadExpected_ = 0;
  uint32_t downloadReceived_ = 0;
  uint32_t lastDataMs_ = 0;
  class DownloadValidator;
  DownloadValidator* validator_ = nullptr;
};
