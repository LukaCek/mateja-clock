#include "NtfyClient.h"
#include "DiagnosticLog.h"
#include "NtfyTimeouts.h"
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
// The 6 KiB stack tripped the ESP32 canary during certificate verification.
// Keep additional room for the SDK crypto path and measure the watermark.
constexpr uint32_t kTaskStackBytes = 12U * 1024U;
constexpr uint32_t kStreamIdleMs = 120000;
constexpr uint32_t kCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DEFAULT;
constexpr std::size_t kRecordCapacity = messagelogic::kMaxLineBytes + 32;
constexpr char kUserAgent[] = "mateja-clock/1.0";

uint32_t nextBackoff(uint32_t current) {
  return current == 0 ? 2000 : current >= 15000 ? 30000 : current * 2;
}
bool due(uint32_t now, uint32_t at) { return int32_t(now-at) >= 0; }
void minimum(std::atomic<uint32_t>& value, uint32_t candidate) {
  uint32_t previous = value.load();
  while (candidate < previous && !value.compare_exchange_weak(previous,candidate)) {}
}
bool splitBaseUrl(const char* url, char* host, std::size_t capacity, uint16_t& port) {
  if (!url || std::strncmp(url,"https://",8)!=0) return false;
  const char* authority = url+8;
  const char* slash = std::strchr(authority,'/');
  const std::size_t length = slash ? std::size_t(slash-authority) : std::strlen(authority);
  if (!length || length >= capacity || (slash && slash[1])) return false;
  std::memcpy(host,authority,length); host[length]='\0'; port=443;
  char* colon = std::strrchr(host,':');
  if (colon) {
    *colon='\0'; char* end=nullptr;
    const unsigned long parsed=std::strtoul(colon+1,&end,10);
    if (!colon[1] || !end || *end || !parsed || parsed>65535) return false;
    port=uint16_t(parsed);
  }
  return host[0] && !std::strchr(host,'@');
}
bool containsWord(const char* text, const char* word) {
  const std::size_t n=std::strlen(word);
  for (const char* p=text; *p; ++p) {
    std::size_t i=0;
    for (;i<n && p[i];++i) {
      const char c=p[i]>='A' && p[i]<='Z' ? p[i]+('a'-'A') : p[i];
      if (c!=word[i]) break;
    }
    if (i==n) return true;
  }
  return false;
}
#if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
std::atomic<size_t> failedSize{0};
std::atomic<uint32_t> failedCaps{0};
std::atomic<const char*> failedFunction{nullptr};
void failedAllocation(size_t size,uint32_t caps,const char* function) {
  failedCaps.store(caps); failedFunction.store(function); failedSize.store(size);
}
#endif
#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
std::atomic<TaskHandle_t> diagnosticTlsOwner{nullptr};
uint32_t diagnosticHandshakeAt = 0;
unsigned diagnosticHandshakeCalls = 0;
int diagnosticHandshakeResult = 0;
#endif
} // namespace

#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
extern "C" int __real_mbedtls_ssl_handshake(mbedtls_ssl_context*);
extern "C" int __wrap_mbedtls_ssl_handshake(mbedtls_ssl_context* context) {
  if (xTaskGetCurrentTaskHandle() != diagnosticTlsOwner.load()) {
    return __real_mbedtls_ssl_handshake(context);
  }
  if (diagnosticHandshakeCalls++ == 0) {
    diagnosticHandshakeAt = millis();
    DIAG_PRINTLN("[NTFY_TLS_PHASE] start");
  }
  diagnosticHandshakeResult = __real_mbedtls_ssl_handshake(context);
  return diagnosticHandshakeResult;
}
#endif

void NtfyClient::begin(const Config& config, MessageService& store) {
  if (task_ && !parked()) return;
  config_=config; store_=&store;
  store_->selectChannel(config.channel);
  publishCheckpoint();
  ackRequested_=store_->firstPendingAckIndex()>=0;
  if (task_) {
    ackReady_.store(false);
    ackBackoffMs_ = ackRetryAtMs_ = 0;
    restart_.store(true);
    return;
  }
  if (!config_.baseUrl || !config_.baseUrl[0] || !config_.inboxTopic ||
      !config_.inboxTopic[0] || !config_.caCert || !config_.caCert[0]) return;
#if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
  heap_caps_register_failed_alloc_callback(failedAllocation);
#endif
  if (xTaskCreatePinnedToCore(taskEntry,"ntfy_net",kTaskStackBytes,this,
                             tskIDLE_PRIORITY,&task_,0)!=pdPASS) {
    task_=nullptr; lastSyncFailed_.store(true);
    DIAG_PRINTLN("[NTFY] actor allocation failed; no synchronous fallback");
    return;
  }
  DIAG_PRINTF("[NTFY] single-owner actor ready core=0 stack_bytes=%u; memory admission required\n",
                static_cast<unsigned>(kTaskStackBytes));
}

