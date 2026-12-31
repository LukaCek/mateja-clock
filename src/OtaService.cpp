#include "OtaService.h"
#include "AutoOtaPolicy.h"
#include "OtaAdmission.h"
#include "OtaHttpLifecycle.h"
#include <esp_heap_caps.h>
#include "DiagnosticLog.h"

#include "DeviceStore.h"
#include "SoundLogic.h"
#include "SoundPublish.h"
#include "SdArbiter.h"
#include <SD.h>
#include <new>
#include <esp_partition.h>
#include <esp_system.h>

#include <cstdio>
#include <cstring>

namespace {

constexpr std::size_t kMaxManifestBytes = 2048;
constexpr std::size_t kChunkBytes = 1024;
constexpr std::uint32_t kReadIdleTimeoutMs = 10000;
constexpr std::uint32_t kConnectTimeoutMs = 10000;
// NTFY on this board needed 11.145 s under idle-priority TLS; a
// physically qualified 15 s bound avoids mistaking slow crypto for loss.
constexpr unsigned kHandshakeTimeoutSeconds = 15;
constexpr unsigned kSocketTimeoutSeconds = 10;
constexpr auto kConnectorStackBytes = otaadmission::kStackBytes;
constexpr uint32_t kInternalCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
constexpr std::uint32_t kHealthDelayMs = 15000;
constexpr std::uint32_t kHealthLoops = 100;
constexpr unsigned kMaxRedirects = 5;

extern const uint8_t x509_crt_bundle_start[]
    asm("_binary_certs_x509_crt_bundle_bin_start");

bool extractRepository(const char* json, char* output, std::size_t capacity) {
  const char* key = std::strstr(json, "\"repository\"");
  if (key == nullptr) return false;
  const char* colon = std::strchr(key + 12, ':');
  if (colon == nullptr) return false;
  const char* start = colon + 1;
  while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') ++start;
  if (*start++ != '"') return false;
  const char* end = std::strchr(start, '"');
  if (end == nullptr) return false;
  const std::size_t length = static_cast<std::size_t>(end - start);
  if (length == 0 || length >= capacity) return false;
  const char* slash = static_cast<const char*>(std::memchr(start, '/', length));
  if (slash == nullptr || slash == start || slash == end - 1 ||
      std::memchr(slash + 1, '/', static_cast<std::size_t>(end - slash - 1)) != nullptr) {
    return false;
  }
  for (const char* cursor = start; cursor != end; ++cursor) {
    const char value = *cursor;
    if (!((value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') ||
          (value >= '0' && value <= '9') || value == '-' || value == '_' ||
          value == '.' || value == '/')) return false;
  }
  std::memcpy(output, start, length);
  output[length] = '\0';
  return true;
}

void bytesToHex(const unsigned char* input, std::size_t length, char* output) {
  static const char digits[] = "0123456789abcdef";
  for (std::size_t index = 0; index < length; ++index) {
    output[index * 2] = digits[input[index] >> 4];
    output[index * 2 + 1] = digits[input[index] & 0x0F];
  }
  output[length * 2] = '\0';
}

bool extractHost(const char* url, char* output, std::size_t capacity) {
  static const char prefix[] = "https://";
  if (url == nullptr || output == nullptr || capacity == 0 ||
      std::strncmp(url, prefix, sizeof(prefix) - 1) != 0) {
    return false;
  }
  const char* host = url + sizeof(prefix) - 1;
  const char* slash = std::strchr(host, '/');
  if (slash == nullptr || slash == host) return false;
  const std::size_t length = static_cast<std::size_t>(slash - host);
  if (length >= capacity) return false;
  std::memcpy(output, host, length);
  output[length] = '\0';
  return true;
}

}  // namespace

extern "C" bool verifyRollbackLater() { return true; }

void OtaService::begin(bool sdMounted) {
  configured_ = loadRepository(sdMounted);
  if(configured_ && sdMounted) loadCatalogCache();
  mbedtls_sha256_init(&sha_);

  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t imageState;
  pendingVerify_ = running != nullptr &&
      esp_ota_get_state_partition(running, &imageState) == ESP_OK &&
      imageState == ESP_OTA_IMG_PENDING_VERIFY;
  if (pendingVerify_) {
    healthStartedMs_ = millis();
    DIAG_PRINTLN("[OTA] first boot pending validation");
  }
  DIAG_PRINTF("[OTA] version=%s configured=%s slots=%u\n",
                MATEJA_CLOCK_VERSION, configured_ ? "yes" : "no",
                static_cast<unsigned>(esp_ota_get_app_partition_count()));
}

void OtaService::markSetupHealthy(bool healthy) {
  setupHealthKnown_ = true;
  setupHealthy_ = healthy;
}

bool storage::validRepository(const char* data, size_t length) {
  char json[256]{}, repository[96];
  if (length >= sizeof(json)) return false;
  memcpy(json, data, length);
  return extractRepository(json, repository, sizeof(repository));
}

bool OtaService::loadRepository(bool) {
  char json[256];
  const std::size_t read = storage::service(storage::Ota, json, sizeof(json)-1);
  json[read] = '\0';
  if (!extractRepository(json, repository_, sizeof(repository_))) return false;
  const int manifestLength = std::snprintf(
      manifestUrl_, sizeof(manifestUrl_),
      "https://github.com/%s/releases/latest/download/manifest.json", repository_);
  const int firmwareLength = std::snprintf(
      firmwareUrl_, sizeof(firmwareUrl_),
      "https://github.com/%s/releases/latest/download/mateja-clock.bin", repository_);
  return manifestLength > 0 && firmwareLength > 0 &&
      static_cast<std::size_t>(manifestLength) < sizeof(manifestUrl_) &&
      static_cast<std::size_t>(firmwareLength) < sizeof(firmwareUrl_);
}

bool OtaService::canQueuePortalRequest() const {
  return configured_ && !pendingVerify_ && !portalRequest_.active() &&
         !needsNetworkExclusivity() && !rebootPending();
}

bool OtaService::queuePortalRequest(portalota::Action action) {
  if (!canQueuePortalRequest() || !portalRequest_.queue(action, millis())) return false;
  soundMode_=catalogMode_=false;
  availableVersion_[0] = lastError_[0] = 0;
  Serial.printf("[OTA] portal request waiting for station action=%s\n",
                action == portalota::Action::Install ? "install" : "check");
  return true;
}

void OtaService::cancelPortalRequest() {
  if (!portalRequest_.active()) return;
  portalRequest_.take();
  abortDownload("setup reopened", true);
}

void OtaService::tickPortalRequest(const Conditions& c, bool stationRestored) {
  const auto decision = portalRequest_.next(millis(), stationRestored,
      c.wifiConnected, c.timeValid, c.alarmActive || c.alarmAudioPlaying, c.rebootSafe);
  if (decision == portalota::Decision::Wait) return;
  const auto action = portalRequest_.take();
  if (decision == portalota::Decision::Alarm) {
    abortDownload("alarm safety window active", true);
  } else if (decision == portalota::Decision::Timeout) {
    fail("Wi-Fi/time unavailable after setup");
  } else {
    const bool accepted = action == portalota::Action::Install ?
                          requestUpdate() : requestCheck();
    if (!accepted) fail("portal OTA request rejected");
  }
}

bool OtaService::requestCheck() {
  if (!canQueuePortalRequest()) return false;
  automatic_=autoApproval_=false;
  availableVersion_[0] = lastError_[0] = 0;
  soundMode_ = catalogMode_ = false; soundResult_="";
  installRequested_ = false;
  requestPending_ = true;
  return true;
}

bool OtaService::requestAutoCheck(uint32_t epoch){
  if(!canQueuePortalRequest()||!storage::reserveAutoOtaCheck(epoch)||!requestCheck())return false;
  automatic_=true;autoApproval_=false;return true;
}

bool OtaService::setRepository(const char* value) {
  if (!value || portalRequest_.active() || needsNetworkExclusivity() || rebootPending() ||
      strlen(value) >= sizeof(repository_) || strchr(value,'"') ||
      value[0]=='.' || strstr(value,"/../") || strstr(value,"//")) return false;
  const char* slash = strchr(value,'/');
  if (!slash || !strcmp(slash+1,".") || !strcmp(slash+1,"..")) return false;
  char json[128];
  int n = snprintf(json,sizeof(json),"{\"repository\":\"%s\"}",value);
  if (n <= 0 || size_t(n) >= sizeof(json) ||
      (storage::autoOtaEnabled()&&!storage::setAutoOtaEnabled(false)) ||
      !storage::upload("/clock/config/ota.json",json,n)) return false;
  configured_ = loadRepository(false);
  catalog_.reset(); catalogCacheCurrentValid_=false; catalogFreshness_=soundlogic::CatalogFreshness::None;
  if(configured_) loadCatalogCache();
  installRequested_ = false; soundResult_="";
  availableVersion_[0] = lastError_[0] = 0;
  state_ = otalogic::OtaState::kIdle;
  return configured_;
}

bool OtaService::requestUpdate() {
  if (!canQueuePortalRequest()) return false;
  automatic_=autoApproval_=false;
  availableVersion_[0] = lastError_[0] = 0;
  soundMode_ = catalogMode_ = false; soundResult_="";
  installRequested_ = true;
  requestPending_ = true;
  return true;
}

otatransfer::Progress OtaService::transferProgress() const {
  using namespace otatransfer;
  Progress p;
  // Portal check/install is a firmware operation even after a prior sound.
  if(portalRequest_.active()||(!soundMode_&&!catalogMode_&&requestPending_)){p.stage=Stage::Prepare;return p;}
  if(soundMode_||catalogMode_)return p;
  if(connecting_){p.stage=cancelConnection_?Stage::Cancelling:firmwareConnection_?Stage::Connect:Stage::Check;return p;}
  if(state_==otalogic::OtaState::kChecking){p.stage=Stage::Check;return p;}
  if(state_==otalogic::OtaState::kDownloading){p.stage=finalizing_==2?Stage::Install:finalizing_==1?Stage::Verify:Stage::Download;p.received=received_;p.total=manifest_.size;return p;}
  if(rebootPending()){p.stage=Stage::Ready;p.received=received_;p.total=manifest_.size;return p;}
  p.stage=state_==otalogic::OtaState::kFailed?Stage::Failed:state_==otalogic::OtaState::kCancelled?Stage::Cancelled:availableVersion_[0]?Stage::Checked:Stage::Idle;
  return p;
}

bool OtaService::cancelTransfer(){
  if(!otatransfer::cancellable(transferProgress().stage))return false;
  if(connecting_){cancelReason_="user cancelled";cancelConnection_=true;return true;}
  if(portalRequest_.active())portalRequest_.take();
  requestPending_=false;
  abortDownload("user cancelled",true);return true;
}

bool OtaService::requestSound(const char* id) {
  auto entry=catalog_?catalog_->find(id):nullptr;
  if (!canQueuePortalRequest() || !entry || catalogFreshness_!=soundlogic::CatalogFreshness::Live) return false;
  automatic_=autoApproval_=false;
  soundResult_=""; received_=0;
  pinnedSound_=*entry; catalogMode_=false;
  snprintf(soundId_, sizeof(soundId_), "%s", id);
  snprintf(soundManifestUrl_, sizeof(soundManifestUrl_),
      "https://github.com/%s/releases/download/alarm-sounds/sound-%s.json", repository_, id);
  snprintf(soundUrl_, sizeof(soundUrl_),
      "https://github.com/%s/releases/download/alarm-sounds/sound-%s.wav", repository_, id);
  soundMode_=true; soundPath_[0]=0;
  soundVersion_[0]=lastError_[0]=0;
  installRequested_=false; requestPending_=true;
  return true;
}

bool OtaService::requestCatalog() {
  if(!canQueuePortalRequest()) return false;
  automatic_=autoApproval_=false;
  snprintf(catalogUrl_,sizeof(catalogUrl_),
      "https://github.com/%s/releases/download/alarm-sounds/sound-index.json",repository_);
  catalogMode_=true; soundMode_=false; soundResult_=""; installRequested_=false;
  staleCatalog(); lastError_[0]=0; received_=0; requestPending_=true;
  return true;
}
void OtaService::staleCatalog() {
  catalogFreshness_=catalog_?soundlogic::CatalogFreshness::Cached:soundlogic::CatalogFreshness::None;
}
namespace {
constexpr char kCatalogPath[]="/clock/audio/.sound-index";
constexpr char kCatalogPrevious[]="/clock/audio/.sound-index.prev";
constexpr char kCatalogTemp[]="/clock/audio/.sound-index.tmp";
}
void OtaService::loadCatalogCache() {
  SdArbiter::Guard guard;
  if(!guard.acquired()) return;
  for(const char* path:{kCatalogPath,kCatalogPrevious}){
    auto f=SD.open(path,FILE_READ);
    const size_t total=f?f.size():0;
    const size_t prefix=strlen(repository_)+1;
    if(!f || total<=prefix || total>prefix+soundlogic::kCatalogBytes) {f.close();continue;}
    char repo[96]{};
    if(f.read(reinterpret_cast<uint8_t*>(repo),prefix)!=prefix||
       repo[prefix-1]!='\n'||memcmp(repo,repository_,prefix-1)){f.close();continue;}
    std::unique_ptr<char[]> json(new(std::nothrow) char[total-prefix+1]);
    std::unique_ptr<soundlogic::Catalog> parsed(new(std::nothrow) soundlogic::Catalog);
    if(!json||!parsed){f.close();return;}
    const size_t n=f.read(reinterpret_cast<uint8_t*>(json.get()),total-prefix);f.close();
    if(n!=total-prefix||memchr(json.get(),0,n))continue;
    json[n]=0;
    if(!soundlogic::parseCatalog(json.get(),*parsed))continue;
    catalog_=std::move(parsed);catalogCacheCurrentValid_=path==kCatalogPath;staleCatalog();return;
  }
}
bool OtaService::cacheCatalog(const char* json,size_t length) {
  SdArbiter::Guard guard;
  if(!guard.acquired())return false;
  if(SD.totalBytes()<SD.usedBytes()+length+4096U)return false;
  SD.remove(kCatalogTemp);
  auto f=SD.open(kCatalogTemp,FILE_WRITE);
  if(!f)return false;
  const size_t prefix=strlen(repository_);
  const bool wrote=f.write(reinterpret_cast<const uint8_t*>(repository_),prefix)==prefix &&
    f.write(uint8_t('\n'))==1 && f.write(reinterpret_cast<const uint8_t*>(json),length)==length;
  f.flush();f.close();
  f=SD.open(kCatalogTemp,FILE_READ);
  bool valid=wrote && f && f.size()==prefix+1+length;
  for(size_t i=0;valid&&i<prefix;++i) valid=f.read()==repository_[i];
  if(valid)valid=f.read()=='\n';
  uint8_t buf[128];
  for(size_t i=0;valid&&i<length;i+=sizeof(buf)){
    size_t n=min(sizeof(buf),length-i);
    valid=f.read(buf,n)==n&&!memcmp(buf,json+i,n);
  }
  f.close();
  if(!valid){SD.remove(kCatalogTemp);return false;}
  struct CacheStorage {
    bool exists(const char* p){return SD.exists(p);}
    bool remove(const char* p){return SD.remove(p);}
    bool rename(const char* a,const char* b){return SD.rename(a,b);}
  } sd;
  if(!soundlogic::publishCatalogCache(sd,kCatalogTemp,kCatalogPath,kCatalogPrevious,catalogCacheCurrentValid_)){
    SD.remove(kCatalogTemp);
    // The prior active may remain after a failed rotation; otherwise the
    // valid previous recovery record is left untouched.
    catalogCacheCurrentValid_=catalogCacheCurrentValid_ && SD.exists(kCatalogPath);
    return false;
  }
  catalogCacheCurrentValid_=true;
  return true;
}
void OtaService::processCatalog(){
  std::unique_ptr<soundlogic::Catalog> parsed(new(std::nothrow) soundlogic::Catalog);
  if(!parsed||!catalogJson_||memchr(catalogJson_.get(),0,manifestReceived_)){
    fail("catalog allocation/bytes invalid");return;
  }
  catalogJson_[manifestReceived_]=0;
  if(!soundlogic::parseCatalog(catalogJson_.get(),*parsed)){
    fail("catalog invalid");return;
  }
  if(catalog_){
    otalogic::SemVer oldVersion,newVersion;
    if(otalogic::parseSemVer(catalog_->version,oldVersion)&&
       otalogic::parseSemVer(parsed->version,newVersion)&&
       otalogic::compareSemVer(newVersion,oldVersion)<0){
      fail("catalog downgrade rejected");return;
    }
  }
  if(!cacheCatalog(catalogJson_.get(),manifestReceived_)){
    fail("catalog cache failed");return;
  }
  catalog_=std::move(parsed);catalogJson_.reset();
  catalogFreshness_=soundlogic::CatalogFreshness::Live;
  state_=otalogic::OtaState::kIdle;
  Serial.printf("[SOUND_CATALOG] version=%s count=%u\n",catalog_->version,unsigned(catalog_->count));
}
bool OtaService::busy() const {
  return state_ == otalogic::OtaState::kChecking ||
         state_ == otalogic::OtaState::kDownloading;
}

bool OtaService::rebootPending() const {
  return state_ == otalogic::OtaState::kReadyToReboot ||
         state_ == otalogic::OtaState::kRebootDeferred;
}

void OtaService::updateFirstBootHealth() {
  if (!pendingVerify_) return;
  ++healthyLoops_;
  if (setupHealthKnown_ && !setupHealthy_) {
    DIAG_PRINTLN("[OTA] local health failed; rolling back");
    esp_ota_mark_app_invalid_rollback_and_reboot();
    return;
  }
#ifdef MATEJA_OTA_FORCE_UNHEALTHY
  if (millis() - healthStartedMs_ >= 5000) {
    Serial.println("[OTA] forced unhealthy acceptance image; restarting");
    esp_restart();
  }
#endif
  if (setupHealthKnown_ && setupHealthy_ && healthyLoops_ >= kHealthLoops &&
      millis() - healthStartedMs_ >= kHealthDelayMs) {
    if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
      pendingVerify_ = false;
      DIAG_PRINTLN("[OTA] first boot validated");
    }
  }
}

