#include "OtaService.h"

#include "DeviceStore.h"
#include "SdArbiter.h"
#include <SD.h>
#include <ArduinoJson.h>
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
constexpr unsigned kHandshakeTimeoutSeconds = 10;
constexpr uint32_t kConnectorStackBytes = 14336;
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
  sdMounted_=sdMounted;
  configured_ = loadRepository(sdMounted);
  mbedtls_sha256_init(&sha_);

  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t imageState;
  pendingVerify_ = running != nullptr &&
      esp_ota_get_state_partition(running, &imageState) == ESP_OK &&
      imageState == ESP_OTA_IMG_PENDING_VERIFY;
  if (pendingVerify_) {
    healthStartedMs_ = millis();
    Serial.println("[OTA] first boot pending validation");
  }
  Serial.printf("[OTA] version=%s configured=%s slots=%u\n",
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
  availableVersion_[0] = lastError_[0] = 0;
  Serial.printf("[OTA] portal request waiting for station action=%s\n",
                action == portalota::Action::Install ? "install" : action == portalota::Action::Melodies ? "melodies" : "check");
  return true;
}

void OtaService::cancelPortalRequest() {
  if (!portalRequest_.active()) return;
  portalRequest_.take();
  abortDownload("setup reopened", true);
}

void OtaService::tickPortalRequest(const Conditions& c, bool stationRestored) {
  // One asset-only attempt after a newly OTA-installed image passes local
  // health validation. Never auto-install firmware or retry repeatedly.
  // Leave the reservation to the usual network-owner arbitration.
  if(melodySyncAfterOta_ && !portalRequest_.active() && stationRestored &&
     c.wifiConnected && c.timeValid && c.rebootSafe &&
     !c.alarmActive && !c.alarmAudioPlaying && canQueuePortalRequest()){
    melodySyncAfterOta_=false;
    if(!requestMelodySync()) Serial.println("[OTA_MELODIES] automatic request not admitted");
  }
  const auto decision = portalRequest_.next(millis(), stationRestored,
      c.wifiConnected, c.timeValid, c.alarmActive || c.alarmAudioPlaying, c.rebootSafe);
  if (decision == portalota::Decision::Wait) return;
  const auto action = portalRequest_.take();
  if (decision == portalota::Decision::Alarm) {
    abortDownload("alarm safety window active", true);
  } else if (decision == portalota::Decision::Timeout) {
    fail("Wi-Fi/time unavailable after setup");
  } else {
    const bool accepted = action == portalota::Action::Melodies ? requestMelodySync() :
                          action == portalota::Action::Install ?
                          requestUpdate() : requestCheck();
    if (!accepted) fail("portal OTA request rejected");
  }
}

bool OtaService::requestCheck() {
  if (!canQueuePortalRequest()) return false;
  availableVersion_[0] = lastError_[0] = 0;
  installRequested_ = false;
  requestPending_ = true;
  return true;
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
      !storage::upload("/clock/config/ota.json",json,n)) return false;
  configured_ = loadRepository(false);
  installRequested_ = false;
  availableVersion_[0] = lastError_[0] = 0;
  state_ = otalogic::OtaState::kIdle;
  return configured_;
}

bool OtaService::requestUpdate() {
  if (!canQueuePortalRequest()) return false;
  availableVersion_[0] = lastError_[0] = 0;
  installRequested_ = true;
  requestPending_ = true;
  return true;
}

bool OtaService::requestMelodySync() {
  if(!sdMounted_ || !canQueuePortalRequest())return false;
  melodySyncAfterOta_=false;
  melodies_.reset(new(std::nothrow) MelodySession);
  if(!melodies_)return false;
  const int n=snprintf(melodies_->url,sizeof(melodies_->url),
      "https://github.com/%s/releases/latest/download/melodies-manifest.json",repository_);
  if(n<=0 || size_t(n)>=sizeof(melodies_->url)){melodies_.reset();return false;}
  availableVersion_[0]=lastError_[0]=0;
  installRequested_=false;
  requestPending_=true;
  return true;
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
    Serial.println("[OTA] local health failed; rolling back");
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
      melodySyncAfterOta_=configured_ && sdMounted_;
      Serial.println("[OTA] first boot validated");
    }
  }
}