void NtfyClient::reload(const Config& config) {
  if (!store_ || !parked()) return;
  begin(config, *store_);
}

void NtfyClient::publishCheckpoint() {
  char id[messagelogic::kMaxIdBytes] = {}; store_->lastProcessedId(id,sizeof(id));
  portENTER_CRITICAL(&checkpointMux_);
  std::memcpy(checkpoint_,id,sizeof(checkpoint_));
  portEXIT_CRITICAL(&checkpointMux_);
}

void NtfyClient::consumeRecord() {
  // Worker has transferred scratch_ ownership and cannot overwrite it until
  // event_.consumed(). Neither the TLS client nor worker state is touched here.
  messagelogic::InboxMessage incoming;
  const auto result=messagelogic::preIngestLine(scratch_,std::strlen(scratch_),incoming);
  if (result!=messagelogic::IngestResult::kAccepted) return;
  incoming.channel = config_.channel;
  const auto added=store_->addIncoming(incoming);
  if (added==MessageService::AddResult::kAccepted || added==MessageService::AddResult::kDuplicate) {
    if (store_->saveProcessedId(incoming.id)) publishCheckpoint();
    else { lastSyncFailed_.store(true); restart_.store(true); }
  } else if (added==MessageService::AddResult::kStorageWriteFailed) {
    lastSyncFailed_.store(true); restart_.store(true);
  }
}

void NtfyClient::update(bool wifiConnected, bool storageAllowed) {
  wifi_.store(wifiConnected);
  if (!task_ || !store_ || !storageAllowed) return;
  const auto event=event_.peek();
  if (event==ntfyowner::Event::Record) consumeRecord();
  else if (event==ntfyowner::Event::InvalidCheckpoint) {
    if (store_->resetProcessedId()) publishCheckpoint();
  } else if (event==ntfyowner::Event::AckOk || event==ntfyowner::Event::AckFailed) {
    if (event==ntfyowner::Event::AckOk) {
      ++ackSentCount_;
      const int index=store_->indexOfId(ackCommand_.id);
      if (index>=0) store_->markAckSentAtIndex(std::size_t(index));
      ackBackoffMs_=0; ackRetryAtMs_=0;
    } else {
      ++ackFailCount_; ackBackoffMs_=nextBackoff(ackBackoffMs_);
      ackRetryAtMs_=millis()+ackBackoffMs_;
    }
    ackReady_.store(false); ackRequested_=true;
  }
  if (event!=ntfyowner::Event::None) event_.consumed();
  if (!paused() && ackRequested_ && !ackReady_.load() && due(millis(),ackRetryAtMs_)) {
    const int index=store_->firstPendingAckIndex();
    if (index<0) { ackRequested_=false; return; }
    const auto& summary=store_->at(std::size_t(index));
    std::snprintf(ackCommand_.id,sizeof(ackCommand_.id),"%s",summary.id);
    std::snprintf(ackCommand_.preview,sizeof(ackCommand_.preview),"%s",summary.preview);
    ackReady_.store(true,std::memory_order_release);
  }
}

void NtfyClient::taskEntry(void* context) { static_cast<NtfyClient*>(context)->run(); }
bool NtfyClient::interrupted() const {
  return paused_.load() || !wifi_.load() || restart_.load() || diagnosticStop_.load();
}