void OtaService::update(const Conditions& conditions) {
  updateFirstBootHealth();
  if(!conditions.wifiConnected && catalogFreshness_==soundlogic::CatalogFreshness::Live) staleCatalog();

  if(automatic_&&!conditions.autoSafe){
    if(connecting_){cancelReason_="automatic safety window ended";cancelConnection_=true;}
    else if(requestPending_||busy()){requestPending_=false;abortDownload("automatic safety window ended",true);return;}
    else if(rebootPending()){state_=otalogic::OtaState::kRebootDeferred;return;}
  }
  if (connecting_) {
    finishConnection(conditions);
    return;
  }
  if ((conditions.alarmActive || conditions.alarmAudioPlaying || ((soundMode_ || catalogMode_) && !conditions.rebootSafe)) && busy()) {
    abortDownload("alarm started", true);
    return;
  }
  if (requestPending_) {
    requestPending_ = false;
    if (!configured_) { fail("repository not configured"); return; }
    if (!conditions.wifiConnected || !conditions.timeValid) {
      fail("Wi-Fi/time unavailable"); return;
    }
    if (conditions.alarmActive || conditions.alarmAudioPlaying ||
        !conditions.rebootSafe) {
      fail("alarm safety window active"); return;
    }
    startConnection(false);
    return;
  }
  if (state_ == otalogic::OtaState::kDownloading) {
    pumpFirmwareDownload(conditions);
    return;
  }
  if (state_ == otalogic::OtaState::kChecking) {
    pumpManifest(conditions);
    return;
  }
  if (rebootPending()) {
    if (!conditions.rebootSafe || conditions.alarmActive ||
        conditions.alarmAudioPlaying) {
      state_ = otalogic::OtaState::kRebootDeferred;
      return;
    }
    DIAG_PRINTLN("[OTA] rebooting into verified image");
    delay(100);
    esp_restart();
  }
}