void OtaService::update(const Conditions& conditions) {
  updateFirstBootHealth();

  if (connecting_) {
    finishConnection(conditions);
    return;
  }
  if (conditions.alarmActive && busy()) {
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
  if (melodies_ && busy() && (!conditions.rebootSafe || !conditions.timeValid ||
      !conditions.wifiConnected || conditions.alarmAudioPlaying)) {
    abortDownload("melody sync safety window or connection lost",true);
    return;
  }
  if(melodies_ && melodies_->nextPending){
    melodies_->nextPending=false;
    nextMelody();
    return;
  }
  if (state_ == otalogic::OtaState::kDownloading) {
    if(melodies_)pumpMelodyDownload(conditions);
    else pumpFirmwareDownload(conditions);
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
    Serial.println("[OTA] rebooting into verified image");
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
  connecting_ = true;
  if (xTaskCreatePinnedToCore(connectTask, "ota_connect", kConnectorStackBytes, this,
                              1, nullptr, 0) != pdPASS) {
    connecting_ = false;
    fail("connector allocation failed");
  }
}

void OtaService::connectTask(void* context) {
  auto& self = *static_cast<OtaService*>(context);
  if(self.melodies_) {
    const auto& m=*self.melodies_;
    self.connectionError_=self.openUrl(m.url,m.file?m.entries[m.next].size:0,m.file);
  } else {
    self.connectionError_ = self.firmwareConnection_
        ? self.openUrl(self.firmwareUrl_, self.manifest_.size, true)
        : self.openUrl(self.manifestUrl_, 0, false);
  }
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
  else if (connectionError_) fail(connectionError_);
  else if (melodies_ && melodies_->file) beginMelodyDownload();
  else if (firmwareConnection_) beginFirmwareDownload();
  else beginManifest();
}

bool OtaService::beginManifest() {
  const int contentLength = http_.getSize();
  if (contentLength <= 0 || contentLength > static_cast<int>(kMaxManifestBytes)) {
    closeHttp(); fail("manifest size invalid"); return false;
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
      manifestJson_ + manifestReceived_), amount);
  if (read <= 0) return;
  manifestReceived_ += static_cast<std::uint32_t>(read);
  lastDataMs_ = millis();
  if (manifestReceived_ == manifestExpected_) {
    if(melodies_)processMelodyManifest();
    else processManifest();
  }
}

void OtaService::processManifest() {
  closeHttp();
  manifestJson_[manifestReceived_] = '\0';
  if (!otalogic::parseManifest(manifestJson_, manifest_)) {
    fail("manifest malformed"); return;
  }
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
    Serial.println("[OTA] already up to date");
    return;
  }
  Serial.printf("[OTA] update available version=%s bytes=%u\n",
                manifest_.version, static_cast<unsigned>(manifest_.size));
  state_ = otalogic::OtaState::kIdle;
  if (installRequested_) startConnection(true);
}

void OtaService::processMelodyManifest() {
  closeHttp();
  manifestJson_[manifestReceived_]=0;
  auto& m=*melodies_;
  DynamicJsonDocument doc(3072);
  if(deserializeJson(doc,manifestJson_) || doc["schema"]!=1 ||
     !doc["product"].is<const char*>() || strcmp(doc["product"].as<const char*>(),"mateja-clock-melodies") ||
     !doc["format"]["codec"].is<const char*>() ||
     strcmp(doc["format"]["codec"].as<const char*>(),"pcm_s16le") ||
     doc["format"]["sample_rate"]!=22050 || doc["format"]["channels"]!=1) {
    fail("melody manifest invalid");return;
  }
  const char* version=doc["version"].as<const char*>();
  otalogic::SemVer sem;
  if(!version || strlen(version)>=sizeof(m.version) || !otalogic::parseSemVer(version,sem)){
    fail("melody version invalid");return;
  }
  strcpy(m.version,version);
  JsonArrayConst list=doc["melodies"].as<JsonArrayConst>();
  if(list.isNull() || list.size()==0 || list.size()>5){fail("melody count invalid");return;}
  uint16_t seen=0;
  for(JsonObjectConst item:list){
    const char* id=item["id"].as<const char*>();
    const char* filename=item["filename"].as<const char*>();
    const char* sha=item["sha256"].as<const char*>();
    uint8_t slot=0;
    if(id && filename){
      for(uint8_t i=1;i<=5;++i){
        const char* name=strrchr(alarmmelody::path(i),'/')+1;
        const size_t n=strlen(name)-4;
        if(!strcmp(filename,name) && strlen(id)==n && !strncmp(id,name,n)){slot=i;break;}
      }
    }
    const uint32_t size=item["size"].as<uint32_t>();
    if(!slot || (seen&(1u<<slot)) || !item["size"].is<uint32_t>() ||
       !alarmmelody::sizeOk(size) || !sha || strlen(sha)!=64 ||
       strspn(sha,"0123456789abcdef")!=64){
      fail("melody entry invalid");return;
    }
    seen|=uint16_t(1u<<slot);
    auto& e=m.entries[m.count++];e.slot=slot;e.size=size;strcpy(e.sha,sha);
  }
  snprintf(availableVersion_,sizeof(availableVersion_),"%s",m.version);
  m.nextPending=true; // JSON heap is released before starting another TLS connection.
}