void NtfyClient::run() {
  for (;;) {
    if (paused_.load() || !wifi_.load() || diagnosticStop_.load()) {
      const auto ack=ackPhase_.load();
      if (ack==AckPhase::kConnecting || ack==AckPhase::kPublishing) workerFinishAck(false);
      workerClose();
      if (paused_.load()) {
        parked_.store(true);
        while (paused_.load()) vTaskDelay(pdMS_TO_TICKS(5));
        parked_.store(false);
      }
    } else if (restart_.exchange(false)) {
      const auto ack=ackPhase_.load();
      if (ack==AckPhase::kConnecting || ack==AckPhase::kPublishing) workerFinishAck(false);
      workerReconnect(false);
    } else if (event_.peek()!=ntfyowner::Event::None) {
      // Bounded one-record/result mailbox. Cancellation above remains live.
    } else if (ackReady_.load(std::memory_order_acquire)) {
      // Event::None proves the previous result was consumed; main may already
      // have posted the next immutable acknowledgement in the same update.
      if (ackPhase_.load()==AckPhase::kDone) ackPhase_.store(AckPhase::kIdle);
      if (ackPhase_.load()==AckPhase::kIdle) workerStartAck();
      else if (ackPhase_.load()==AckPhase::kPublishing) workerPumpAck();
    } else {
      ackPhase_.store(AckPhase::kIdle);
      if (streamState_.load()==StreamState::kIdle) {
        if (due(millis(),reconnectAtMs_)) workerStartStream();
      } else workerPumpStream();
    }
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

void NtfyClient::workerClose() {
  tls_.reset(); // Owner task only; release lease AFTER destructor/cleanup.
  streamState_.store(StreamState::kIdle);
  connecting_.store(false); quiescent_.store(true);
  // Never overwrite scratch_: main may currently own a pending record.
}
void NtfyClient::workerReconnect(bool failed) {
  workerClose();
  if (failed) {
    lastSyncFailed_.store(true); reconnectBackoffMs_=nextBackoff(reconnectBackoffMs_);
  }
  reconnectAtMs_=millis()+(failed ? reconnectBackoffMs_ : 500);
}

void NtfyClient::sampleHeapDiagnostics() {
  if (!connecting_.load()) return;
  minimum(minFree_,heap_caps_get_free_size(kCaps));
  minimum(minLargest_,heap_caps_get_largest_free_block(kCaps));
  minimum(minLargest8_,heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

bool NtfyClient::workerConnect(char host[128], bool ack) {
  uint16_t port=0;
  if (interrupted() || !splitBaseUrl(config_.baseUrl,host,128,port)) return false;
  const uint32_t free=heap_caps_get_free_size(kCaps);
  const uint32_t largest=heap_caps_get_largest_free_block(kCaps);
  if (!ntfyowner::admitHandshake(free,largest,audioBytes_.load())) {
    if (!memoryBlocked_.exchange(true)) {
      DIAG_PRINTF("[NTFY_ADMISSION] blocked free=%lu largest=%lu required=%lu caps=0x1800 audio_extra=%lu estimate_only=yes\n",
        (unsigned long)free,(unsigned long)largest,
        (unsigned long)ntfyowner::requiredFree(audioBytes_.load()),(unsigned long)audioBytes_.load());
    }
    reconnectAtMs_=millis()+2000;
    return false;
  }
  memoryBlocked_.store(false);
  // Pair with setPaused(): once main has requested pause and observed true
  // quiescence, no idle-to-active transition can slip past that observation.
  // No allocation, DNS, TLS or socket work occurs inside this short lock.
  portENTER_CRITICAL(&admissionMux_);
  if (interrupted()) {
    portEXIT_CRITICAL(&admissionMux_);
    return false;
  }
  quiescent_.store(false);
  portEXIT_CRITICAL(&admissionMux_);
  if (interrupted() || !tls_.acquire()) { workerClose(); return false; }
  tls_->socket(); // Installed stop() zeroes context; restore socket=-1 invariant.
  tls_->setCACert(config_.caCert);
#if defined(MATEJA_TINY_PCM_WAV)
  ntfytimeouts::configureConnect(*tls_.get(), ntfytimeouts::kTinyWavHandshakeSeconds);
#else
  ntfytimeouts::configureConnect(*tls_.get());
#endif
  minFree_.store(UINT32_MAX); minLargest_.store(UINT32_MAX); minLargest8_.store(UINT32_MAX);
#if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
  failedSize.store(0); failedCaps.store(0); failedFunction.store(nullptr);
#endif
  connecting_.store(true); sampleHeapDiagnostics();
  streamState_.store(StreamState::kConnecting);
  if (interrupted()) { workerClose(); return false; }
  const uint32_t started=millis();
#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
  diagnosticHandshakeCalls = 0;
  diagnosticHandshakeResult = 0;
  diagnosticTlsOwner = xTaskGetCurrentTaskHandle();
#endif
  const bool ok=tls_->connect(host,port,ntfytimeouts::kTcpConnectMs);
#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
  diagnosticTlsOwner = nullptr;
  DIAG_PRINTF("[NTFY_TLS_PHASE] calls=%u last=%d elapsed_ms=%lu\n",
                diagnosticHandshakeCalls, diagnosticHandshakeResult,
                static_cast<unsigned long>(diagnosticHandshakeCalls ? millis() - diagnosticHandshakeAt : 0));
#endif
  sampleHeapDiagnostics(); connecting_.store(false);
  const uint32_t watermark=uxTaskGetStackHighWaterMark(nullptr)*sizeof(StackType_t);
  const uint32_t previous=stackMinimum_.load();
  if (!previous || watermark<previous) stackMinimum_.store(watermark);
  char detail[128]; const int error=tls_->lastError(detail,sizeof(detail));
  DIAG_PRINTF("[NTFY_OWNER_CONNECT] ok=%u ms=%lu error=%d free_min=%lu largest_min=%lu largest8_min=%lu stack_free=%lu caps=0x1800\n",
    unsigned(ok),(unsigned long)(millis()-started),error,(unsigned long)minFree_.load(),
    (unsigned long)minLargest_.load(),(unsigned long)minLargest8_.load(),(unsigned long)watermark);
#if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
  if (failedSize.load()) Serial.printf("[NTFY_TLS_ALLOC_FAIL] size=%u caps=0x%08lx function=%s attribution=global_hook\n",
    unsigned(failedSize.load()),(unsigned long)failedCaps.load(),
    failedFunction.load() ? failedFunction.load() : "unknown");
  if (!ok) diagnosticStop_.store(true); // No repeating an unqualified failure.
#endif
  if (!ok || interrupted()) { workerReconnect(!ok); return false; }
  ntfytimeouts::configureRead(*tls_.get(),ack);
  return true;
}

bool NtfyClient::workerWrite(const char* bytes, std::size_t length) {
  const uint32_t started=millis();
  return tls_ && ntfyowner::writeAll(*tls_.get(),reinterpret_cast<const uint8_t*>(bytes),length,
    [&]{return !interrupted() && millis()-started<ntfytimeouts::kHttpHeaderMs;});
}

void NtfyClient::workerStartStream() {
  char host[128];
  if (!workerConnect(host,false)) {
    if (!memoryBlocked_.load()) reconnectAtMs_=millis()+nextBackoff(reconnectBackoffMs_);
    return;
  }
  char lastId[messagelogic::kMaxIdBytes];
  portENTER_CRITICAL(&checkpointMux_); std::memcpy(lastId,checkpoint_,sizeof(lastId));
  portEXIT_CRITICAL(&checkpointMux_);
  char since[messagelogic::kMaxIdBytes+8];
  if (!messagelogic::makeSinceParam(lastId,since,sizeof(since))) {
    if (config_.channel) snprintf(since,sizeof(since),"since=%u",unsigned(config_.channel));
    else std::strcpy(since,"since=latest");
  }
  char request[768];
  int n=std::snprintf(request,sizeof(request),
    "GET /%s/json?%s HTTP/1.1\r\nHost: %s\r\nConnection: keep-alive\r\nUser-Agent: %s\r\nAccept: application/json\r\n",
    config_.inboxTopic,since,host,kUserAgent);
  if (n<=0 || std::size_t(n)>=sizeof(request)) { workerReconnect(true); return; }
  if (config_.token && config_.token[0]) {
    const int t=std::snprintf(request+n,sizeof(request)-n,"Authorization: Bearer %s\r\n",config_.token);
    if (t<=0 || std::size_t(t)>=sizeof(request)-std::size_t(n)) { workerReconnect(true); return; }
    n+=t;
  }
  if (std::size_t(n)+2>=sizeof(request)) { workerReconnect(true); return; }
  request[n++]='\r'; request[n++]='\n';
  if (!workerWrite(request,std::size_t(n))) { workerReconnect(true); return; }
  recordLength_=0; recordOversize_=false; statusOk_=chunked_=false;
  chunkSize_.reset();
  statusCode_.store(0); headerStartedMs_=lastDataMs_=millis();
  streamState_.store(StreamState::kAwaitHeader);
}

void NtfyClient::workerPumpStream() {
  if (!tls_) { workerReconnect(true); return; }
  if (streamState_.load()==StreamState::kFinished) { workerReconnect(false); return; }
  if ((streamState_.load()==StreamState::kAwaitHeader && millis()-headerStartedMs_>ntfytimeouts::kHttpHeaderMs) ||
      millis()-lastDataMs_>kStreamIdleMs) { workerReconnect(true); return; }
  for (unsigned bytes=0;bytes<256 && event_.peek()==ntfyowner::Event::None;++bytes) {
    if (interrupted()) return;
    if (!tls_->available()) break;
    const int value=tls_->read(); if (value<0) break;
    workerByte(uint8_t(value));
    if (!tls_ || streamState_.load()==StreamState::kFinished) return;
  }
  if (tls_ && !tls_->connected() && event_.peek()==ntfyowner::Event::None) workerReconnect(true);
}

void NtfyClient::workerByte(uint8_t byte) {
  lastDataMs_=millis();
  switch (streamState_.load()) {
    case StreamState::kAwaitHeader:
      if (byte=='\n') {
        while (recordLength_ && scratch_[recordLength_-1]=='\r') --recordLength_;
        scratch_[recordLength_]='\0';
        if (!recordLength_) {
          DIAG_PRINTF("[NTFY_OWNER_HTTP] status=%u\n",statusCode_.load());
          if (!statusOk_) {
            if (statusCode_.load()==400) event_.publish(ntfyowner::Event::InvalidCheckpoint);
#if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
            else diagnosticStop_.store(true);
#endif
            workerReconnect(true); return;
          }
          streamState_.store(chunked_ ? StreamState::kChunkSize : StreamState::kChunkData);
          chunkRemaining_=chunked_ ? 0 : UINT32_MAX;
          reconnectBackoffMs_=0; lastSyncFailed_.store(false);
        } else if (std::strncmp(scratch_,"HTTP/",5)==0) {
          const char* space=std::strchr(scratch_,' ');
          const unsigned status=space ? std::strtoul(space+1,nullptr,10) : 0;
          statusCode_.store(status); statusOk_=status==200 || status==201 || status==204;
        } else if (containsWord(scratch_,"chunked")) chunked_=true;
        recordLength_=0;
      } else if (recordLength_<kRecordCapacity-1) scratch_[recordLength_++]=char(byte);
      else { workerReconnect(true); }
      break;
    case StreamState::kChunkSize:
      switch (chunkSize_.feed(byte,chunkRemaining_)) {
        case NtfyChunkSize::Result::Invalid: workerReconnect(true); return;
        case NtfyChunkSize::Result::Complete:
          streamState_.store(chunkRemaining_ ? StreamState::kChunkData : StreamState::kFinished);
          break;
        case NtfyChunkSize::Result::More: break;
      }
      break;
    case StreamState::kChunkData:
      if (recordOversize_) {
        if (byte=='\n') { recordOversize_=false; recordLength_=0; }
      } else if (byte=='\n') {
        while (recordLength_ && scratch_[recordLength_-1]=='\r') --recordLength_;
        scratch_[recordLength_]='\0';
        if (recordLength_) event_.publish(ntfyowner::Event::Record);
        recordLength_=0;
      } else if (recordLength_<kRecordCapacity-1) scratch_[recordLength_++]=char(byte);
      else recordOversize_=true;
      if (chunkRemaining_!=UINT32_MAX && chunkRemaining_ && --chunkRemaining_==0)
        streamState_.store(StreamState::kChunkCrLf);
      break;
    case StreamState::kChunkCrLf:
      if (byte=='\n') streamState_.store(StreamState::kChunkSize);
      break;
    default: break;
  }
}

void NtfyClient::workerStartAck() {
  // No record is outstanding here; scratch_ is exclusively worker-owned.
  workerClose(); ackPhase_.store(AckPhase::kConnecting);
  char host[128];
  if (!workerConnect(host,true)) { workerFinishAck(false); return; }
  char sequence[messagelogic::kMaxIdBytes+16];
  if (!messagelogic::makeSeenAckId(ackCommand_.id,sequence,sizeof(sequence)) ||
      messagelogic::makeSeenAckBody(config_.ackTopic,sequence,ackCommand_.preview,
                                  scratch_,sizeof(scratch_))<0) {
    workerFinishAck(false); return;
  }
  const std::size_t bodyLength=std::strlen(scratch_);
  char request[768];
  int n=std::snprintf(request,sizeof(request),
    "POST /%s HTTP/1.1\r\nHost: %s\r\nContent-Type: application/json\r\nX-Sequence-ID: %s\r\nContent-Length: %u\r\nUser-Agent: %s\r\n",
    config_.ackTopic && config_.ackTopic[0] ? config_.ackTopic : config_.inboxTopic,
    host,sequence,unsigned(bodyLength),kUserAgent);
  if (n<=0 || std::size_t(n)>=sizeof(request)) { workerFinishAck(false); return; }
  if (config_.token && config_.token[0]) {
    const int t=std::snprintf(request+n,sizeof(request)-n,"Authorization: Bearer %s\r\n",config_.token);
    if (t<=0 || std::size_t(t)>=sizeof(request)-std::size_t(n)) { workerFinishAck(false); return; }
    n+=t;
  }
  if (std::size_t(n)+2>=sizeof(request)) { workerFinishAck(false); return; }
  request[n++]='\r'; request[n++]='\n';
  if (!workerWrite(request,std::size_t(n)) || !workerWrite(scratch_,bodyLength)) {
    workerFinishAck(false); return;
  }
  // Body has been fully written: reuse the same bytes for the status line.
  recordLength_=0; ackDeadlineMs_=millis()+ntfytimeouts::kAckResponseMs;
  ackPhase_.store(AckPhase::kPublishing);
}

void NtfyClient::workerPumpAck() {
  if (!tls_ || interrupted()) { workerFinishAck(false); return; }
  for (unsigned bytes=0;bytes<512 && tls_->available()>0;++bytes) {
    const int value=tls_->read(); if (value<0) break;
    if (value=='\n') {
      scratch_[recordLength_]='\0';
      const bool ok=std::strncmp(scratch_,"HTTP/",5)==0 &&
        (std::strstr(scratch_," 200 ") || std::strstr(scratch_," 201 ") || std::strstr(scratch_," 204 "));
      workerFinishAck(ok); return;
    }
    if (value!='\r' && recordLength_<511) scratch_[recordLength_++]=char(value);
  }
  if (due(millis(),ackDeadlineMs_) || !tls_->connected()) workerFinishAck(false);
}

void NtfyClient::workerFinishAck(bool success) {
  workerClose(); ackPhase_.store(AckPhase::kDone);
  event_.publish(success ? ntfyowner::Event::AckOk : ntfyowner::Event::AckFailed);
  reconnectAtMs_=millis()+500;
}

const char* NtfyClient::stateName() const {
  switch (streamState()) {
    case StreamState::kIdle: return "idle";
    case StreamState::kConnecting: return "connecting";
    case StreamState::kAwaitHeader: return "awaiting headers";
    case StreamState::kChunkSize: return "chunk size";
    case StreamState::kChunkData: return "chunk data";
    case StreamState::kChunkCrLf: return "chunk crlf";
    case StreamState::kFinished: return "finished";
  }
  return "unknown";
}
void NtfyClient::printStatus() const {
  const bool sampled=minFree_.load()!=UINT32_MAX;
  Serial.printf("[NTFY] state=%s actor=%s paused=%u quiescent=%u memory_blocked=%u diagnostic_stop=%u ack_phase=%u ack_sent=%lu ack_failed=%lu stack_free=%lu sampled=%u free_min=%lu largest_min=%lu free_now=%lu largest_now=%lu caps=0x1800\n",
    stateName(),task_ ? "ready":"unavailable",unsigned(paused()),unsigned(quiescent()),
    unsigned(memoryBlocked_.load()),unsigned(diagnosticStop_.load()),unsigned(ackPhase()),
    (unsigned long)ackSentCount_,(unsigned long)ackFailCount_,(unsigned long)stackMinimum_.load(),
    unsigned(sampled),(unsigned long)(sampled ? minFree_.load() : 0),
    (unsigned long)(sampled ? minLargest_.load() : 0),
    (unsigned long)heap_caps_get_free_size(kCaps),
    (unsigned long)heap_caps_get_largest_free_block(kCaps));
}