void OtaService::startConnection(bool firmware) {
  state_ = otalogic::OtaState::kChecking;
  firmwareConnection_ = firmware;
  cancelReason_ = nullptr;
  cancelConnection_ = false;
  connectionDone_ = false;
  const auto free=heap_caps_get_free_size(kInternalCaps);
  const auto largest=heap_caps_get_largest_free_block(kInternalCaps);
  DIAG_PRINTF("[OTA] connector admission internal8=%u largest8=%u stack_bytes=%u\n",unsigned(free),unsigned(largest),unsigned(kConnectorStackBytes));
  if(!otaadmission::beforeTask(free,largest)){fail("connector memory unavailable");return;}
  connecting_ = true;
  // Idle priority permits core-0 idle watchdog service even during a TLS
  // handshake; this matches the physically exercised local-memory actor.
  if (xTaskCreatePinnedToCore(connectTask, "ota_connect", kConnectorStackBytes, this,
                              tskIDLE_PRIORITY, nullptr, 0) != pdPASS) {
    connecting_ = false;
    fail("connector allocation failed");
  }
}

void OtaService::connectTask(void* context) {
  auto& self = *static_cast<OtaService*>(context);
  self.connectionError_ = self.firmwareConnection_
      ? self.openUrl(self.soundMode_ ? self.soundUrl_ : self.automatic_ ? self.autoUrl_ : self.firmwareUrl_, self.manifest_.size, true)
      : self.openUrl(self.catalogMode_ ? self.catalogUrl_ : (self.soundMode_ ? self.soundManifestUrl_ : self.automatic_&&self.autoApproval_ ? self.autoUrl_ : self.manifestUrl_), 0, false);
  if (self.connectionError_ || self.cancelConnection_) self.closeHttp();
  self.connectionDone_.store(true, std::memory_order_release);
  vTaskDelete(nullptr);
}