void OtaService::nextMelody() {
  auto& m=*melodies_;
  while(m.next<m.count){
    const auto& e=m.entries[m.next];
    bool exists=false,valid=false;
    {
      SdArbiter::Guard guard;
      if(!guard){fail("melody SD busy");return;}
      exists=SD.exists(alarmmelody::path(e.slot));
      if(exists)valid=alarmmelody::validFile(e.slot);
    }
    if(exists){
      if(!valid){fail("existing melody invalid; repair on SD");return;}
      ++m.skipped;++m.next;continue; // Preserve existing/custom audio.
    }
    const char* name=strrchr(alarmmelody::path(e.slot),'/')+1;
    const int n=snprintf(m.url,sizeof(m.url),
        "https://github.com/%s/releases/download/v%s/%s",repository_,m.version,name);
    if(n<=0 || size_t(n)>=sizeof(m.url)){fail("melody URL invalid");return;}
    // Do not open the SD file or hold a lease while TLS connects.
    m.file=true;
    startConnection(false);
    return;
  }
  Serial.printf("[OTA_MELODIES] complete downloaded=%u preserved=%u\n",unsigned(m.downloaded),unsigned(m.skipped));
  melodies_.reset();
  state_=otalogic::OtaState::kIdle;
}

bool OtaService::beginMelodyDownload() {
  auto& m=*melodies_;
  const auto& e=m.entries[m.next];
  if(!m.upload.begin(e.slot,e.size,0,false)){
    abortDownload("melody SD stage failed",false);return false;
  }
  received_=0;m.buffered=0;lastDataMs_=millis();
  mbedtls_sha256_free(&sha_);mbedtls_sha256_init(&sha_);
  if(mbedtls_sha256_starts_ret(&sha_,0)!=0){
    abortDownload("melody SHA-256 init failed",false);return false;
  }
  shaOpen_=true;
  state_=otalogic::OtaState::kDownloading;
  return true;
}

void OtaService::pumpMelodyDownload(const Conditions& c) {
  if(!c.rebootSafe || c.alarmActive || c.alarmAudioPlaying || !c.timeValid || !c.wifiConnected){
    abortDownload("melody sync preempted",true);return;
  }
  auto& m=*melodies_;
  const auto& e=m.entries[m.next];
  const int available=stream_?stream_->available():0;
  if(available<=0){
    if(!stream_ || !stream_->connected() || millis()-lastDataMs_>=kReadIdleTimeoutMs)
      abortDownload("melody connection lost or timeout",false);
    return;
  }
  const size_t n=min<size_t>(min<size_t>(size_t(available),sizeof(m.buffer)-m.buffered),e.size-received_);
  const int got=stream_->read(m.buffer+m.buffered,n);
  if(got<=0)return;
  lastDataMs_=millis();
  if(mbedtls_sha256_update_ret(&sha_,m.buffer+m.buffered,size_t(got))!=0){
    abortDownload("melody hash failed",false);return;
  }
  received_+=uint32_t(got);m.buffered+=size_t(got);
  if(m.buffered==sizeof(m.buffer) || received_==e.size){
    if(!m.upload.appendRaw(received_-uint32_t(m.buffered),m.buffer,m.buffered)){
      abortDownload("melody SD write or WAV validation failed",false);return;
    }
    m.buffered=0;
  }
  if(received_==e.size)finishMelodyDownload();
}

void OtaService::finishMelodyDownload() {
  auto& m=*melodies_;
  const auto& e=m.entries[m.next];
  unsigned char digest[32];char hex[65];
  if(!shaOpen_ || mbedtls_sha256_finish_ret(&sha_,digest)!=0){
    abortDownload("melody SHA-256 finish failed",false);return;
  }
  shaOpen_=false;mbedtls_sha256_free(&sha_);
  bytesToHex(digest,sizeof(digest),hex);
  if(strcmp(hex,e.sha)){abortDownload("melody SHA-256 mismatch",false);return;}
  closeHttp();
  if(!m.upload.finish()){abortDownload("melody publication failed",false);return;}
  ++m.downloaded;++m.next;m.file=false;
  m.nextPending=true;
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
  received_ = 0;
  lastDataMs_ = millis();
  mbedtls_sha256_free(&sha_);
  mbedtls_sha256_init(&sha_);
  if (mbedtls_sha256_starts_ret(&sha_, 0) != 0) {
    abortDownload("SHA-256 init failed", false); return false;
  }
  shaOpen_ = true;
  state_ = otalogic::OtaState::kDownloading;
  Serial.printf("[OTA] downloading target=%s size=%u\n", target_->label,
                static_cast<unsigned>(manifest_.size));
  return true;
}