void OtaService::finishConnection(const Conditions& c) {
  // Keep the exclusive reservation until the borrowed socket has been
  // handed back, even if a short alarm has already been dismissed.
  if (!cancelReason_) {
    if (c.alarmActive || c.alarmAudioPlaying) cancelReason_ = "alarm started";
    else if (!c.rebootSafe) cancelReason_ = "alarm safety window active";
    else if (!c.wifiConnected || !c.timeValid) cancelReason_ = "Wi-Fi/time lost";
    if (cancelReason_) cancelConnection_ = true;
  }
  if (!connectionDone_.load(std::memory_order_acquire)) return;
  connecting_ = false;
  if (cancelReason_) abortDownload(cancelReason_, true);
  else if(connectionError_&&automatic_&&autoApproval_&&!strcmp(connectionError_,"automatic approval absent")){
    autoApproval_=false;state_=otalogic::OtaState::kIdle;
  }
  else if (connectionError_) fail(connectionError_);
  else if (firmwareConnection_) { if (soundMode_) beginSound(); else beginFirmwareDownload(); }
  else beginManifest();
}

bool OtaService::beginManifest() {
  const int contentLength = http_.getSize();
  if (contentLength <= 0 || contentLength > static_cast<int>(catalogMode_?soundlogic::kCatalogBytes:kMaxManifestBytes)) {
    closeHttp(); fail("manifest size invalid"); return false;
  }
  if(catalogMode_){
    catalogJson_.reset(new(std::nothrow) char[contentLength+1]);
    if(!catalogJson_){closeHttp();fail("catalog allocation failed");return false;}
  }
  manifestExpected_ = static_cast<std::uint32_t>(contentLength);
  manifestReceived_ = 0;
  lastDataMs_ = millis();
  return true;
}

void OtaService::pumpManifest(const Conditions& conditions) {
  if (!conditions.wifiConnected) {
    abortDownload("Wi-Fi lost", false); return;
  }
  const int available = stream_ != nullptr ? stream_->available() : 0;
  if (available <= 0) {
    if ((stream_ == nullptr || !stream_->connected()) &&
        manifestReceived_ < manifestExpected_) {
      abortDownload("manifest connection closed", false);
    } else if (millis() - lastDataMs_ >= kReadIdleTimeoutMs) {
      abortDownload("manifest timeout", false);
    }
    return;
  }
  const std::size_t remaining = manifestExpected_ - manifestReceived_;
  const std::size_t amount = min<std::size_t>(
      min<std::size_t>(static_cast<std::size_t>(available), kChunkBytes), remaining);
  const int read = stream_->read(reinterpret_cast<uint8_t*>(
      (catalogMode_?catalogJson_.get():manifestJson_) + manifestReceived_), amount);
  if (read <= 0) return;
  manifestReceived_ += static_cast<std::uint32_t>(read);
  if(catalogMode_) received_=manifestReceived_;
  lastDataMs_ = millis();
  if (manifestReceived_ == manifestExpected_) processManifest();
}

void OtaService::processManifest() {
  closeHttp();
  if(catalogMode_){processCatalog();return;}
  manifestJson_[manifestReceived_] = '\0';
  if(automatic_&&autoApproval_){
    otalogic::Manifest approval{};otalogic::SemVer version{};
    if(!otalogic::parseAutoManifest(manifestJson_,approval)||!otalogic::sameManifest(manifest_,approval)||!otalogic::parseSemVer(manifest_.version,version)) {fail("automatic approval absent or mismatch");return;}
    const int n=snprintf(autoUrl_,sizeof(autoUrl_),"https://github.com/%s/releases/download/v%s/mateja-clock.bin",repository_,manifest_.version);
    if(n<=0||size_t(n)>=sizeof(autoUrl_)||!storage::reserveAutoOtaVersion(autoota::versionKey(version))){fail("automatic version already attempted or storage unavailable");return;}
    autoApproval_=false;startConnection(true);return;
  }
  if (!otalogic::parseManifest(manifestJson_, manifest_)) {
    fail("manifest malformed"); return;
  }
  if (soundMode_) { processSoundManifest(); return; }
  const esp_partition_t* target = esp_ota_get_next_update_partition(nullptr);
  if (target == nullptr) { fail("inactive OTA slot unavailable"); return; }
  otalogic::SemVer current;
  if (!otalogic::parseSemVer(MATEJA_CLOCK_VERSION, current)) {
    fail("compiled version invalid"); return;
  }
  const otalogic::UpdateDecision decision =
      otalogic::decideUpdate(manifest_, current, target->size);
  if (decision == otalogic::UpdateDecision::kDowngrade) {
    fail("downgrade rejected"); return;
  }
  if (decision == otalogic::UpdateDecision::kInvalidManifest) {
    fail("manifest rejected"); return;
  }
  std::snprintf(availableVersion_, sizeof(availableVersion_), "%s", manifest_.version);
  if (decision == otalogic::UpdateDecision::kUpToDate) {
    state_ = otalogic::OtaState::kIdle;
    DIAG_PRINTLN("[OTA] already up to date");
    return;
  }
  DIAG_PRINTF("[OTA] update available version=%s bytes=%u\n",
                manifest_.version, static_cast<unsigned>(manifest_.size));
  state_ = otalogic::OtaState::kIdle;
  if(automatic_){
    const int n=snprintf(autoUrl_,sizeof(autoUrl_),"https://github.com/%s/releases/download/v%s/auto-manifest.json",repository_,manifest_.version);
    if(n<=0||size_t(n)>=sizeof(autoUrl_)){fail("automatic approval URL invalid");return;}
    autoApproval_=true;startConnection(false);
  }else if (installRequested_) startConnection(true);
}

void OtaService::processSoundManifest() {
  if (!soundlogic::matchesCatalog(manifest_, pinnedSound_) ||
      !soundlogic::path(soundId_, manifest_.version, soundPath_,sizeof(soundPath_))) {
    fail("sound manifest invalid"); return;
  }
  SdArbiter::Guard guard;
  if (!guard.acquired()) { fail("SD busy"); return; }
  // Existing versions are immutable. Never overwrite an installed sound.
  struct ExistingStorage {
    bool exists(const char* path){return SD.exists(path);}
    bool readHeader(const char* path,uint8_t* header,uint32_t& actual){
      auto file=SD.open(path,FILE_READ);
      const bool valid=file && !file.isDirectory() && file.size()<=soundlogic::kMaxBytes &&
        file.read(header,44)==44;
      actual=valid?file.size():0;file.close();return valid;
    }
  } sd;
  const auto installed=soundlogic::existing(sd,manifest_,soundPath_);
  if(installed!=soundlogic::ExistingResult::Absent){
    if(installed==soundlogic::ExistingResult::Invalid){fail("installed sound invalid");return;}
    snprintf(soundVersion_,sizeof(soundVersion_),"%s",manifest_.version);
    soundResult_="already-installed";state_=otalogic::OtaState::kIdle;
    Serial.printf("[SOUND] already-installed=%s bytes=%u\n",soundPath_,unsigned(manifest_.size));
    return;
  }
  if(SD.totalBytes()<SD.usedBytes()+manifest_.size+65536U){fail("insufficient SD space");return;}
  snprintf(soundVersion_, sizeof(soundVersion_), "%s", manifest_.version);
  startConnection(true);
}