void OtaService::pumpFirmwareDownload(const Conditions& conditions) {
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
  if (esp_ota_write(otaHandle_, buffer, static_cast<std::size_t>(read)) != ESP_OK ||
      mbedtls_sha256_update_ret(&sha_, buffer, static_cast<std::size_t>(read)) != 0) {
    abortDownload("flash/hash write failed", false); return;
  }
  received_ += static_cast<std::uint32_t>(read);
  if (received_ == manifest_.size) finishDownload();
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
  if (esp_ota_set_boot_partition(target_) != ESP_OK) {
    fail("boot partition selection failed"); return;
  }
  state_ = otalogic::OtaState::kReadyToReboot;
  Serial.printf("[OTA] verified bytes=%u sha256=%s target=%s\n",
                static_cast<unsigned>(received_), digestHex, target_->label);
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
    if (!tls_.acquire()) return "network admission/allocation failed";
    tls_->setCACertBundle(x509_crt_bundle_start);
    tls_->setHandshakeTimeout(kHandshakeTimeoutSeconds);
    tls_->setTimeout(kHandshakeTimeoutSeconds);
    http_.setReuse(false);
    http_.setConnectTimeout(kConnectTimeoutMs);
    http_.setTimeout(kConnectTimeoutMs);
    http_.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    http_.collectHeaders(headerKeys, 1);
    if (!http_.begin(*tls_.get(), url)) return "HTTPS begin failed";
    if (cancelConnection_) return "cancelled";
    const int status = http_.GET();
    Serial.printf("[OTA_HTTP] result=%d\n", status);
    if (status < 0) {
      char tlsError[128];
      const int tlsCode = tls_->lastError(tlsError, sizeof(tlsError));
      Serial.printf("[OTA_HTTP] tls_error=%d detail=%s\n", tlsCode,
                    tlsError[0] != '\0' ? tlsError : "none");
    }
    if (status == HTTP_CODE_MOVED_PERMANENTLY || status == HTTP_CODE_FOUND ||
        status == HTTP_CODE_SEE_OTHER || status == HTTP_CODE_TEMPORARY_REDIRECT ||
        status == HTTP_CODE_PERMANENT_REDIRECT) {
      const String location = http_.header("Location");
      http_.end();
      if (location.length() == 0 || location.length() >= sizeof(url)) {
        return "redirect invalid";
      }
      if (location[0] == '/') {
        std::snprintf(url, sizeof(url), "https://github.com%s", location.c_str());
      } else {
        std::snprintf(url, sizeof(url), "%s", location.c_str());
      }
      if (!allowedUrl(url) || !extractHost(url, host, sizeof(host))) {
        return "redirect host rejected";
      }
      Serial.printf("[OTA_HTTP] redirect host=%s\n", host);
      continue;
    }
    if (status != HTTP_CODE_OK) return "HTTPS status failed";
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
  closeHttp();
  melodies_.reset();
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
  melodies_.reset();
  std::snprintf(lastError_, sizeof(lastError_), "%s", reason);
  state_ = otalogic::OtaState::kFailed;
  Serial.printf("[OTA] failed reason=%s\n", reason);
}

void OtaService::closeHttp() {
  stream_ = nullptr;
  http_.end();
  tls_.reset();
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
      "available=%s reboot_pending=%s pending_verify=%s error=%s\n",
      MATEJA_CLOCK_VERSION, status(), configured_ ? "yes" : "no",
      configured_ ? repository_ : "(none)", running ? running->label : "none",
      boot ? boot->label : "none", next ? next->label : "none",
      imageStateName(imageState),
      static_cast<unsigned>(esp_ota_get_app_partition_count()),
      static_cast<unsigned>(next ? next->size : 0),
      static_cast<unsigned>(received_),
      availableVersion_[0] ? availableVersion_ : "none",
      rebootPending() ? "yes" : "no", pendingVerify_ ? "yes" : "no",
      lastError_[0] ? lastError_ : "none");
}