bool OtaService::beginSound() {
  SdArbiter::Guard guard;
  if (!guard.acquired()) { fail("SD busy"); closeHttp(); return false; }
  const char* part="/clock/audio/.sound.part";
  SD.remove(part); // stale staging only (never selected)
  auto file=SD.open(part, FILE_WRITE);
  if (!file) { closeHttp(); fail("sound staging open failed"); return false; }
  file.close();
  received_=0; lastDataMs_=millis();
  mbedtls_sha256_free(&sha_); mbedtls_sha256_init(&sha_);
  if (mbedtls_sha256_starts_ret(&sha_,0)!=0) {
    closeHttp(); fail("sound hash init failed"); return false;
  }
  shaOpen_=true; state_=otalogic::OtaState::kDownloading;
  return true;
}

void OtaService::finishSound() {
  unsigned char digest[32];
  if (!shaOpen_ || mbedtls_sha256_finish_ret(&sha_,digest)!=0) {
    abortDownload("sound hash failed",false); return;
  }
  shaOpen_=false; mbedtls_sha256_free(&sha_);
  closeHttp();
  SdArbiter::Guard guard;
  if (!guard.acquired()) { fail("SD busy"); return; }
  struct Storage {
    bool readHeader(const char* path,uint8_t* header,uint32_t& actual) {
      auto file=SD.open(path,FILE_READ);
      bool ok=file && !file.isDirectory() && file.size()<=soundlogic::kMaxBytes &&
        file.read(header,44)==44;
      actual=ok?file.size():0; file.close(); return ok;
    }
    bool exists(const char* path){return SD.exists(path);}
    bool rename(const char* a,const char* b){return SD.rename(a,b);}
  } sd;
  const auto result=soundlogic::publish(sd,manifest_,received_,digest,soundPath_);
  if(result!=soundlogic::PublishResult::Ok) {
    SD.remove(soundlogic::kPartPath);
    fail(result==soundlogic::PublishResult::Hash ? "sound hash mismatch" :
      result==soundlogic::PublishResult::Length ? "sound length mismatch" :
      "sound validation/commit failed"); return;
  }
  state_=otalogic::OtaState::kIdle;
  soundResult_="installed";
  Serial.printf("[SOUND] installed=%s bytes=%u\n",soundPath_,unsigned(received_));
}

bool OtaService::beginFirmwareDownload() {
  target_ = esp_ota_get_next_update_partition(nullptr);
  if (target_ == nullptr || manifest_.size > target_->size) {
    closeHttp(); fail("inactive slot too small"); return false;
  }
  if (esp_ota_begin(target_, OTA_WITH_SEQUENTIAL_WRITES, &otaHandle_) != ESP_OK) {
    closeHttp(); fail("esp_ota_begin failed"); return false;
  }
  otaOpen_ = true;
  finalizing_ = 0;
  received_ = 0;
  lastDataMs_ = millis();
  mbedtls_sha256_free(&sha_);
  mbedtls_sha256_init(&sha_);
  if (mbedtls_sha256_starts_ret(&sha_, 0) != 0) {
    abortDownload("SHA-256 init failed", false); return false;
  }
  shaOpen_ = true;
  state_ = otalogic::OtaState::kDownloading;
  DIAG_PRINTF("[OTA] downloading target=%s size=%u\n", target_->label,
                static_cast<unsigned>(manifest_.size));
  return true;
}

void OtaService::pumpFirmwareDownload(const Conditions& conditions) {
  // A separate loop turn displays genuine verify/install phases and gives
  // the existing alarm scheduler a chance to preempt before boot selection.
  if(!soundMode_&&finalizing_){if(finalizing_==1)finishDownload();else commitDownload();return;}
  if (!conditions.wifiConnected) {
    abortDownload("Wi-Fi lost", false); return;
  }
  const int available = stream_ != nullptr ? stream_->available() : 0;
  if (available <= 0) {
    if ((stream_ == nullptr || !stream_->connected()) && received_ < manifest_.size) {
      abortDownload("connection closed", false);
    } else if (millis() - lastDataMs_ >= kReadIdleTimeoutMs) {
      abortDownload("download timeout", false);
    }
    return;
  }
  uint8_t buffer[kChunkBytes];
  const std::size_t remaining = manifest_.size - received_;
  const std::size_t amount = min<std::size_t>(
      min<std::size_t>(static_cast<std::size_t>(available), sizeof(buffer)), remaining);
  const int read = stream_->read(buffer, amount);
  if (read <= 0) return;
  lastDataMs_ = millis();
  bool written=false;
  if (soundMode_) {
    SdArbiter::Guard guard;
    if (guard.acquired()) {
      auto file=SD.open("/clock/audio/.sound.part",FILE_APPEND);
      if (file) { written=file.write(buffer,read)==size_t(read); file.close(); }
    }
  } else written=esp_ota_write(otaHandle_,buffer,size_t(read))==ESP_OK;
  if (!written ||
      mbedtls_sha256_update_ret(&sha_, buffer, static_cast<std::size_t>(read)) != 0) {
    abortDownload("flash/hash write failed", false); return;
  }
  received_ += static_cast<std::uint32_t>(read);
  if (received_ == manifest_.size) { if (soundMode_) finishSound(); else finalizing_=1; }
}

void OtaService::finishDownload() {
  unsigned char digest[32];
  if (!shaOpen_ || mbedtls_sha256_finish_ret(&sha_, digest) != 0) {
    abortDownload("SHA-256 finish failed", false); return;
  }
  shaOpen_ = false;
  mbedtls_sha256_free(&sha_);
  char digestHex[65];
  bytesToHex(digest, sizeof(digest), digestHex);
  if (std::strcmp(digestHex, manifest_.sha256) != 0) {
    abortDownload("SHA-256 mismatch", false); return;
  }
  closeHttp();
  const esp_err_t endResult = esp_ota_end(otaHandle_);
  otaOpen_ = false;
  if (endResult != ESP_OK) { fail("image validation failed"); return; }
  unsigned char partitionDigest[32];
  if (esp_partition_get_sha256(target_, partitionDigest) != ESP_OK) {
    fail("partition image validation failed"); return;
  }
  finalizing_=2;
}

void OtaService::commitDownload(){
  if (esp_ota_set_boot_partition(target_) != ESP_OK) {
    fail("boot partition selection failed"); return;
  }
  state_ = otalogic::OtaState::kReadyToReboot;
  Serial.printf("[OTA] verified bytes=%u sha256=%s target=%s\n",
                static_cast<unsigned>(received_), manifest_.sha256, target_->label);
}

bool OtaService::allowedUrl(const char* url) const {
  static const char prefix[] = "https://";
  if (std::strncmp(url, prefix, sizeof(prefix) - 1) != 0) return false;
  const char* host = url + sizeof(prefix) - 1;
  const char* slash = std::strchr(host, '/');
  if (slash == nullptr || slash == host) return false;
  const std::size_t length = static_cast<std::size_t>(slash - host);
  return (length == std::strlen("github.com") &&
          std::strncmp(host, "github.com", length) == 0) ||
         (length == std::strlen("release-assets.githubusercontent.com") &&
          std::strncmp(host, "release-assets.githubusercontent.com", length) == 0);
}

const char* OtaService::openUrl(const char* initialUrl, std::uint32_t expectedSize,
                               bool requireLength) {
  char url[1024];
  std::snprintf(url, sizeof(url), "%s", initialUrl);
  const char* headerKeys[] = {"Location"};
  for (unsigned redirect = 0; redirect <= kMaxRedirects; ++redirect) {
    if (cancelConnection_) return "cancelled";
    if (!allowedUrl(url)) return "redirect host rejected";
    char host[64];
    if (!extractHost(url, host, sizeof(host))) {
      return "HTTPS host invalid";
    }
    Serial.printf("[OTA_HTTP] request host=%s hop=%u\n", host, redirect);
    closeHttp();
    // Recheck after task allocation and at every HTTPS hop. Do not retain
    // a network lease on a deferred/failed admission. No secrets in telemetry.
    if (!tls_.acquire()) return "network admission/allocation failed";
    const auto free=heap_caps_get_free_size(kInternalCaps);
    const auto largest=heap_caps_get_largest_free_block(kInternalCaps);
    const auto stack=uxTaskGetStackHighWaterMark(nullptr);
    DIAG_PRINTF("[OTA] TLS admission hop=%u internal8=%u largest8=%u stack=%u priority=%u\n",redirect,unsigned(free),unsigned(largest),unsigned(stack),unsigned(uxTaskPriorityGet(nullptr)));
    if(!otaadmission::beforeTls(free,largest,stack)) return "TLS memory unavailable";
    tls_->setCACertBundle(x509_crt_bundle_start);
    tls_->setHandshakeTimeout(kHandshakeTimeoutSeconds);
    tls_->setTimeout(kSocketTimeoutSeconds);
    http_.setReuse(false);
    http_.setConnectTimeout(kConnectTimeoutMs);
    http_.setTimeout(kConnectTimeoutMs);
    http_.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    http_.collectHeaders(headerKeys, 1);
    if (!http_.begin(*tls_.get(), url)) return "HTTPS begin failed";
    if (cancelConnection_) return "cancelled";
    const uint32_t started=millis();
    const int status = http_.GET();
    DIAG_PRINTF("[OTA] TLS result=%d elapsed_ms=%lu internal8=%u largest8=%u stack=%u\n",status,(unsigned long)(millis()-started),unsigned(heap_caps_get_free_size(kInternalCaps)),unsigned(heap_caps_get_largest_free_block(kInternalCaps)),unsigned(uxTaskGetStackHighWaterMark(nullptr)));
    if(cancelConnection_) return "cancelled";
    Serial.printf("[OTA_HTTP] result=%d\n", status);
    if (status < 0) {
      char tlsError[128];
      const int tlsCode = tls_->lastError(tlsError, sizeof(tlsError));
      DIAG_PRINTF("[OTA] TLS error=%d\n",tlsCode);
      Serial.printf("[OTA_HTTP] tls_error=%d detail=%s\n", tlsCode,
                    tlsError[0] != '\0' ? tlsError : "none");
    }
    if (status == HTTP_CODE_MOVED_PERMANENTLY || status == HTTP_CODE_FOUND ||
        status == HTTP_CODE_SEE_OTHER || status == HTTP_CODE_TEMPORARY_REDIRECT ||
        status == HTTP_CODE_PERMANENT_REDIRECT) {
      {
        // Location may contain signed, private query data. Copy into the
        // existing bounded stack buffer, never log it, release String before
        // destroying HTTP and the underlying TLS session.
        const String location = http_.header("Location");
        if (location.length() == 0 || location.length() >= sizeof(url)) {
          return "redirect invalid";
        }
        const int n = location[0] == '/'
            ? std::snprintf(url, sizeof(url), "https://github.com%s", location.c_str())
            : std::snprintf(url, sizeof(url), "%s", location.c_str());
        if (n <= 0 || static_cast<size_t>(n) >= sizeof(url)) return "redirect invalid";
      }
      closeHttp();
      if (!allowedUrl(url) || !extractHost(url, host, sizeof(host))) {
        return "redirect host rejected";
      }
      Serial.printf("[OTA_HTTP] redirect host=%s\n", host);
      continue;
    }
    if (status != HTTP_CODE_OK) return automatic_&&autoApproval_&&status==HTTP_CODE_NOT_FOUND ? "automatic approval absent" : "HTTPS status failed";
    const int length = http_.getSize();
    if (requireLength && (length < 0 || static_cast<std::uint32_t>(length) != expectedSize)) {
      return "content length mismatch";
    }
    stream_ = http_.getStreamPtr();
    return stream_ ? nullptr : "HTTPS stream unavailable";
  }
  return "too many redirects";
}

void OtaService::abortDownload(const char* reason, bool cancelled) {
  finalizing_=0;
  if(catalogMode_){catalogJson_.reset();staleCatalog();}
  closeHttp();
  if (soundMode_) { SdArbiter::Guard guard; if (guard.acquired()) SD.remove("/clock/audio/.sound.part"); }
  if (otaOpen_) {
    esp_ota_abort(otaHandle_);
    otaOpen_ = false;
  }
  if (shaOpen_) {
    mbedtls_sha256_free(&sha_);
    shaOpen_ = false;
  }
  std::snprintf(lastError_, sizeof(lastError_), "%s", reason);
  state_ = cancelled ? otalogic::OtaState::kCancelled : otalogic::OtaState::kFailed;
  Serial.printf("[OTA] %s reason=%s\n", cancelled ? "cancelled" : "failed", reason);
}

void OtaService::fail(const char* reason) {
  finalizing_=0;
  if(catalogMode_){catalogJson_.reset();staleCatalog();}
  std::snprintf(lastError_, sizeof(lastError_), "%s", reason);
  state_ = otalogic::OtaState::kFailed;
  DIAG_PRINTF("[OTA] failed reason=%s\n", reason);
}

void OtaService::closeHttp() {
  stream_ = nullptr;
  // Pinned HTTPClient::end()/clear() retains URL, redirect Location and
  // collected header String allocations. Free them between each TLS hop,
  // rather than carrying fragments of the prior response into the next.
  const bool hadClient=bool(tls_);
  const unsigned before=heap_caps_get_free_size(kInternalCaps);
  const unsigned largestBefore=heap_caps_get_largest_free_block(kInternalCaps);
  otahttp::renew(http_,tls_);
  if(hadClient) DIAG_PRINTF("[OTA] hop cleanup internal8=%u->%u largest8=%u->%u\n",before,unsigned(heap_caps_get_free_size(kInternalCaps)),largestBefore,unsigned(heap_caps_get_largest_free_block(kInternalCaps)));
}

const char* OtaService::stateName(otalogic::OtaState state) {
  switch (state) {
    case otalogic::OtaState::kIdle: return "idle";
    case otalogic::OtaState::kChecking: return "checking";
    case otalogic::OtaState::kDownloading: return "downloading";
    case otalogic::OtaState::kReadyToReboot: return "ready_to_reboot";
    case otalogic::OtaState::kRebootDeferred: return "reboot_deferred";
    case otalogic::OtaState::kCancelled: return "cancelled";
    case otalogic::OtaState::kFailed: return "failed";
  }
  return "unknown";
}

const char* OtaService::imageStateName(esp_ota_img_states_t state) {
  switch (state) {
    case ESP_OTA_IMG_NEW: return "new";
    case ESP_OTA_IMG_PENDING_VERIFY: return "pending_verify";
    case ESP_OTA_IMG_VALID: return "valid";
    case ESP_OTA_IMG_INVALID: return "invalid";
    case ESP_OTA_IMG_ABORTED: return "aborted";
    case ESP_OTA_IMG_UNDEFINED: return "undefined";
  }
  return "undefined";
}

void OtaService::printStatus() const {
  const esp_partition_t* running = esp_ota_get_running_partition();
  const esp_partition_t* boot = esp_ota_get_boot_partition();
  const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
  esp_ota_img_states_t imageState = ESP_OTA_IMG_UNDEFINED;
  if (running == nullptr ||
      esp_ota_get_state_partition(running, &imageState) != ESP_OK) {
    imageState = ESP_OTA_IMG_UNDEFINED;
  }
  Serial.printf(
      "[OTA_STATUS] version=%s state=%s configured=%s repository=%s "
      "running=%s boot=%s target=%s image_state=%s slots=%u slot_bytes=%u received=%u "
      "available=%s reboot_pending=%s pending_verify=%s error=%s sound_available=%s\n",
      MATEJA_CLOCK_VERSION, status(), configured_ ? "yes" : "no",
      configured_ ? repository_ : "(none)", running ? running->label : "none",
      boot ? boot->label : "none", next ? next->label : "none",
      imageStateName(imageState),
      static_cast<unsigned>(esp_ota_get_app_partition_count()),
      static_cast<unsigned>(next ? next->size : 0),
      static_cast<unsigned>(received_),
      availableVersion_[0] ? availableVersion_ : "none",
      rebootPending() ? "yes" : "no", pendingVerify_ ? "yes" : "no",
      lastError_[0] ? lastError_ : "none", soundVersion_[0] ? soundVersion_ : "none");
  Serial.printf("[SOUND_CATALOG] freshness=%s count=%u version=%s\n",
      catalogFreshness_==soundlogic::CatalogFreshness::Live?"live":
      catalogFreshness_==soundlogic::CatalogFreshness::Cached?"cached":"none",
      unsigned(catalogCount()),catalog_?catalog_->version:"none");
}
