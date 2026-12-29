#include "ImmichSyncService.h"
#include "DiagnosticLog.h"
#include "LocalMemoryStore.h"
#include "ImmichDestination.h"
#include "AnniversaryLogic.h"
#include "DeviceStore.h"

#include <ArduinoJson.h>
#include <TJpg_Decoder.h>
#include <esp_heap_caps.h>
#include <mbedtls/sha256.h>

#include <algorithm>
#include <cstring>

#include "JpegValidation.h"
#include "PhotoService.h"
#include "SdArbiter.h"
#include "ntfy_ca_cert.h"

namespace {
extern const uint8_t portalRoots[] asm("_binary_certs_x509_crt_bundle_bin_start");

constexpr char kRemotePath[] = "/clock/immich_remote.tmp";
constexpr char kStagePath[] = "/clock/photos_sync_tmp";
constexpr char kActivePath[] = "/clock/photos";
constexpr char kPreviousPath[] = "/clock/photos_prev";
constexpr char kJournalPath[] = "/clock/photos.swap";
constexpr char kManifestPath[] = "/clock/manifest.json";
constexpr char kManifestStagePath[] = "/clock/manifest.sync";
constexpr char kManifestPreviousPath[] = "/clock/manifest.prev";
constexpr char kStatePath[] = "/clock/immich_sync.json";
constexpr char kStateStagePath[] = "/clock/immich_sync.tmp";
constexpr char kStatePreviousPath[] = "/clock/immich_sync.prev";
constexpr char kDownloadPath[] = "/clock/immich_download.tmp";
constexpr char kJsonResponsePath[] = "/clock/immich_response.tmp";
constexpr uint32_t kMaxRenditionBytes = 8U * 1024U * 1024U;
constexpr uint32_t kReadTimeoutMs = 15000;
// Core 0 at idle priority shares CPU with Wi-Fi; five seconds repeatedly
// expired even on a healthy local connection. TCP and body limits are separate.
constexpr uint32_t kFetchHandshakeSeconds = 10;
constexpr size_t kNetworkSlice = 1024;
constexpr uint32_t kWorkerSdAttemptMs = 5;
constexpr uint32_t kWorkerSdRetryMs = 1000;
constexpr uint32_t kMainSdWaitMs = 25;
// Bump when the local rendition algorithm changes. This belongs to the
// generation's atomically-promoted metadata, rather than an asset record: an
// Immich edit digest cannot tell us that our own resize/encoder changed.
constexpr uint16_t kPhotoPipelineVersion = 2;

struct Record {
  char id[48] = {0};
  char version[65] = {0};
  char filename[24] = {0};
};

bool removeTree(const char* path) {
  File directory = SD.open(path, FILE_READ);
  if (!directory) return true;
  if (!directory.isDirectory()) {
    directory.close();
    return SD.remove(path);
  }
  for (File entry = directory.openNextFile(); entry;
       entry = directory.openNextFile()) {
    char child[128];
    const char* name = entry.name();
    if (name[0] == '/') std::snprintf(child, sizeof(child), "%s", name);
    else std::snprintf(child, sizeof(child), "%s/%s", path, name);
    entry.close();
    if (!removeTree(child)) {
      directory.close();
      return false;
    }
    delay(1);
  }
  directory.close();
  return SD.rmdir(path);
}

bool parseRecord(const char* line, Record& record, bool filenameRequired) {
  StaticJsonDocument<256> doc;
  if (deserializeJson(doc, line) || doc.overflowed() ||
      !doc["id"].is<const char*>() || !doc["version"].is<const char*>()) {
    return false;
  }
  const char* id = doc["id"];
  const char* version = doc["version"];
  const char* filename = doc["filename"] | "";
  if (std::strlen(id) >= sizeof(record.id) || std::strlen(version) != 64 ||
      std::strlen(filename) >= sizeof(record.filename) ||
      (filenameRequired && filename[0] == '\0')) return false;
  std::strcpy(record.id, id);
  std::strcpy(record.version, version);
  std::strcpy(record.filename, filename);
  return true;
}

bool readLine(File& file, char* line, size_t capacity) {
  size_t used = 0;
  while (file.available()) {
    const int value = file.read();
    if (value == '\n') break;
    if (value == '\r') continue;
    if (used + 1 >= capacity) return false;
    line[used++] = static_cast<char>(value);
  }
  line[used] = '\0';
  return used != 0;
}

bool findStateRecord(const char* id, Record& found) {
  File file = SD.open(kStatePath, FILE_READ);
  if (!file) return false;
  char line[256];
  if (!readLine(file, line, sizeof(line))) {
    file.close();
    return false;
  }
  while (readLine(file, line, sizeof(line))) {
    Record candidate;
    if (!parseRecord(line, candidate, true)) {
      file.close();
      return false;
    }
    if (std::strcmp(candidate.id, id) == 0) {
      found = candidate;
      file.close();
      return true;
    }
  }
  file.close();
  return false;
}

bool readStateHeader(uint16_t& lastRemoteCount, uint16_t* recordCount = nullptr,
                     uint16_t* pipelineVersion = nullptr) {
  lastRemoteCount = 0;
  if (recordCount) *recordCount = 0;
  if (pipelineVersion) *pipelineVersion = 0;  // v1 / absent is legacy.
  File file = SD.open(kStatePath, FILE_READ);
  if (!file) return true;
  char line[192];
  const bool got = readLine(file, line, sizeof(line));
  file.close();
  StaticJsonDocument<256> doc;
  if (!got || deserializeJson(doc, line) ||
      (doc["version"] != 1 && doc["version"] != 2) ||
      !doc["last_successful_remote_count"].is<uint16_t>() ||
      !doc["records"].is<uint16_t>()) return false;
  lastRemoteCount = doc["last_successful_remote_count"].as<uint16_t>();
  if (recordCount) *recordCount = doc["records"].as<uint16_t>();
  if (doc["version"] == 2) {
    if (!doc["photo_pipeline_version"].is<uint16_t>()) return false;
    if (pipelineVersion) {
      *pipelineVersion = doc["photo_pipeline_version"].as<uint16_t>();
    }
  }
  return true;
}

bool configHost(const char* baseUrl, char* host, size_t capacity) {
  constexpr char prefix[] = "https://";
  if (!baseUrl || std::strncmp(baseUrl, prefix, sizeof(prefix) - 1) != 0) return false;
  const char* start = baseUrl + sizeof(prefix) - 1;
  const char* end = std::strchr(start, ':');
  if (!end) end = start + std::strlen(start);
  const size_t length = end - start;
  if (length == 0 || length >= capacity) return false;
  std::memcpy(host, start, length);
  host[length] = '\0';
  return true;
}

bool copyFileChunked(const char* source, const char* destination) {
  File input = SD.open(source, FILE_READ);
  SD.remove(destination);
  File output = SD.open(destination, FILE_WRITE);
  if (!input || !output) {
    if (input) input.close();
    if (output) output.close();
    return false;
  }
  uint8_t buffer[1024];
  bool ok = true;
  while (input.available()) {
    const size_t amount = input.read(buffer, sizeof(buffer));
    if (amount == 0 || output.write(buffer, amount) != amount) {
      ok = false;
      break;
    }
    delay(1);
  }
  input.close();
  output.close();
  if (!ok) SD.remove(destination);
  return ok;
}

bool saveHttpBody(HTTPClient& http, WiFiClient* stream, const char* path,
                  uint32_t maximumBytes, PhotoProcessingWorker& worker) {
  const int length = http.getSize();
  const bool knownLength = length >= 0;
  if (stream == nullptr || (knownLength && length == 0) ||
      (knownLength && static_cast<uint32_t>(length) > maximumBytes)) {
    return false;
  }
  File output;
  {
    SdArbiter::Guard sd(kWorkerSdRetryMs);
    if (!sd) return false;
    SD.remove(path);
    output = SD.open(path, FILE_WRITE);
  }
  if (!output) return false;
  uint32_t received = 0;
  uint32_t lastData = millis();
  uint8_t buffer[kNetworkSlice];
  while (!knownLength || received < static_cast<uint32_t>(length)) {
    if (worker.cancelRequested()) break;
    const int available = stream->available();
    if (available <= 0) {
      if (!stream->connected()) break;
      if (millis() - lastData > kReadTimeoutMs) break;
      delay(1);
      continue;
    }
    const size_t remaining = knownLength
        ? static_cast<uint32_t>(length) - received
        : maximumBytes - received;
    if (remaining == 0) break;
    const size_t amount = min<size_t>(min<size_t>(available, sizeof(buffer)),
                                      remaining);
    const int count = stream->read(buffer, amount);
    if (count <= 0) continue;
    {
      SdArbiter::Guard sd(kWorkerSdRetryMs);
      if (!sd || output.write(buffer, count) != static_cast<size_t>(count)) break;
    }
    received += static_cast<uint32_t>(count);
    lastData = millis();
    delay(1);
  }
  SdArbiter::Guard sd(kWorkerSdRetryMs);
  if (!sd) return false;
  output.close();
  const bool complete = knownLength
      ? received == static_cast<uint32_t>(length)
      : received > 0 && !stream->connected() && received <= maximumBytes;
  if (!complete) {
    SD.remove(path);
    return false;
  }
  return true;
}

bool validateBaselineFile(const char* path);
bool validateBaselineFile(File& file);

// True only when the stream really ends in an EOI marker (FF D9). Every other
// check in this file stops at the SOF header: a JPEG truncated by a lost write
// keeps a valid header but no scan tail, so it passes getFsJpgSize() and the
// header validator while refusing to decode (JDR_INP). 0xFF is escaped as
// 0xFF 0x00 inside entropy-coded data and FF D9 is never emitted mid-scan, so
// FF D9 as the final two bytes can only be a genuine end of image.
bool jpegFileComplete(File& file) {
  const uint32_t size = static_cast<uint32_t>(file.size());
  return size >= 4 && file.seek(size - 2) && file.read() == 0xFF &&
         file.read() == 0xD9;
}

bool validateManifest(const char* manifestPath, uint16_t& countOut,
                      bool requireDimensions) {
  File file = SD.open(manifestPath, FILE_READ);
  StaticJsonDocument<128> filter;
  filter["version"] = true;
  filter["count"] = true;
  filter["width"] = true;
  filter["height"] = true;
  filter["photo_pipeline_version"] = true;
  StaticJsonDocument<192> manifest;
  if (!file || deserializeJson(manifest, file,
                               DeserializationOption::Filter(filter)) ||
      manifest.overflowed()) {
    if (file) file.close();
    return false;
  }
  file.close();
  const uint32_t count = manifest["count"] | 0U;
  if (manifest["version"] != 1 || count == 0 || count > 9999) return false;
  const bool dimensionsPresent = manifest.containsKey("width") ||
                                 manifest.containsKey("height");
  if ((requireDimensions || dimensionsPresent) &&
      (manifest["width"] != 320 || manifest["height"] != 240)) return false;
  // Existing v1 generations deliberately remain boot/recovery-valid. A new
  // staged generation, however, may only activate when it explicitly carries
  // the rendition algorithm it was built with.
  if (requireDimensions &&
      (!manifest["photo_pipeline_version"].is<uint16_t>() ||
       manifest["photo_pipeline_version"].as<uint16_t>() !=
           kPhotoPipelineVersion)) return false;
  countOut = static_cast<uint16_t>(count);
  return true;
}

bool validateImage(const char* directory, uint16_t index, bool staged) {
  char path[96];
  std::snprintf(path, sizeof(path), "%s/photo_%04u.jpg", directory, unsigned(index));
  File file = SD.open(path, FILE_READ);
  if (!file) return false;
  // A valid header alone does not detect a truncated scan.
  if (staged && (!validateBaselineFile(file) || !jpegFileComplete(file) ||
                 !file.seek(0))) return false;
  // TJpgDec closes its File argument. Run this independent check last.
  uint16_t width = 0, height = 0;
  return TJpgDec.getFsJpgSize(&width, &height, file) == JDR_OK &&
         width == 320 && height == 240;
}

bool validateGeneration(const char* directory, const char* manifestPath,
                        uint16_t* countOut = nullptr) {
  uint16_t count;
  if (!validateManifest(manifestPath, count, false)) return false;
  for (uint16_t index = 1; index <= count; ++index) {
    if (!validateImage(directory, index, false)) return false;
  }
  if (countOut) *countOut = static_cast<uint16_t>(count);
  return true;
}

bool validateBaselineFile(const char* path) {
  File file = SD.open(path, FILE_READ);
  return file && validateBaselineFile(file);
}

bool validateBaselineFile(File& file) {
  jpegvalidation::Validator validator;
  uint8_t buffer[256];
  while (file.available() &&
         validator.result() == jpegvalidation::Result::kNeedMoreData) {
    const size_t amount = file.read(buffer, sizeof(buffer));
    if (amount == 0) break;
    validator.consume(buffer, amount);
  }
  const jpegvalidation::Result result =
      validator.result() == jpegvalidation::Result::kNeedMoreData
          ? validator.finish()
          : validator.result();
  return result == jpegvalidation::Result::kValid &&
         validator.info().width == 320 && validator.info().height == 240;
}

// Diagnostic-only source preflight for isolated worker tests. It proves the
// SD-resident JPEG has not changed between repeat runs without retaining a
// second source copy or doing any per-MCU logging.
bool logWorkerSourceFingerprint(const char* path) {
  File file = SD.open(path, FILE_READ);
  if (!file) return false;
  const uint32_t size = static_cast<uint32_t>(file.size());
  jpegvalidation::Validator validator;
  mbedtls_sha256_context sha;
  uint8_t digest[32];
  uint8_t buffer[512];
  mbedtls_sha256_init(&sha);
  bool ok = mbedtls_sha256_starts_ret(&sha, 0) == 0;
  while (ok) {
    const size_t amount = file.read(buffer, sizeof(buffer));
    if (amount == 0) break;
    ok = mbedtls_sha256_update_ret(&sha, buffer, amount) == 0;
    validator.consume(buffer, amount);
  }
  const bool eoi = size >= 4 && file.seek(size - 2) && file.read() == 0xFF &&
                   file.read() == 0xD9;
  file.close();
  ok = ok && mbedtls_sha256_finish_ret(&sha, digest) == 0;
  mbedtls_sha256_free(&sha);
  const jpegvalidation::Result result =
      validator.result() == jpegvalidation::Result::kNeedMoreData
          ? validator.finish() : validator.result();
  char hex[65] = "-";
  if (ok) {
    static constexpr char kHex[] = "0123456789abcdef";
    for (size_t index = 0; index < sizeof(digest); ++index) {
      hex[index * 2] = kHex[digest[index] >> 4];
      hex[index * 2 + 1] = kHex[digest[index] & 0x0f];
    }
    hex[64] = '\0';
  }
  const jpegvalidation::JpegInfo& info = validator.info();
  Serial.printf("[PHOTO_SOURCE] path=%s size=%lu sha256=%s jpeg=%s sof=%ux%u eoi=%s\n",
                path, static_cast<unsigned long>(size), hex,
                jpegvalidation::resultName(result), info.width, info.height,
                eoi ? "yes" : "no");
  return ok && result == jpegvalidation::Result::kValid && eoi;
}

// True when the active-generation file behind a state record is a complete,
// decodable 320x240 JPEG. The version digest only says the remote asset is
// unchanged, so without this check a file truncated during an earlier write
// would be considered current forever and never repaired.
bool activeRecordFileValid(const char* filename) {
  if (filename == nullptr || filename[0] == '\0') return false;
  char path[96];
  std::snprintf(path, sizeof(path), "%s/%s", kActivePath, filename);
  File file = SD.open(path, FILE_READ);
  return file && validateBaselineFile(file) && jpegFileComplete(file);
}

// Called only after activation of a successful complete authenticated album
// transaction. Never infer absence from a stale/partial/failed read.
bool membershipUuid(const char* id,uint8_t (&out)[16]){if(!immichconfig::validAlbumId(id))return false;unsigned n=0,value=0;for(unsigned i=0;i<36;i++){char c=id[i];if(c=='-')continue;value=(value<<4)|unsigned(c>='0'&&c<='9'?c-'0':(c|32)-'a'+10);if(++n%2==0)out[n/2-1]=value;}return n==32;}
bool completeAlbumMembership(const char* path,uint16_t expected,const char* sought,bool& present){
  uint8_t target[16];if(expected<2||expected>immichsync::kMaxAssets||!membershipUuid(sought,target))return false;
  SdArbiter::Guard sd(kMainSdWaitMs);if(!sd)return false;File file=SD.open(path,FILE_READ);if(!file)return false;
  const auto exactLine=[&](char* line,size_t cap){size_t n=0;while(file.available()){const int v=file.read();if(v<0)return false;if(v=='\n'){line[n]=0;return n!=0;}if(v=='\r')continue;if(!v||n+1>=cap)return false;line[n++]=char(v);}return false;};
  char line[256];if(!exactLine(line,sizeof(line)))return false;StaticJsonDocument<256> header;
  if(deserializeJson(header,line)||header.overflowed()||(header["version"]!=1&&header["version"]!=2)||!header["records"].is<uint16_t>()||header["records"].as<uint16_t>()!=expected||!header["last_successful_remote_count"].is<uint16_t>()||header["last_successful_remote_count"].as<uint16_t>()!=expected)return false;
  uint8_t ids[immichsync::kMaxAssets][16];bool found=false;for(unsigned i=0;i<expected;i++){Record r;if(!exactLine(line,sizeof(line))||!parseRecord(line,r,true)||!membershipUuid(r.id,ids[i]))return false;char filename[24];snprintf(filename,sizeof(filename),"photo_%04u.jpg",i+1);if(strcmp(filename,r.filename))return false;for(unsigned j=0;j<i;j++)if(!memcmp(ids[i],ids[j],16))return false;if(!memcmp(ids[i],target,16))found=true;}
  if(file.available())return false;present=found;return true;
}
bool validateState(const char* statePath, uint16_t expectedCount) {
  File state = SD.open(statePath, FILE_READ);
  if (!state) return false;
  char line[256];
  if (!readLine(state, line, sizeof(line))) {
    state.close();
    return false;
  }
  StaticJsonDocument<256> header;
  if (deserializeJson(header, line) || header.overflowed() ||
      (header["version"] != 1 && header["version"] != 2) ||
      !header["last_successful_remote_count"].is<uint16_t>() ||
      !header["records"].is<uint16_t>() ||
      header["last_successful_remote_count"].as<uint16_t>() != expectedCount ||
      header["records"].as<uint16_t>() != expectedCount) {
    state.close();
    return false;
  }
  if (header["version"] == 2 &&
      (!header["photo_pipeline_version"].is<uint16_t>() ||
       header["photo_pipeline_version"].as<uint16_t>() !=
           kPhotoPipelineVersion)) {
    state.close();
    return false;
  }

  uint16_t count = 0;
  while (readLine(state, line, sizeof(line))) {
    Record record;
    if (!parseRecord(line, record, true)) {
      state.close();
      return false;
    }
    ++count;
    char expected[24];
    std::snprintf(expected, sizeof(expected), "photo_%04u.jpg",
                  static_cast<unsigned>(count));
    if (count > expectedCount || std::strcmp(record.filename, expected) != 0) {
      state.close();
      return false;
    }

    File prior = SD.open(statePath, FILE_READ);
    char priorLine[256];
    if (!prior || !readLine(prior, priorLine, sizeof(priorLine))) {
      if (prior) prior.close();
      state.close();
      return false;
    }
    for (uint16_t index = 1; index < count; ++index) {
      Record candidate;
      if (!readLine(prior, priorLine, sizeof(priorLine)) ||
          !parseRecord(priorLine, candidate, true) ||
          std::strcmp(candidate.id, record.id) == 0) {
        prior.close();
        state.close();
        return false;
      }
    }
    prior.close();
  }
  state.close();
  return count == expectedCount;
}

bool validateGenerationWithState(const char* directory,
                                 const char* manifestPath,
                                 const char* statePath,
                                 bool stateRequired) {
  uint16_t count = 0;
  if (!validateGeneration(directory, manifestPath, &count)) return false;
  if (!SD.exists(statePath)) return !stateRequired;
  return validateState(statePath, count);
}

enum class JournalPhase : uint8_t {
  kMissing,
  kPrepared,
  kOldMoved,
  kNewMoved,
  kPromoted,
  kMalformed,
};

JournalPhase readJournal() {
  File file = SD.open(kJournalPath, FILE_READ);
  if (!file) return JournalPhase::kMissing;
  StaticJsonDocument<96> journal;
  const DeserializationError error = deserializeJson(journal, file);
  file.close();
  if (error || journal.overflowed() || journal["version"] != 1 ||
      !journal["phase"].is<const char*>()) {
    return JournalPhase::kMalformed;
  }
  const char* phase = journal["phase"];
  if (std::strcmp(phase, "prepared") == 0) return JournalPhase::kPrepared;
  if (std::strcmp(phase, "old_moved") == 0) return JournalPhase::kOldMoved;
  if (std::strcmp(phase, "new_moved") == 0) return JournalPhase::kNewMoved;
  if (std::strcmp(phase, "promoted") == 0) return JournalPhase::kPromoted;
  return JournalPhase::kMalformed;
}

struct GenerationPaths {
  const char* directory;
  const char* manifest;
  const char* state;
  bool stateRequired;
};

bool validCandidate(const GenerationPaths& candidate) {
  return validateGenerationWithState(candidate.directory, candidate.manifest,
                                     candidate.state, candidate.stateRequired);
}

bool promoteFile(const char* source, const char* destination) {
  if (std::strcmp(source, destination) == 0) return true;
  SD.remove(destination);
  return SD.rename(source, destination);
}

bool restorePrevious(const GenerationPaths& old) {
  if (!validCandidate(old)) return false;
  removeTree(kActivePath);
  if (!SD.rename(kPreviousPath, kActivePath) ||
      !promoteFile(old.manifest, kManifestPath)) {
    return false;
  }
  if (SD.exists(old.state)) {
    if (!promoteFile(old.state, kStatePath)) return false;
  } else {
    SD.remove(kStatePath);
  }
  return validateGenerationWithState(kActivePath, kManifestPath, kStatePath,
                                     old.stateRequired);
}

bool finishNew(const GenerationPaths& replacement) {
  if (!validCandidate(replacement) ||
      !promoteFile(replacement.manifest, kManifestPath) ||
      !promoteFile(replacement.state, kStatePath)) {
    return false;
  }
  return validateGenerationWithState(kActivePath, kManifestPath, kStatePath,
                                     true);
}

bool writeJournal(const char* phase) {
  SD.remove(kJournalPath);
  File file = SD.open(kJournalPath, FILE_WRITE);
  if (!file) return false;
  file.printf("{\"version\":1,\"phase\":\"%s\"}\n", phase);
  file.flush();
  file.close();
  return true;
}

void shaHex(const uint8_t digest[32], char output[65]) {
  static const char digits[] = "0123456789abcdef";
  for (size_t index = 0; index < 32; ++index) {
    output[index * 2] = digits[digest[index] >> 4];
    output[index * 2 + 1] = digits[digest[index] & 15];
  }
  output[64] = '\0';
}

bool hashFramed(mbedtls_sha256_context& sha, const char* value, size_t length) {
  char prefix[20];
  const int used = std::snprintf(prefix, sizeof(prefix), "%u:",
                                 static_cast<unsigned>(length));
  return used > 0 && mbedtls_sha256_update_ret(
                         &sha, reinterpret_cast<const uint8_t*>(prefix), used) == 0 &&
         mbedtls_sha256_update_ret(
             &sha, reinterpret_cast<const uint8_t*>(value), length) == 0;
}

bool digestAsset(const char* updatedAt, const char* checksum, bool edited,
                 const char* editDigest, char output[65]) {
  if (!updatedAt || !checksum || !editDigest) return false;
  mbedtls_sha256_context sha;
  uint8_t digest[32];
  mbedtls_sha256_init(&sha);
  bool ok = mbedtls_sha256_starts_ret(&sha, 0) == 0;
  const char* fields[] = {updatedAt, checksum, edited ? "1" : "0", editDigest};
  for (const char* field : fields) {
    char length[16];
    const int used = std::snprintf(length, sizeof(length), "%u:",
                                   static_cast<unsigned>(std::strlen(field)));
    ok = ok && mbedtls_sha256_update_ret(
                   &sha, reinterpret_cast<const uint8_t*>(length), used) == 0;
    ok = ok && mbedtls_sha256_update_ret(
                   &sha, reinterpret_cast<const uint8_t*>(field),
                   std::strlen(field)) == 0;
  }
  ok = ok && mbedtls_sha256_finish_ret(&sha, digest) == 0;
  mbedtls_sha256_free(&sha);
  if (ok) shaHex(digest, output);
  return ok;
}

bool workerBeforeSd(void* context) {
  PhotoProcessingWorker* worker =
      static_cast<PhotoProcessingWorker*>(context);
  const uint32_t started = millis();
  do {
    if (worker->cancelRequested()) return false;
    if (SdArbiter::take(kWorkerSdAttemptMs)) {
      if (!worker->cancelRequested()) return true;
      SdArbiter::give();
      return false;
    }
    if (worker->cancelRequested()) return false;
    vTaskDelay(pdMS_TO_TICKS(1));
  } while (millis() - started < kWorkerSdRetryMs);
  return false;
}

void workerAfterSd(void*) { SdArbiter::give(); }

}  // namespace

class ImmichSyncService::DownloadValidator {
 public:
  jpegvalidation::Validator value;
  uint8_t signature[12] = {0};
  uint8_t signatureLength = 0;
  uint8_t sofMarker = 0;

  void consume(const uint8_t* bytes, size_t length) {
    for (size_t index = 0; index < length && signatureLength < sizeof(signature);
         ++index) signature[signatureLength++] = bytes[index];
    for (size_t index = 0; index + 1 < length && sofMarker == 0; ++index) {
      if (bytes[index] == 0xFF && bytes[index + 1] >= 0xC0 &&
          bytes[index + 1] <= 0xCF && bytes[index + 1] != 0xC4 &&
          bytes[index + 1] != 0xC8 && bytes[index + 1] != 0xCC) {
        sofMarker = bytes[index + 1];
      }
    }
    value.consume(bytes, length);
  }
};

ImmichSyncService::ImmichSyncService(PhotoService& photos) : photos_(photos) {}

bool ImmichSyncService::completeCachedMembership(const char* path,uint16_t expected,const char* id,bool& present){return completeAlbumMembership(path,expected,id,present);}

bool ImmichSyncService::recoverStorage() {
  if (!SD.exists(kJournalPath) && !SD.exists(kPreviousPath) &&
      !SD.exists(kStagePath) && !SD.exists(kManifestPreviousPath) &&
      !SD.exists(kManifestStagePath) && !SD.exists(kStatePreviousPath) &&
      !SD.exists(kStateStagePath)) {
    return true;
  }
  if (!SD.exists(kJournalPath) && !SD.exists(kPreviousPath) &&
      validateGeneration(kActivePath, kManifestPath)) {
    // No activation ever began. Discard only incomplete staging artifacts and
    // keep the known-good legacy active set, which may legitimately have no
    // Immich state file yet.
    removeTree(kStagePath);
    SD.remove(kManifestStagePath);
    SD.remove(kStateStagePath);
    SD.remove(kRemotePath);
    SD.remove(kDownloadPath);
    SD.remove(kJsonResponsePath);
    return true;
  }
  const JournalPhase phase = readJournal();
  const GenerationPaths currentNew = {
      kActivePath, kManifestPath, kStatePath, true};
  const GenerationPaths stagedNew = {
      kActivePath, kManifestStagePath, kStateStagePath, true};
  const GenerationPaths manifestPromotedNew = {
      kActivePath, kManifestPath, kStateStagePath, true};
  const GenerationPaths oldPromoted = {
      kPreviousPath, kManifestPreviousPath, kStatePreviousPath, true};
  const GenerationPaths oldStateNotMoved = {
      kPreviousPath, kManifestPreviousPath, kStatePath, true};
  const GenerationPaths oldManifestNotMoved = {
      kPreviousPath, kManifestPath, kStatePath, false};
  const GenerationPaths oldLegacy = {
      kPreviousPath, kManifestPreviousPath, kStatePreviousPath, false};
  const GenerationPaths activeLegacy = {
      kActivePath, kManifestPath, kStatePath, false};

  const GenerationPaths* old = nullptr;
  for (const GenerationPaths* candidate : {&oldPromoted, &oldStateNotMoved,
                                            &oldManifestNotMoved, &oldLegacy}) {
    if (validCandidate(*candidate)) {
      old = candidate;
      break;
    }
  }

  const GenerationPaths* replacement = nullptr;
  for (const GenerationPaths* candidate : {&currentNew, &manifestPromotedNew,
                                            &stagedNew}) {
    if (validCandidate(*candidate)) {
      replacement = candidate;
      break;
    }
  }

  bool recovered = false;
  if (phase == JournalPhase::kNewMoved || phase == JournalPhase::kPromoted ||
      (phase == JournalPhase::kOldMoved && replacement != nullptr)) {
    recovered = replacement != nullptr && finishNew(*replacement);
    if (!recovered && old != nullptr) recovered = restorePrevious(*old);
  } else if (phase == JournalPhase::kMissing ||
             phase == JournalPhase::kMalformed) {
    // A missing journal may be the instant between its remove/rewrite steps.
    // Prefer the complete prior generation whenever one still exists.
    if (old != nullptr) recovered = restorePrevious(*old);
    else if (validCandidate(currentNew)) recovered = true;
    else if (validCandidate(activeLegacy)) recovered = true;
  } else {
    if (validCandidate(activeLegacy)) recovered = true;
    else if (old != nullptr) recovered = restorePrevious(*old);
  }

  if (!recovered && !SD.exists(kActivePath) && !SD.exists(kPreviousPath)) {
    return true;
  }
  if (!recovered) return false;
  SD.remove(kJournalPath);
  removeTree(kStagePath);
  SD.remove(kManifestStagePath);
  SD.remove(kStateStagePath);
  return true;
}

void ImmichSyncService::begin(bool sdMounted) {
  PhotoProcessingWorker::SdHooks hooks;
  hooks.beforeAccess = workerBeforeSd;
  hooks.afterAccess = workerAfterSd;
  hooks.context = &processingWorker_;
  processingWorker_.setSdHooks(hooks);
  // Network fetch and JPEG conversion use separate turns of the same worker.

  #if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
  maintenanceIsolation_ = true;
  #endif
  DIAG_PRINTLN("[PHOTO_SYNC] ordinary automatic polling disabled");
  if (!sdMounted) return;
  configured_ = loadConfig();
  if (!readStateHeader(lastSuccessfulRemoteCount_, &localCount_)) {
    std::strcpy(lastError_, "state_malformed");
  } else if (localCount_ == 0) {
    localCount_ = photos_.count();
    // Before the first Immich activation, the active legacy set is the only
    // trustworthy shrink baseline. Never allow a remote 78 -> 3 transition to
    // bypass the guard merely because no Immich state file exists yet.
    if (lastSuccessfulRemoteCount_ == 0) {
      lastSuccessfulRemoteCount_ = localCount_;
    }
  }
  // PhotoService has successfully loaded the recovered active generation by
  // this point, so a retained rollback generation is now safe to remove.
#ifndef MATEJA_GRACE_DIAGNOSTIC
  if (!SD.exists(kJournalPath) &&
      validateGeneration(kActivePath, kManifestPath)) {
    removeTree(kPreviousPath);
    SD.remove(kManifestPreviousPath);
    SD.remove(kStatePreviousPath);
  }
#endif
}

bool ImmichSyncService::loadConfig() {
  char buffer[immichconfig::kMaxConfigBytes];
  const size_t amount = storage::service(storage::Immich, buffer, sizeof(buffer));
  if (!amount) {
    std::strcpy(lastError_, "config_missing");
    return false;
  }
  config_ = immichconfig::Parse(buffer, amount);
  std::memset(buffer, 0, sizeof(buffer));
  if (!config_.valid) std::strcpy(lastError_, "config_invalid");
  return config_.valid;
}

bool ImmichSyncService::active() const { return phase_ != Phase::kIdle; }

const char* ImmichSyncService::newAssetId(uint16_t index) const {
  return index < completion_.newCount ? transactionNewIds_.get(index) : nullptr;
}

bool ImmichSyncService::processingActive() const {
  return processingJobToken_ != 0 || processingResultPending_;
}

bool ImmichSyncService::needsProcessingMemoryExclusivity() const {
  return workerSelfTestRequested_ || workerSelfTestActive_ || processingActive() ||
         // Result delivery precedes the worker's self-delete. Retain the
         // network pause until running() observes that its 12 KiB stack is
         // genuinely returned to the heap; otherwise NTFY races a TLS
         // handshake against that still-live allocation.
         processingWorker_.running() || phase_ == Phase::kProcess;
}

bool ImmichSyncService::processingQuiescent() const {
  return !processingActive() && (!processingWorker_.running() ||
          processingWorker_.state() == PhotoProcessingWorker::State::kIdle);
}

PhotoProcessingWorker::State ImmichSyncService::workerState() const {
  return processingWorker_.state();
}

BaseType_t ImmichSyncService::workerCore() const {
  return processingWorker_.actualCore();
}

UBaseType_t ImmichSyncService::workerPriority() const {
  return processingWorker_.priority();
}

const char* ImmichSyncService::workerStateName() const {
  return workerStateName(workerState());
}

const char* ImmichSyncService::workerStateName(
    PhotoProcessingWorker::State state) {
  switch (state) {
    case PhotoProcessingWorker::State::kIdle: return "idle";
    case PhotoProcessingWorker::State::kQueued: return "queued";
    case PhotoProcessingWorker::State::kDecoding: return "decoding";
    case PhotoProcessingWorker::State::kComposing: return "composing";
    case PhotoProcessingWorker::State::kEncoding: return "encoding";
    case PhotoProcessingWorker::State::kCancelRequested: return "cancel_requested";
    case PhotoProcessingWorker::State::kCancelled: return "cancelled";
    case PhotoProcessingWorker::State::kComplete: return "complete";
    case PhotoProcessingWorker::State::kError: return "error";
  }
  return "unknown";
}

void ImmichSyncService::requestSync() {
  requestSync(RequestReason::kManual);
}

bool ImmichSyncService::requestSync(RequestReason reason) {
  if (active() || requestPending_ || workerSelfTestRequested_) return false;
  requestReason_ = reason;
  requestPending_ = true;
  DIAG_PRINTF("[PHOTO_SYNC] scheduled reason=%u\n",
                static_cast<unsigned>(reason));
  return true;
}

void ImmichSyncService::setMaintenanceIsolation(bool enabled) {
  if (maintenanceIsolation_ == enabled) return;
  maintenanceIsolation_ = enabled;
  Serial.printf("[PHOTO_TEST] maintenance_isolation=%s\n",
                enabled ? "on" : "off");
}

bool ImmichSyncService::requestDiagnosticReadOnlyProbe() {
  if (active() || processingActive() || workerSelfTestRequested_ ||
      diagnosticReadOnlyProbePending_) {
    return false;
  }
  diagnosticReadOnlyProbePending_ = true;
  return true;
}

bool ImmichSyncService::requestAdoptRemote() {
  if (!configured_) configured_ = loadConfig();
  if (!configured_) {
    Serial.println(
        "[PHOTO_SYNC] adopt_remote request=rejected reason=not_configured");
    return false;
  }
  if (active() || processingActive() || workerSelfTestRequested_) {
    Serial.println("[PHOTO_SYNC] adopt_remote request=rejected reason=busy");
    return false;
  }
  // Transaction-scoped authorization: consumed by the next sync cycle and
  // cleared by every terminal outcome (complete/fail/cancel/reset). RAM-only,
  // so a reboot, OTA or power cycle always removes it; there is no persistent
  // force mode.
  adoptRemoteRequested_ = true;
  adoptMode_ = false;
  requestReason_ = RequestReason::kManual;
  requestPending_ = true;
  Serial.println("[PHOTO_SYNC] adopt_remote request=accepted");
  return true;
}

void ImmichSyncService::requestProcessingCancel(const char* reason) {
  if (!processingActive()) return;
  if (!processingCancelPending_) {
    std::snprintf(processingCancelReason_, sizeof(processingCancelReason_), "%s",
                  reason ? reason : "process_cancelled");
    processingCancelPending_ = true;
    lastProcessingCancelMs_ = millis();
    Serial.printf("[PHOTO_WORKER] cancel requested phase=%s reason=%s\n",
                  workerStateName(), processingCancelReason_);
  }
  processingWorker_.cancel(processingJobToken_);
}

void ImmichSyncService::setWorkerDevelopmentDelay(
    PhotoProcessingWorker::State phase, uint32_t delayMs) {
  processingWorker_.setDevelopmentPhaseDelay(phase, delayMs);
}

bool ImmichSyncService::requestWorkerSelfTest(uint16_t activePhotoNumber) {
  if (active() || processingActive() || activePhotoNumber == 0 ||
      activePhotoNumber > photos_.count()) {
    return false;
  }
  workerSelfTestPhoto_ = activePhotoNumber;
  workerSelfTestInputPath_[0] = '\0';
  workerSelfTestRequested_ = true;
  return true;
}

bool ImmichSyncService::requestWorkerFileSelfTest(const char* inputPath) {
  if (active() || processingActive() || inputPath == nullptr ||
      std::strncmp(inputPath, "/clock/worker_input", 19) != 0 ||
      std::strlen(inputPath) >= sizeof(workerSelfTestInputPath_)) {
    return false;
  }
  workerSelfTestPhoto_ = 0;
  workerSelfTestStage_ = PhotoProcessingWorker::DevelopmentStage::kComplete;
  std::strcpy(workerSelfTestInputPath_, inputPath);
  workerSelfTestRequested_ = true;
  return true;
}

bool ImmichSyncService::requestWorkerStageSelfTest(
    const char* inputPath, PhotoProcessingWorker::DevelopmentStage stage) {
  if (stage == PhotoProcessingWorker::DevelopmentStage::kRasterWriteStress) {
    if (active() || processingActive()) return false;
    workerSelfTestPhoto_ = 0;
    workerSelfTestInputPath_[0] = '\0';
    workerSelfTestStage_ = stage;
    workerSelfTestRequested_ = true;
    return true;
  }
  if (!requestWorkerFileSelfTest(inputPath)) return false;
  workerSelfTestStage_ = stage;
  return true;
}

bool ImmichSyncService::requestWorkerPhaseCancellation(
    const char* inputPath, PhotoProcessingWorker::State phase) {
  if (phase != PhotoProcessingWorker::State::kDecoding &&
      phase != PhotoProcessingWorker::State::kComposing &&
      phase != PhotoProcessingWorker::State::kEncoding) {
    return false;
  }
  if (!requestWorkerFileSelfTest(inputPath)) return false;
  diagnosticCancelArmed_ = true;
  diagnosticCancelPhase_ = phase;
  diagnosticCancelStartedMs_ = millis();
  diagnosticCancelPhaseEnteredMs_ = 0;
  diagnosticCancelObservedMs_ = 0;
  return true;
}

bool ImmichSyncService::renderWorkerSelfTest() {
  if (workerSelfTestActive_ || !workerSelfTestOutputReady_) return false;
  const bool rendered = photos_.renderTemporaryJpeg(processingPartPath_);
  SdArbiter::Guard sd(kMainSdWaitMs);
  if (sd && processingPartPath_[0]) SD.remove(processingPartPath_);
  processingPartPath_[0] = '\0';
  workerSelfTestOutputReady_ = false;
  return rendered;
}

bool ImmichSyncService::requestDevelopmentBusy(const char* phase) {
  if (phase == nullptr) return false;
  const bool recognized =
      std::strcmp(phase, "decode") == 0 || std::strcmp(phase, "compose") == 0 ||
      std::strcmp(phase, "encode") == 0;
  if (!recognized || active() || processingActive()) return false;
  std::strncpy(workerSelfTestPhase_, phase, sizeof(workerSelfTestPhase_) - 1);
  workerSelfTestPhase_[sizeof(workerSelfTestPhase_) - 1] = '\0';
  workerSelfTestRequested_ = true;
  workerDevelopmentBusy_ = true;
  return true;
}

bool ImmichSyncService::startWorkerSelfTest() {
  char source[128];
  const bool rasterStress = workerSelfTestStage_ ==
      PhotoProcessingWorker::DevelopmentStage::kRasterWriteStress;
  if (rasterStress) {
    source[0] = '\0';
  } else if (workerSelfTestInputPath_[0]) {
    std::snprintf(source, sizeof(source), "%s", workerSelfTestInputPath_);
  } else {
    std::snprintf(source, sizeof(source), "/clock/photos/photo_%04u.jpg",
                  workerSelfTestPhoto_);
  }
  if (!rasterStress) {
    SdArbiter::Guard sd(kMainSdWaitMs);
    if (!sd || !logWorkerSourceFingerprint(source)) {
      Serial.println("[PHOTO_WORKER_TEST] source preflight=failed");
      return false;
    }
  }
  if (!workerStarted_ || !processingWorker_.running()) {
    PhotoProcessingWorker::StartOptions options;
    options.core = 0;
    options.priority = 0;
    // Measured 12 KiB-worker high-water use leaves roughly 8.8 KiB unused in
    // the real filtered landscape path. 6 KiB retains a substantial margin
    // while cutting the transient dynamic allocation in half; acceptance
    // still requires all image types and cancellation paths to prove it.
    options.stackBytes = 6144;
    workerStarted_ = processingWorker_.begin(options);
    if (!workerStarted_ || !processingWorker_.running()) return false;
    DIAG_PRINTF("[PHOTO_MEM] phase=worker_created stack=%lu free=%lu largest=%lu\n",
                  static_cast<unsigned long>(options.stackBytes),
                  static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                  static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
  }
  std::snprintf(processingPartPath_, sizeof(processingPartPath_),
                "/clock/worker_test.part");
  std::snprintf(processingRasterPath_, sizeof(processingRasterPath_),
                workerSelfTestPhase_[0] ? "/clock/.devbusy_%s" : "%s",
                workerSelfTestPhase_[0]
                    ? workerSelfTestPhase_
                    : "/clock/worker_test.raster.tmp");
  workerSelfTestPhase_[0] = '\0';
  {
    SdArbiter::Guard sd(kMainSdWaitMs);
    if (!sd) return false;
    SD.remove(processingPartPath_);
    SD.remove(processingRasterPath_);
  }
  uint32_t token = 0;
  if (!processingWorker_.submit(rasterStress ? "/clock/.raster_stress" : source, processingPartPath_,
                                processingRasterPath_, token,
                                workerSelfTestStage_)) {
    return false;
  }
  processingJobToken_ = token;
  workerSelfTestActive_ = true;
  workerSelfTestOutputReady_ = false;
  processingCancelPending_ = false;
  processingCancelReason_[0] = '\0';
  Serial.printf("[PHOTO_WORKER_TEST] started source=%s photo=%u job=%lu\n",
                source, workerSelfTestPhoto_, static_cast<unsigned long>(token));
  workerSelfTestRequested_ = false;
  return true;
}

bool ImmichSyncService::abortForReset() {
  if (processingActive()) {
    requestProcessingCancel("reset_abort");
    requestPending_ = false;
    adoptRemoteRequested_ = false;
    adoptMode_ = false;
    return false;
  }
  if (active() || requestPending_) fail("reset_abort");
  adoptRemoteRequested_ = false;
  adoptMode_ = false;
  requestPending_ = false;
  return processingQuiescent();
}

void ImmichSyncService::closeHttp() {
  stream_ = nullptr;
  http_.end();
  tls_.reset();
}

bool ImmichSyncService::openGet(const char* path, const char* expectedType) {
  char url[256];
  std::snprintf(url, sizeof(url), "%s%s", config_.baseUrl, path);
  closeHttp();
  if (!tls_.acquire()) return false;
  if (config_.publicRoots) tls_->setCACertBundle(portalRoots);
  else tls_->setCACert(kMATEJA_NTFY_CA_CERT);
  tls_->setHandshakeTimeout(kFetchHandshakeSeconds);
  http_.setReuse(false);
  http_.useHTTP10(true);
  http_.setConnectTimeout(5000);
  http_.setTimeout(5000);
  const char* headers[] = {"Content-Type"};
  http_.collectHeaders(headers, 1);
  if (!http_.begin(*tls_.get(), url)) { closeHttp(); return false; }
  http_.addHeader("x-api-key", config_.apiKey);
  const int status = http_.GET();
  if (status != HTTP_CODE_OK) {
    closeHttp();
    return false;
  }
  if (expectedType != nullptr) {
    String type = http_.header("Content-Type");
    type.toLowerCase();
    if (!type.startsWith(expectedType)) {
      closeHttp();
      return false;
    }
  }
  stream_ = http_.getStreamPtr();
  if (!stream_) { closeHttp(); return false; }
  return true;
}

bool ImmichSyncService::postJson(const char* path, const char* body) {
  char url[256];
  std::snprintf(url, sizeof(url), "%s%s", config_.baseUrl, path);
  closeHttp();
  if (!tls_.acquire()) return false;
  if (config_.publicRoots) tls_->setCACertBundle(portalRoots);
  else tls_->setCACert(kMATEJA_NTFY_CA_CERT);
  tls_->setHandshakeTimeout(kFetchHandshakeSeconds);
  http_.setReuse(false);
  http_.useHTTP10(true);
  http_.setConnectTimeout(5000);
  http_.setTimeout(5000);
  if (!http_.begin(*tls_.get(), url)) { closeHttp(); return false; }
  http_.addHeader("x-api-key", config_.apiKey);
  http_.addHeader("Content-Type", "application/json");
  const int status = http_.POST(reinterpret_cast<uint8_t*>(const_cast<char*>(body)),
                                std::strlen(body));
  if (status != HTTP_CODE_OK) {
    closeHttp();
    return false;
  }
  stream_ = http_.getStreamPtr();
  return stream_ != nullptr;
}

bool ImmichSyncService::fetchAlbum() {
  if (config_.albumId[0]) {
    char path[96];
    snprintf(path, sizeof(path), "/api/albums/%s?withoutAssets=true", config_.albumId);
    if (!openGet(path)) return false;
    StaticJsonDocument<128> filter;
    filter["id"] = filter["assetCount"] = true;
    StaticJsonDocument<256> album;
    const auto error = deserializeJson(album, *stream_, DeserializationOption::Filter(filter));
    closeHttp();
    if (error || strcmp(album["id"] | "", config_.albumId) ||
        !album["assetCount"].is<uint16_t>()) return false;
    strcpy(albumId_, config_.albumId);
    fetchedCount_ = album["assetCount"].as<uint16_t>();
    return fetchedCount_ >= 2 && fetchedCount_ <= immichsync::kMaxAssets;
  }
  if (!openGet("/api/albums?name=Mateja%20CLK")) return false;
  StaticJsonDocument<96> filter;
  filter[0]["id"] = true;
  filter[0]["albumName"] = true;
  filter[0]["assetCount"] = true;
  DynamicJsonDocument doc(2048);
  const DeserializationError error = deserializeJson(
      doc, *stream_, DeserializationOption::Filter(filter));
  closeHttp();
  if (error || doc.overflowed() || !doc.is<JsonArray>()) return false;
  unsigned matches = 0;
  for (JsonObject album : doc.as<JsonArray>()) {
    if (album["albumName"].is<const char*>() &&
        std::strcmp(album["albumName"], immichsync::kCanonicalAlbumName) == 0) {
      if (!album["id"].is<const char*>() ||
          !album["assetCount"].is<uint16_t>()) return false;
      const char* id = album["id"];
      if (std::strlen(id) >= sizeof(albumId_)) return false;
      std::strcpy(albumId_, id);
      fetchedCount_ = album["assetCount"].as<uint16_t>();
      ++matches;
    }
  }
  return matches == 1 && fetchedCount_ >= 2;
}

bool ImmichSyncService::fetchEditDigest(const char* assetId, char digest[65]) {
  char path[96];
  std::snprintf(path, sizeof(path), "/api/assets/%s/edits", assetId);
  if (!openGet(path)) return false;
  const bool saved = saveHttpBody(http_, stream_, kJsonResponsePath, 16384, processingWorker_);
  closeHttp();
  if (!saved) {
    Serial.println("[PHOTO_SYNC] edits body failed");
    return false;
  }
  DynamicJsonDocument doc(4096);
  SdArbiter::Guard sd(kWorkerSdRetryMs);
  if (!sd) return false;
  File response = SD.open(kJsonResponsePath, FILE_READ);
  const DeserializationError error = response
      ? deserializeJson(doc, response)
      : DeserializationError(DeserializationError::EmptyInput);
  if (response) response.close();
  SD.remove(kJsonResponsePath);
  if (error || doc.overflowed() || !doc["assetId"].is<const char*>() ||
      std::strcmp(doc["assetId"], assetId) != 0 || !doc["edits"].is<JsonArray>()) {
    Serial.printf("[PHOTO_SYNC] edits json error=%s overflow=%s\n",
                  error.c_str(), doc.overflowed() ? "yes" : "no");
    return false;
  }
  mbedtls_sha256_context sha;
  uint8_t bytes[32];
  mbedtls_sha256_init(&sha);
  bool ok = mbedtls_sha256_starts_ret(&sha, 0) == 0;
  for (JsonObject edit : doc["edits"].as<JsonArray>()) {
    if (!edit["action"].is<const char*>() || !edit["parameters"].is<JsonObject>()) {
      Serial.println("[PHOTO_SYNC] edits canonical schema failed");
      ok = false;
      break;
    }
    const char* action = edit["action"];
    ok = ok && hashFramed(sha, action, std::strlen(action));
    const size_t count = edit["parameters"].as<JsonObject>().size();
    if (count > 24) {
      Serial.println("[PHOTO_SYNC] edits canonical field_limit");
      ok = false;
      break;
    }
    const char* keys[24];
    size_t used = 0;
    for (JsonPair pair : edit["parameters"].as<JsonObject>()) {
      if (std::strcmp(pair.key().c_str(), "id") != 0) keys[used++] = pair.key().c_str();
    }
    std::sort(keys, keys + used, [](const char* left, const char* right) {
      return std::strcmp(left, right) < 0;
    });
    char value[384];
    for (size_t index = 0; index < used && ok; ++index) {
      const char* key = keys[index];
      const size_t length = serializeJson(edit["parameters"][key], value, sizeof(value));
      if (length == 0 || length >= sizeof(value)) {
        Serial.println("[PHOTO_SYNC] edits canonical value_failed");
        ok = false;
        break;
      }
      ok = hashFramed(sha, key, std::strlen(key)) &&
           hashFramed(sha, value, length);
      if (!ok) Serial.println("[PHOTO_SYNC] edits canonical hash_failed");
    }
  }
  ok = ok && mbedtls_sha256_finish_ret(&sha, bytes) == 0;
  mbedtls_sha256_free(&sha);
  if (ok) shaHex(bytes, digest);
  else Serial.println("[PHOTO_SYNC] edits digest failed");
  return ok;
}

bool ImmichSyncService::fetchMetadataPage() {
  const auto reject = [this](const char* reason) {
    std::snprintf(fetchError_, sizeof(fetchError_), "%s", reason);
    return false;
  };
  char body[128];
  std::snprintf(body, sizeof(body),
                "{\"albumIds\":[\"%s\"],\"page\":%u,\"size\":5}",
                albumId_, static_cast<unsigned>(page_));
  if (!postJson("/api/search/metadata", body)) return reject("metadata_http");
  const bool saved = saveHttpBody(http_, stream_, kJsonResponsePath, 32768, processingWorker_);
  closeHttp();
  if (!saved) return reject("metadata_body");
  struct PageAsset {
    char id[48] = {0};
    char updatedAt[40] = {0};
    char checksum[96] = {0};
    bool edited = false;
  } pageAssets[5];
  size_t itemCount = 0;
  bool terminal = false;
  {
    // Release this document before any /edits TLS handshake. Keeping it alive
    // fragmented enough heap to make mbedTLS allocation fail on the ESP32.
    DynamicJsonDocument doc(12288);
    SdArbiter::Guard sd(kWorkerSdRetryMs);
    if (!sd) return reject("metadata_busy");
    File response = SD.open(kJsonResponsePath, FILE_READ);
    const DeserializationError error = response
        ? deserializeJson(doc, response)
        : DeserializationError(DeserializationError::EmptyInput);
    if (response) response.close();
    SD.remove(kJsonResponsePath);
    JsonObject assets = doc["assets"];
    if (error || doc.overflowed()) {
      Serial.printf(
          "[PHOTO_SYNC] metadata_json error=%s overflow=%s capacity=%u heap=%u\n",
          error.c_str(), doc.overflowed() ? "yes" : "no",
          static_cast<unsigned>(doc.capacity()), ESP.getFreeHeap());
      return reject("metadata_json");
    }
    const bool itemsArray = assets["items"].is<JsonArray>();
    const bool countInteger = assets["count"].is<int>() ||
                              assets["count"].is<unsigned int>() ||
                              assets["count"].is<long>() ||
                              assets["count"].is<unsigned long>();
    if (!itemsArray || !countInteger) return reject("metadata_schema");
    JsonArray items = assets["items"];
    const int responseCount = assets["count"].as<int>();
    terminal = assets["nextPage"].isNull();
    uint16_t parsedNextPage = 0;
    bool nextPageValid = terminal;
    if (!terminal && assets["nextPage"].is<const char*>()) {
      nextPageValid = immichsync::parseNextPage(
          assets["nextPage"].as<const char*>(), page_, parsedNextPage);
    } else if (!terminal && assets["nextPage"].is<int>()) {
      const int value = assets["nextPage"].as<int>();
      nextPageValid = value > 0 && value <= UINT16_MAX &&
                      value == static_cast<int>(page_) + 1;
    }
    if (responseCount < 0 || responseCount > 5 ||
        static_cast<size_t>(responseCount) != items.size() ||
        items.size() == 0 || items.size() > 5 ||
        (!terminal && items.size() != 5) || !nextPageValid) {
      return reject("metadata_pagination");
    }
    for (JsonObject asset : items) {
      if (!asset["id"].is<const char*>() ||
          !asset["updatedAt"].is<const char*>() ||
          !asset["checksum"].is<const char*>() ||
          !asset["isEdited"].is<bool>()) {
        return reject("metadata_asset_schema");
      }
      PageAsset& savedAsset = pageAssets[itemCount++];
      const char* id = asset["id"];
      const char* updatedAt = asset["updatedAt"];
      const char* checksum = asset["checksum"];
      if (id[0] == '\0' || std::strlen(id) >= sizeof(savedAsset.id) ||
          std::strlen(updatedAt) >= sizeof(savedAsset.updatedAt) ||
          std::strlen(checksum) >= sizeof(savedAsset.checksum)) {
        return reject("metadata_asset_id");
      }
      std::strcpy(savedAsset.id, id);
      std::strcpy(savedAsset.updatedAt, updatedAt);
      std::strcpy(savedAsset.checksum, checksum);
      savedAsset.edited = asset["isEdited"].as<bool>();
    }
  }
  for (size_t itemIndex = 0; itemIndex < itemCount; ++itemIndex) {
    if (processingWorker_.cancelRequested()) return false;
    const PageAsset& asset = pageAssets[itemIndex];
    const char* id = asset.id;
    // Positive exact checksum evidence only: suppress a locally deleted,
    // formerly uncertain upload before publishing a refreshed gallery.
    if(immichconfig::validAlbumId(id)&&immichconfig::validAlbumId(albumId_)){
      char sha1[41]{},dest[65];if(localmem::checksumHex(asset.checksum,sha1)){
        immichdestination::digest(config_,dest);
        if(!localmem::resolveDeletionChecksum(dest,albumId_,id,sha1))return reject("metadata_deletion_intent");
      }
    }
    char editDigest[65] = {0};
    if (asset.edited && !fetchEditDigest(id, editDigest)) {
      return reject("metadata_edits");
    }
    SdArbiter::Guard sd(kWorkerSdRetryMs);
    if (!sd) return reject("metadata_busy");
    File duplicate = SD.open(kRemotePath, FILE_READ);
    char line[256];
    while (duplicate && readLine(duplicate, line, sizeof(line))) {
      Record prior;
      if (parseRecord(line, prior, false) && std::strcmp(prior.id, id) == 0) {
        duplicate.close(); return reject("metadata_duplicate");
      }
    }
    if (duplicate) duplicate.close();
    char version[65];
    if (!digestAsset(asset.updatedAt, asset.checksum,
                     asset.edited, editDigest, version)) {
      return reject("metadata_version");
    }
    Serial.printf("[PHOTO_SYNC] remote record id=%.8s version=%.8s edited=%d\n",
                  id, version, asset.edited ? 1 : 0);
    File remote = SD.open(kRemotePath, FILE_APPEND);
    if (!remote) return reject("metadata_sd_open");
    StaticJsonDocument<192> record;
    record["id"] = id;
    record["version"] = version;
    if (serializeJson(record, remote) == 0 || remote.write('\n') != 1) {
      remote.close(); return reject("metadata_sd_write");
    }
    remote.flush();
    remote.close();
    ++accumulated_;
  }
  terminalPage_ = terminal;
  if (terminal && accumulated_ != remoteCount_) return reject("metadata_count");
  ++page_;
  return true;
}

bool ImmichSyncService::prepareStage() {
  changed_ = 0;
  transactionNewCount_ = 0;
  // Metadata TLS is closed before this stage and NTFY remains paused. Bound
  // capacity by this transaction, not 128 permanent idle slots.
  if (!transactionNewIds_.prepare(remoteCount_)) {
    std::strcpy(lastError_, "new_ids_alloc_failed"); return false;
  }
  uint16_t localPipelineVersion = 0;
  uint16_t stateRecords = 0;
  if (!readStateHeader(lastSuccessfulRemoteCount_, &stateRecords,
                       &localPipelineVersion)) {
    std::strcpy(lastError_, "state_header_invalid");
    return false;
  }
  const bool pipelineMigration = localPipelineVersion != kPhotoPipelineVersion;
  pipelineMigration_ = pipelineMigration;
  if (pipelineMigration) {
    Serial.printf(
        "[PHOTO_SYNC] pipeline migration local=%u target=%u: full rebuild staged\n",
        localPipelineVersion, kPhotoPipelineVersion);
  }
  compared_ = 0;
  comparison_ = SD.open(kRemotePath, FILE_READ);
  return bool(comparison_);
}

// Each lookup scans the local manifest. Return to the scheduler between IDs.
bool ImmichSyncService::compareNextRecord() {
  char line[256];
  if (readLine(comparison_, line, sizeof(line))) {
    Record item, local;
    if (!parseRecord(line, item, false)) return false;
    ++compared_;
    const bool known = findStateRecord(item.id, local);
    if (!known && transactionNewCount_ < immichsync::kMaxAssets &&
        std::strlen(item.id) < immichsync::kMaxAssetIdBytes) {
      if (!transactionNewIds_.put(transactionNewCount_, item.id)) {
        std::strcpy(lastError_, "new_ids_capacity"); return false;
      }
      ++transactionNewCount_;
    }
    const bool fileOk = known && activeRecordFileValid(local.filename);
    if (pipelineMigration_ || !known ||
        std::strcmp(item.version, local.version) != 0 || !fileOk) {
      // Check the whole change set before clearing staging or downloading any
      // earlier assets. An edited replacement has a different version.
      if (std::strcmp(item.id, incompatibleSourceId_) == 0 &&
          std::strcmp(item.version, incompatibleSourceVersion_) == 0) {
        comparison_.close();
        fail("source_incompatible_cached");
        return true;
      }
      ++changed_;
      Serial.printf(
          "[PHOTO_SYNC] changed record id=%.8s remote_v=%.8s local_v=%.8s "
          "known=%s file=%s\n",
          item.id, item.version, known ? local.version : "-",
          known ? "yes" : "no", fileOk ? "ok" : "bad");
    }
    return true;
  }
  comparison_.close();
  if (compared_ != remoteCount_ || compared_ != accumulated_) {
    Serial.printf(
        "[PHOTO_SYNC] remote_record_count file=%u accumulated=%u expected=%u\n",
        compared_, accumulated_, remoteCount_);
    std::strcpy(lastError_, "remote_record_count");
    return false;
  }
  localCount_ = 0;
  File state = SD.open(kStatePath, FILE_READ);
  if (state) {
    if (!readLine(state, line, sizeof(line))) { state.close(); return false; }
    while (readLine(state, line, sizeof(line))) ++localCount_;
    state.close();
  }
  if (localCount_ > remoteCount_) changed_ += localCount_ - remoteCount_;
  if (!pipelineMigration_ && changed_ == 0 && localCount_ == remoteCount_) {
    completeNoChange();
    return true;
  }
  removeTree(kStagePath);
  if (!SD.mkdir(kStagePath)) return false;
  SD.remove(kStateStagePath);
  File output = SD.open(kStateStagePath, FILE_WRITE);
  if (!output) return false;
  output.printf("{\"version\":2,\"photo_pipeline_version\":%u,"
                "\"last_successful_remote_count\":%u,\"records\":%u}\n",
                kPhotoPipelineVersion, remoteCount_, remoteCount_);
  output.close();
  recordIndex_ = downloaded_ = processed_ = 0;
  DIAG_PRINTF("[PHOTO_SYNC] remote=%u local=%u changed=%u\n",
                remoteCount_, localCount_, changed_);
  return true;
}

bool ImmichSyncService::beginNextRecord() {
  File remote = SD.open(kRemotePath, FILE_READ);
  char line[256];
  for (uint16_t index = 0; index <= recordIndex_; ++index) {
    if (!remote || !readLine(remote, line, sizeof(line))) {
      if (remote) remote.close();
      return false;
    }
  }
  remote.close();
  Record item, local;
  if (!parseRecord(line, item, false)) return false;
  std::strcpy(currentId_, item.id);
  std::strcpy(currentVersion_, item.version);
  std::snprintf(currentFilename_, sizeof(currentFilename_), "photo_%04u.jpg",
                static_cast<unsigned>(recordIndex_ + 1));
  uint16_t localPipelineVersion = 0;
  if (!readStateHeader(lastSuccessfulRemoteCount_, nullptr, &localPipelineVersion)) {
    return false;
  }
  const bool known = findStateRecord(item.id, local);
  // A known record whose active file is missing or truncated is a download
  // too - copying it would just propagate the damage into the new generation.
  currentNeedsDownload_ = !known ||
      std::strcmp(item.version, local.version) != 0 ||
      !activeRecordFileValid(local.filename);
  currentNeedsDownload_ = currentNeedsDownload_ ||
      localPipelineVersion != kPhotoPipelineVersion;
  char destination[96];
  std::snprintf(destination, sizeof(destination), "%s/%s", kStagePath,
                currentFilename_);
  if (!currentNeedsDownload_) {
    char source[96];
    std::snprintf(source, sizeof(source), "%s/%s", kActivePath, local.filename);
    if (!copyFileChunked(source, destination)) return false;
    File state = SD.open(kStateStagePath, FILE_APPEND);
    if (!state) return false;
    StaticJsonDocument<192> doc;
    doc["id"] = currentId_;
    doc["version"] = currentVersion_;
    doc["filename"] = currentFilename_;
    const bool ok = serializeJson(doc, state) != 0 && state.write('\n') == 1;
    state.close();
    if (!ok) return false;
    ++recordIndex_;
    return true;
  }

  return startFetch();
}

bool ImmichSyncService::startDownload() {
  const int length = http_.getSize();
  if (length <= 0 || static_cast<uint32_t>(length) > kMaxRenditionBytes) {
    closeHttp(); return false;
  }
  downloadExpected_ = static_cast<uint32_t>(length);
  downloadReceived_ = 0;
  lastDataMs_ = millis();
  SD.remove(kDownloadPath);
  downloadFile_ = SD.open(kDownloadPath, FILE_WRITE);
  delete validator_;
  validator_ = new (std::nothrow) DownloadValidator();
  if (!downloadFile_ || validator_ == nullptr) {
    closeHttp(); return false;
  }
  phase_ = Phase::kDownload;
  return true;
}

void ImmichSyncService::pumpDownload(const Conditions& conditions) {
  if (conditions.abortNow || !conditions.wifiConnected ||
      conditions.alarmArmed == false || conditions.alarmAudio) {
    fail("unsafe_abort"); return;
  }
  const int available = stream_ ? stream_->available() : 0;
  if (available <= 0) {
    if ((!stream_ || !stream_->connected()) && downloadReceived_ < downloadExpected_)
      fail("download_incomplete");
    else if (millis() - lastDataMs_ > kReadTimeoutMs) fail("download_timeout");
    return;
  }
  uint8_t bytes[kNetworkSlice];
  const size_t amount = min<size_t>(
      min<size_t>(available, sizeof(bytes)), downloadExpected_ - downloadReceived_);
  const int received = stream_->read(bytes, amount);
  if (received <= 0) return;
  if (downloadFile_.write(bytes, received) != static_cast<size_t>(received)) {
    fail("download_sd"); return;
  }
  validator_->consume(bytes, received);
  downloadReceived_ += received;
  lastDataMs_ = millis();
  if (downloadReceived_ == downloadExpected_) {
    const jpegvalidation::Result validation = validator_->value.finish();
    if (validation != jpegvalidation::Result::kValid) {
      Serial.printf("[PHOTO_SYNC] source incompatible asset=%.8s status=200 type=image/jpeg bytes=%lu signature=%02X%02X%02X%02X sof=0x%02X result=%s rendition=preview edited=true\n",
                    currentId_, static_cast<unsigned long>(downloadReceived_),
                    validator_->signatureLength > 0 ? validator_->signature[0] : 0,
                    validator_->signatureLength > 1 ? validator_->signature[1] : 0,
                    validator_->signatureLength > 2 ? validator_->signature[2] : 0,
                    validator_->signatureLength > 3 ? validator_->signature[3] : 0,
                    validator_->sofMarker, jpegvalidation::resultName(validation));
      std::snprintf(incompatibleSourceId_, sizeof(incompatibleSourceId_), "%s", currentId_);
      std::snprintf(incompatibleSourceVersion_, sizeof(incompatibleSourceVersion_), "%s", currentVersion_);
      downloadFile_.close();
      closeHttp();
      delete validator_;
      validator_ = nullptr;
      fail(jpegvalidation::resultName(validation));
      return;
    }
    if (!finishDownload()) fail("download_finalize_failed");
  }
}

bool ImmichSyncService::finishDownload() {
  downloadFile_.close();
  closeHttp();
  delete validator_;
  validator_ = nullptr;
  ++downloaded_;
  processingAttempts_ = 0;
  processingRetryAtMs_ = 0;
  phase_ = Phase::kProcess;
  return true;
}

bool ImmichSyncService::submitProcessing() {
  if (storageFaultThisSession_) {
    std::strcpy(lastError_, "storage_fault_session");
    return false;
  }
  if (!workerStarted_ || !processingWorker_.running()) {
    PhotoProcessingWorker::StartOptions workerOptions;
    workerOptions.core = 0;
    workerOptions.priority = 0;
    workerOptions.stackBytes = 12288;
    workerStarted_ = processingWorker_.begin(workerOptions);
    if (!workerStarted_ || !processingWorker_.running()) {
      std::strcpy(lastError_, "worker_start_failed");
      return false;
    }
    DIAG_PRINTF("[PHOTO_WORKER] started requested_core=0 main_core=%d priority=0\n",
                  xPortGetCoreID());
  }
  uint32_t expectedToken = lastSubmittedWorkerToken_ + 1U;
  if (expectedToken == 0) expectedToken = 1;
  std::snprintf(processingPartPath_, sizeof(processingPartPath_),
                "%s/%s.%lu.part", kStagePath, currentFilename_,
                static_cast<unsigned long>(expectedToken));
  std::snprintf(processingRasterPath_, sizeof(processingRasterPath_),
                "/clock/%s.%lu.raster.tmp", currentFilename_,
                static_cast<unsigned long>(expectedToken));
  {
    SdArbiter::Guard sd(kMainSdWaitMs);
    if (!sd) return false;
    SD.remove(processingPartPath_);
    SD.remove(processingRasterPath_);
  }

  uint32_t token = 0;
  if (!processingWorker_.submit(kDownloadPath, processingPartPath_,
                                processingRasterPath_, token)) {
    processingPartPath_[0] = '\0';
    processingRasterPath_[0] = '\0';
    return false;
  }
  processingJobToken_ = token;
  ++processingAttempts_;
  lastSubmittedWorkerToken_ = token;
  processingCancelPending_ = false;
  processingCancelReason_[0] = '\0';
  Serial.printf("[PHOTO_SYNC] processing asset=%.8s job=%lu\n", currentId_,
                static_cast<unsigned long>(token));
  return true;
}

void ImmichSyncService::cleanupProcessingFiles(bool removeDownload) {
  if (processingPartPath_[0]) SD.remove(processingPartPath_);
  if (processingRasterPath_[0]) SD.remove(processingRasterPath_);
  if (removeDownload) SD.remove(kDownloadPath);
  processingPartPath_[0] = '\0';
  processingRasterPath_[0] = '\0';
}

bool ImmichSyncService::processDownloaded(const Conditions& conditions) {
  if (!processingActive()) {
    if (retryCheckCount_) {
      // The write-retry gate also checks the entire live generation. Never
      // start another worker until every file passes, one per scheduler turn.
      SdArbiter::Guard sd(kMainSdWaitMs);
      if (!sd) return true;
      retryCheck_.filesystemReadable = validateImage(kActivePath, ++checked_, false);
      if (retryCheck_.filesystemReadable && checked_ < retryCheckCount_) return true;
      retryCheckCount_ = 0;
      retryCheck_.alarmSafe = !conditions.abortNow && immichsync::safeToSync(conditions);
      if (photoretry::decide(retryCheck_) != photoretry::Decision::kRetryFreshAttempt) {
        storageFaultThisSession_ = true;
        fail("storage_fault");
        return true;
      }
      processingRetryAtMs_ = millis() + photoretry::kBackoffMs;
      DIAG_PRINTF("[PHOTO_SYNC] storage write failure attempt=%u/%u; fresh retry in %lu ms\n",
                    processingAttempts_, photoretry::kMaximumAttempts,
                    static_cast<unsigned long>(photoretry::kBackoffMs));
      return true;
    }
    if (processingRetryAtMs_ != 0) {
      if (static_cast<int32_t>(millis() - processingRetryAtMs_) < 0) return true;
      processingRetryAtMs_ = 0;
    }
    return submitProcessing();
  }

  if (!processingResultPending_) {
    PhotoProcessingWorker::Result result;
    if (!processingWorker_.takeResult(result)) return true;
    workerResult_ = result;
    workerResultAvailable_ = true;
    processingResultPending_ = true;
    lastProcessingMs_ = result.durationMs;
    if (!workerStackMinimumBytes_ || result.stackHighWaterBytes < workerStackMinimumBytes_)
      workerStackMinimumBytes_ = result.stackHighWaterBytes;
  }

  // takeResult transitions the worker to idle. Only then may the main task
  // wait for SD to finalize the result.
  SdArbiter::Guard sd(kMainSdWaitMs);
  if (!sd) return true;

  const PhotoProcessingWorker::Result& result = workerResult_;
  const uint32_t expectedToken = processingJobToken_;
  processingJobToken_ = 0;
  processingResultPending_ = false;

  if (result.token != expectedToken) {
    DIAG_PRINTF("[PHOTO_SYNC] stale worker result=%lu expected=%lu\n",
                  static_cast<unsigned long>(result.token),
                  static_cast<unsigned long>(expectedToken));
    cleanupProcessingFiles();
    processingCancelPending_ = false;
    fail("process_stale_result");
    return true;
  }

  Serial.printf(
      "[PHOTO_SYNC] worker result job=%lu state=%s duration_ms=%lu "
      "decode_ms=%lu compose_ms=%lu encode_ms=%lu scale=1/%u decoded=%ux%u "
      "bytes=%lu/%lu "
      "cancel_ms=%lu sd_release_ms=%lu stack_min=%lu stage=%s dec=%d enc=%d "
      "heap=%lu/%lu/%lu largest=%lu/%lu/%lu\n",
      static_cast<unsigned long>(result.token), workerStateName(result.state),
       static_cast<unsigned long>(result.durationMs),
       static_cast<unsigned long>(result.decodeMs),
       static_cast<unsigned long>(result.composeMs),
       static_cast<unsigned long>(result.encodeMs),
       result.decodeScale, result.decodedWidth, result.decodedHeight,
       static_cast<unsigned long>(result.claimedOutputBytes),
       static_cast<unsigned long>(result.actualOutputBytes),
       static_cast<unsigned long>(result.cancelLatencyMs),
      static_cast<unsigned long>(result.sdReleaseLatencyMs),
      static_cast<unsigned long>(result.stackHighWaterBytes),
      PhotoProcessingWorker::errorStageName(result.errorStage),
      static_cast<int>(result.decoderError), static_cast<int>(result.encoderError),
      static_cast<unsigned long>(result.heapBefore),
      static_cast<unsigned long>(result.heapMinimum),
      static_cast<unsigned long>(result.heapAfter),
      static_cast<unsigned long>(result.largestBlockBefore),
      static_cast<unsigned long>(result.largestBlockMinimum),
      static_cast<unsigned long>(result.largestBlockAfter));

  if (result.state == PhotoProcessingWorker::State::kCancelled ||
      processingCancelPending_) {
    char reason[sizeof(processingCancelReason_)];
    std::snprintf(reason, sizeof(reason), "%s",
                  processingCancelReason_[0] ? processingCancelReason_
                                             : "process_cancelled");
    cleanupProcessingFiles();
    photos_.restoreJpegRenderer();
    processingCancelPending_ = false;
    if (std::strcmp(reason, "reset_abort") == 0) fail(reason);
    else deferActive(reason);
    return true;
  }
  if (result.state != PhotoProcessingWorker::State::kComplete) {
    cleanupProcessingFiles(false);
    photos_.restoreJpegRenderer();
    processingCancelPending_ = false;
    photoretry::Failure retry;
    retry.cancelled = result.state == PhotoProcessingWorker::State::kCancelled;
    retry.rasterWriteFailed = result.rasterWriteFailures != 0;
    retry.outputWriteFailed = result.encoderWriteFailure;
    retry.resourcesReleased = true;  // cleanupProcessingFiles ran after worker teardown.
    retry.alarmSafe = !conditions.abortNow && immichsync::safeToSync(conditions);
    retry.completedAttempts = processingAttempts_;
    // Never retry an unproven filesystem after a write error. The read-only
    // validation happens only after all failed handles were closed/deleted.
    if (photoretry::isStorageWriteFailure(retry)) {
      if (SD.cardType() != CARD_NONE &&
          validateManifest(kManifestPath, retryCheckCount_, false)) {
        checked_ = 0;
        retryCheck_ = retry;
        return true;
      }
      storageFaultThisSession_ = true;
      fail("storage_fault");
      return true;
    }
    fail("process_failed");
    return true;
  }

  char destination[96];
  std::snprintf(destination, sizeof(destination), "%s/%s", kStagePath,
                currentFilename_);
  uint16_t width = 0, height = 0;
  if (!validateBaselineFile(processingPartPath_) ||
      TJpgDec.getFsJpgSize(&width, &height, processingPartPath_, SD) != JDR_OK ||
      width != 320 || height != 240) {
    cleanupProcessingFiles();
    photos_.restoreJpegRenderer();
    fail("process_validation_failed");
    return true;
  }
  SD.remove(destination);
  if (!SD.rename(processingPartPath_, destination)) {
    cleanupProcessingFiles();
    photos_.restoreJpegRenderer();
    fail("process_stage_rename_failed");
    return true;
  }
  processingPartPath_[0] = '\0';
  if (processingRasterPath_[0]) SD.remove(processingRasterPath_);
  processingRasterPath_[0] = '\0';
  SD.remove(kDownloadPath);
  photos_.restoreJpegRenderer();
  File state = SD.open(kStateStagePath, FILE_APPEND);
  StaticJsonDocument<192> doc;
  doc["id"] = currentId_;
  doc["version"] = currentVersion_;
  doc["filename"] = currentFilename_;
  const bool written = state && serializeJson(doc, state) != 0 && state.write('\n') == 1;
  if (state) state.close();
  if (!written) {
    SD.remove(destination);
    fail("process_state_failed");
    return true;
  }
  ++processed_;
  ++recordIndex_;
  processingAttempts_ = 0;
  processingRetryAtMs_ = 0;
  phase_ = Phase::kPrepare;
  processingCancelPending_ = false;
  return true;
}

bool ImmichSyncService::activate() {
  SdArbiter::Guard sd(kMainSdWaitMs);
  if (!sd) return true;  // Retry this turn without advancing the cursor.

  uint16_t count = 0;
  if (publication_ == Publication::Manifest) {
    publicationStart_ = millis();
    SD.remove(kManifestStagePath);
    File manifest = SD.open(kManifestStagePath, FILE_WRITE);
    if (!manifest) return false;
    manifest.printf("{\"version\":1,\"count\":%u,\"width\":320,"
                    "\"height\":240,\"photo_pipeline_version\":%u}\n",
                    remoteCount_, kPhotoPipelineVersion);
    manifest.flush();
    manifest.close();
    if (!validateManifest(kManifestStagePath, count, true) || count != remoteCount_)
      return false;
    checked_ = 0;
    publication_ = Publication::Staged;
    return true;
  }
  if (publication_ == Publication::Staged) {
    if (!validateImage(kStagePath, ++checked_, true)) return false;
    if (checked_ == remoteCount_) {
      DIAG_PRINTF("[PHOTO_SYNC] staging complete count=%u elapsed_ms=%u\n",
                    remoteCount_, unsigned(millis() - publicationStart_));
      publication_ = Publication::Prepare;
    }
    return true;
  }
  if (publication_ == Publication::Prepare) {
    // Never overwrite a retained rollback set. Boot recovery owns it.
    if (SD.exists(kPreviousPath) || SD.exists(kJournalPath) ||
        !writeJournal("prepared")) return false;
    SD.remove(kManifestPreviousPath);
    SD.remove(kStatePreviousPath);
    publication_ = Publication::MoveOld;
    return true;
  }
  if (publication_ == Publication::MoveOld) {
    if ((SD.exists(kActivePath) && !SD.rename(kActivePath, kPreviousPath)) ||
        (SD.exists(kManifestPath) && !SD.rename(kManifestPath, kManifestPreviousPath)) ||
        (SD.exists(kStatePath) && !SD.rename(kStatePath, kStatePreviousPath)) ||
        !writeJournal("old_moved")) {
      recoverStorage();
      return false;
    }
    photos_.usePrevious(true);
    publication_ = Publication::MoveNew;
    return true;
  }
  if (publication_ == Publication::MoveNew) {
    if (!SD.rename(kStagePath, kActivePath) || !writeJournal("new_moved")) {
      photos_.usePrevious(false);
      recoverStorage();
      return false;
    }
    publication_ = Publication::Promote;
    return true;
  }
  if (publication_ == Publication::Promote) {
    if (!SD.rename(kManifestStagePath, kManifestPath) ||
        !SD.rename(kStateStagePath, kStatePath) || !writeJournal("promoted")) {
      photos_.usePrevious(false);
      recoverStorage();
      return false;
    }
    checked_ = 0;
    publication_ = Publication::Active;
    DIAG_PRINTF("[PHOTO_SYNC] promoted elapsed_ms=%u\n", unsigned(millis() - publicationStart_));
    return true;
  }
  if (publication_ == Publication::Active &&
      (checked_ || (validateManifest(kManifestPath, count, false) && count == remoteCount_)) &&
      validateImage(kActivePath, ++checked_, false)) {
    if (checked_ == remoteCount_) {
      publication_ = Publication::Reload;
      DIAG_PRINTF("[PHOTO_SYNC] verified elapsed_ms=%u\n", unsigned(millis() - publicationStart_));
    }
    return true;
  }
  if (publication_ == Publication::Reload) {
    photos_.usePrevious(false);
    if (photos_.reloadManifest()) {
      publication_ = Publication::Cleanup;
      return true;
    }
  }
  if (publication_ != Publication::Cleanup) {
    photos_.usePrevious(false);
    // Restore the prior generation only when one exists. On a first install,
    // retain the complete replacement rather than deleting the only set.
    if (validateGeneration(kPreviousPath, kManifestPreviousPath)) {
      removeTree(kActivePath);
      SD.remove(kManifestPath);
      SD.remove(kStatePath);
      SD.rename(kPreviousPath, kActivePath);
      SD.rename(kManifestPreviousPath, kManifestPath);
      if (SD.exists(kStatePreviousPath)) SD.rename(kStatePreviousPath, kStatePath);
      SD.remove(kJournalPath);
      photos_.reloadManifest();
    }
    return false;
  }
  // The retired photo directory is flat. Remove only one entry per turn.
  File directory = SD.open(kPreviousPath, FILE_READ);
  if (directory) {
    File entry = directory.openNextFile();
    if (entry) {
      char path[128];
      std::snprintf(path, sizeof(path), "%s/%s", kPreviousPath, entry.name());
      entry.close();
      directory.close();
      if (SD.remove(path)) return true;
      DIAG_PRINTLN("[PHOTO_SYNC] retired file cleanup deferred to boot");
    } else {
      directory.close();
      SD.rmdir(kPreviousPath);
    }
  }
  SD.remove(kManifestPreviousPath);
  SD.remove(kStatePreviousPath);
  SD.remove(kJournalPath);
  publication_ = Publication::Done;
  DIAG_PRINTF("[PHOTO_SYNC] activated count=%u elapsed_ms=%u\n", remoteCount_,
                unsigned(millis() - publicationStart_));
  return true;
}

void ImmichSyncService::completeNoChange() {
  lastSyncMs_ = millis();
  std::strcpy(lastError_, "none");
  changed_ = downloaded_ = processed_ = 0;
  phase_ = Phase::kIdle;
  requestPending_ = false;
  ++completion_.sequence;
  completion_.reason = activeReason_;
  completion_.success = true;
  completion_.changed = false;
  completion_.remoteCount = remoteCount_;
  completion_.newCount = 0;
  transactionNewIds_.clear();
  completion_.error = lastError_;
  if (adoptMode_) {
    adoptMode_ = false;
    Serial.println(
        "[PHOTO_SYNC] adopt_remote complete with no changes (already in sync)");
  }
  SD.remove(kRemotePath);
  Serial.printf(
      "[PHOTO_SYNC] remote=%u local=%u changed=0 downloaded=0 processed=0\n",
      remoteCount_, localCount_);
}

void ImmichSyncService::fail(const char* error) {
  retryCheckCount_ = 0;
  if (processingActive()) {
    requestProcessingCancel(error);
    return;
  }
  closeHttp();
  if (comparison_) comparison_.close();
  if (downloadFile_) downloadFile_.close();
  delete validator_;
  validator_ = nullptr;
  SD.remove(kDownloadPath);
  if (processingPartPath_[0]) SD.remove(processingPartPath_);
  if (processingRasterPath_[0]) SD.remove(processingRasterPath_);
  processingPartPath_[0] = '\0';
  processingRasterPath_[0] = '\0';
  SD.remove(kJsonResponsePath);
  const bool abortedAdopt = adoptMode_;
  adoptMode_ = false;
  adoptRemoteRequested_ = false;
  std::snprintf(lastError_, sizeof(lastError_), "%s", error);
  phase_ = Phase::kIdle;
  requestPending_ = false;
  ++completion_.sequence;
  completion_.reason = activeReason_;
  completion_.success = false;
  completion_.changed = false;
  completion_.remoteCount = remoteCount_;
  completion_.newCount = 0;
  transactionNewIds_.clear();
  completion_.error = lastError_;
  photos_.restoreJpegRenderer();
  DIAG_PRINTF("[PHOTO_SYNC] failed error=%s remote=%u local=%u\n", lastError_,
                 remoteCount_, localCount_);
  if (abortedAdopt) {
    Serial.println("[PHOTO_SYNC] adopt_remote authorization cleared");
  }
}

void ImmichSyncService::deferActive(const char* reason) {
  const RequestReason retryReason = activeReason_;
  fail(reason);
  // Returning to the invitation arms a fresh poll. Never restart behind it.
  if (retryReason == RequestReason::kInvitationRefresh) return;
  requestReason_ = retryReason;
  requestPending_ = true;
}

// The job/result queues transfer exclusive use of http_, tls_, stream_ and
// page scratch. Main retains phase, visible counts, errors and generation state.
bool ImmichSyncService::startFetch() {
  if (processingWorker_.running() || !processingWorker_.begin()) return false;
  auto fetch = [](void* context) {
    auto& sync = *static_cast<ImmichSyncService*>(context);
    if (sync.phase_ == Phase::kAlbum) return sync.fetchAlbum();
    if (sync.phase_ == Phase::kMetadata) return sync.fetchMetadataPage();
    char path[112];
    std::snprintf(path, sizeof(path),
                  "/api/assets/%s/thumbnail?size=preview&edited=true", sync.currentId_);
    return sync.openGet(path, "image/jpeg");
  };
  if (!processingWorker_.submitFetch(fetch, this, processingJobToken_)) return false;
  lastSubmittedWorkerToken_ = processingJobToken_;
  processingCancelPending_ = false;
  fetching_ = true;
  return true;
}

void ImmichSyncService::finishFetch() {
  if (processingWorker_.running()) return;
  PhotoProcessingWorker::Result result;
  if (!processingWorker_.takeResult(result)) return;
  const bool ok = result.token == processingJobToken_ &&
                  result.state == PhotoProcessingWorker::State::kComplete;
  processingJobToken_ = 0;
  fetching_ = false;
  if (!workerStackMinimumBytes_ || result.stackHighWaterBytes < workerStackMinimumBytes_)
    workerStackMinimumBytes_ = result.stackHighWaterBytes;
  if (processingCancelPending_) {
    processingCancelPending_ = false;
    if (!std::strcmp(processingCancelReason_, "reset_abort")) fail("reset_abort");
    else deferActive(processingCancelReason_);
    return;
  }
  if (phase_ == Phase::kAlbum) {
    if (!ok) { fail("album_failed"); return; }
    remoteCount_ = fetchedCount_;
    SD.remove(kRemotePath);
    page_ = 1; accumulated_ = 0; terminalPage_ = false;
    phase_ = Phase::kMetadata;
  } else if (phase_ == Phase::kMetadata) {
    if (!ok) fail(fetchError_);
    else if (terminalPage_) phase_ = Phase::kPrepare;
  } else if (!ok || !startDownload()) {
    fail("record_failed");
  }
}

void ImmichSyncService::update(const Conditions& conditions, bool otaExclusive) {
  if (!active() && requestPending_ && requestReason_ == RequestReason::kInvitationRefresh &&
      !conditions.invitationVisible) requestPending_ = false;
  const bool journalPrepared = phase_ == Phase::kActivate && publication_ >= Publication::MoveOld;
  const auto gallery = anniversary::galleryWork(conditions.browsing, active(), journalPrepared);
  if (gallery == anniversary::GalleryWork::Hold && !processingActive()) return;
  const char* unsafeReason = conditions.abortNow ? "unsafe_abort"
      : otaExclusive ? "ota_priority"
      : gallery == anniversary::GalleryWork::Cancel ? "gallery_open"
      : (active() && !immichsync::safeToSync(conditions)) ? "unsafe_defer"
      : nullptr;
  if (processingActive() && unsafeReason != nullptr) {
    requestProcessingCancel(unsafeReason);
  }
  if (fetching_) {
    finishFetch();
    return;
  }
  if (diagnosticCancelArmed_ && workerSelfTestActive_ &&
      workerState() == diagnosticCancelPhase_) {
    const PhotoProcessingWorker::Progress progress = processingWorker_.progress();
    const bool workObserved = progress.token == processingJobToken_ &&
        ((diagnosticCancelPhase_ == PhotoProcessingWorker::State::kDecoding &&
          progress.decoderCallbacks != 0) ||
         (diagnosticCancelPhase_ == PhotoProcessingWorker::State::kComposing &&
          progress.composeRows != 0) ||
         (diagnosticCancelPhase_ == PhotoProcessingWorker::State::kEncoding &&
          progress.encoderWrites != 0 && progress.encoderWrittenBytes != 0));
    if (!workObserved) return;
    if (diagnosticCancelPhaseEnteredMs_ == 0) {
      diagnosticCancelPhaseEnteredMs_ = millis();
    }
    diagnosticCancelObservedMs_ = millis();
    Serial.printf("[PHOTO_CANCEL_DIAG] phase=%s observed_ms=%lu armed_ms=%lu callbacks=%lu compose_rows=%lu enc_writes=%lu enc_bytes=%lu\n",
                  workerStateName(diagnosticCancelPhase_),
                  static_cast<unsigned long>(diagnosticCancelObservedMs_),
                  static_cast<unsigned long>(diagnosticCancelStartedMs_),
                  static_cast<unsigned long>(progress.decoderCallbacks),
                  static_cast<unsigned long>(progress.composeRows),
                  static_cast<unsigned long>(progress.encoderWrites),
                  static_cast<unsigned long>(progress.encoderWrittenBytes));
    // Self-tests are deliberately outside processingActive(), so use the
    // worker token directly here. Production alarm cancellation continues to
    // operate only on real sync processing jobs.
    processingWorker_.cancel(processingJobToken_);
    diagnosticCancelArmed_ = false;
  }
  if (workerSelfTestActive_) {
    PhotoProcessingWorker::Result result;
    if (!processingWorker_.takeResult(result)) return;
    workerResult_ = result;
    workerResultAvailable_ = true;
    lastProcessingMs_ = result.durationMs;
    workerStackMinimumBytes_ = result.stackHighWaterBytes;
    const uint32_t expectedToken = processingJobToken_;
    processingJobToken_ = 0;
    bool valid = false;
    if (result.token == expectedToken &&
        result.state == PhotoProcessingWorker::State::kComplete) {
      if (workerSelfTestStage_ != PhotoProcessingWorker::DevelopmentStage::kComplete) {
        valid = true;  // stage completion is its own acceptance boundary.
      } else {
      SdArbiter::Guard sd(kMainSdWaitMs);
      uint16_t width = 0;
      uint16_t height = 0;
      valid = sd && validateBaselineFile(processingPartPath_) &&
              TJpgDec.getFsJpgSize(&width, &height,
                                         processingPartPath_, SD) == JDR_OK &&
              width == 320 && height == 240;
      }
    }
    Serial.printf(
        "[PHOTO_WORKER_TEST] result=%s valid=%s duration_ms=%lu "
        "decode_ms=%lu compose_ms=%lu encode_ms=%lu scale=1/%u decoded=%ux%u "
        "bytes=%lu/%lu enc_io=req:%lu,wrote:%lu,pos:%s%lu,size:%s%lu,reopen:%s%lu,write_fail:%s,pos_invalid:%s,flush_errno:%d,pos_errno:%d "
        "cancel_ms=%lu sd_release_ms=%lu callback=%ux%u callback_max_us=%lu "
        "callbacks=%lu callback_us=%llu checks=%lu heap_sample_us=%llu "
        "yield=%lu/%lluus sd_wait=%lu/%lluus "
        "dec_io=read:%lu/%lubytes/%lluus,seek:%lu/%lluus,short:%lu,eof:%lu,last:%lu+%lu=%lu,size:%lu "
        "raster_io=read:%lu/%lluus,seek:%lu/%lluus,write:%lu,req:%lu,wrote:%lu,expected_off:%lu,pos:%lu>%lu,errno:%d,pos_invalid:%s,valid:%s>%s,flush_errno:%d,final:%lu/%lu,checksum:%08lx/%08lx,stress:last:%u,ok:%u,ms:%lu,write_us:%lu,yield:%lu,max_gap_ms:%lu "
        "heap=%lu/%lu/%lu largest=%lu/%lu/%lu stack_min=%lu core=%d "
        "error_stage=%u decoder_error=%d encoder_error=%d dec_fail=draw:%s,reason:%u,cb:%lu,xywh:%u,%u,%u,%u,raster_write_fail:%lu,sd_wait_fail:%lu\n",
        workerStateName(result.state), valid ? "yes" : "no",
        static_cast<unsigned long>(result.durationMs),
        static_cast<unsigned long>(result.decodeMs),
        static_cast<unsigned long>(result.composeMs),
        static_cast<unsigned long>(result.encodeMs),
        result.decodeScale, result.decodedWidth, result.decodedHeight,
        static_cast<unsigned long>(result.claimedOutputBytes),
        static_cast<unsigned long>(result.actualOutputBytes),
         static_cast<unsigned long>(result.encoderWriteRequested),
         static_cast<unsigned long>(result.encoderWriteReturned),
         result.encoderPositionAvailable ? "" : "unavailable:",
         static_cast<unsigned long>(result.encoderPositionBeforeClose),
         result.encoderSizeAvailable ? "" : "unavailable:",
         static_cast<unsigned long>(result.encoderSizeBeforeClose),
         result.encoderReopenedSizeAvailable ? "" : "unavailable:",
         static_cast<unsigned long>(result.encoderReopenedSize),
        result.encoderWriteFailure ? "yes" : "no",
        result.encoderPositionInvalid ? "yes" : "no",
        result.encoderFlushErrno, result.encoderPositionErrno,
        static_cast<unsigned long>(result.cancelLatencyMs),
        static_cast<unsigned long>(result.sdReleaseLatencyMs),
        result.maxCallbackWidth, result.maxCallbackHeight,
        static_cast<unsigned long>(result.maxCallbackIntervalUs),
        static_cast<unsigned long>(result.decoderCallbacks),
        static_cast<unsigned long long>(result.decoderCallbackUs),
        static_cast<unsigned long>(result.cancelChecks),
        static_cast<unsigned long long>(result.heapSampleUs),
        static_cast<unsigned long>(result.yieldCalls),
        static_cast<unsigned long long>(result.yieldUs),
        static_cast<unsigned long>(result.sdWaitCalls),
        static_cast<unsigned long long>(result.sdWaitUs),
        static_cast<unsigned long>(result.decoderReadCalls),
        static_cast<unsigned long>(result.decoderReadBytes),
        static_cast<unsigned long long>(result.decoderReadUs),
        static_cast<unsigned long>(result.decoderSeekCalls),
        static_cast<unsigned long long>(result.decoderSeekUs),
        static_cast<unsigned long>(result.decoderShortReads),
        static_cast<unsigned long>(result.decoderEofReads),
        static_cast<unsigned long>(result.decoderLastReadOffset),
        static_cast<unsigned long>(result.decoderLastReadExpected),
        static_cast<unsigned long>(result.decoderLastReadActual),
        static_cast<unsigned long>(result.decoderFileSize),
        static_cast<unsigned long>(result.rasterReadCalls),
        static_cast<unsigned long long>(result.rasterReadUs),
        static_cast<unsigned long>(result.rasterSeekCalls),
        static_cast<unsigned long long>(result.rasterSeekUs),
        static_cast<unsigned long>(result.rasterWriteCalls),
        static_cast<unsigned long>(result.rasterWriteRequested),
        static_cast<unsigned long>(result.rasterWriteReturned),
        static_cast<unsigned long>(result.rasterWriteExpectedOffset),
        static_cast<unsigned long>(result.rasterWritePositionBefore),
        static_cast<unsigned long>(result.rasterWritePositionAfter),
        result.rasterWriteErrno,
        result.rasterWritePositionInvalid ? "yes" : "no",
        result.rasterFileValidBeforeWrite ? "yes" : "no",
        result.rasterFileValidAfterWrite ? "yes" : "no",
        result.rasterFlushErrno,
        static_cast<unsigned long>(result.rasterReopenedBytes),
        static_cast<unsigned long>(result.rasterExpectedBytes),
        static_cast<unsigned long>(result.rasterContentChecksum),
        static_cast<unsigned long>(result.rasterReopenedChecksum),
        result.rasterStressLastWrite, result.rasterStressSuccessfulWrites,
        static_cast<unsigned long>(result.rasterStressElapsedMs),
        static_cast<unsigned long>(result.rasterStressWriteUs),
        static_cast<unsigned long>(result.rasterStressYieldCalls),
        static_cast<unsigned long>(result.rasterStressMaxYieldGapMs),
        static_cast<unsigned long>(result.heapBefore),
        static_cast<unsigned long>(result.heapMinimum),
        static_cast<unsigned long>(result.heapAfter),
        static_cast<unsigned long>(result.largestBlockBefore),
        static_cast<unsigned long>(result.largestBlockMinimum),
        static_cast<unsigned long>(result.largestBlockAfter),
        static_cast<unsigned long>(result.stackHighWaterBytes),
        static_cast<int>(workerCore()), result.errorStage,
        result.decoderError, result.encoderError,
        result.decoderDrawFailed ? "yes" : "no",
        result.decoderDrawFailureReason,
        static_cast<unsigned long>(result.decoderFailureCallback),
        result.decoderFailureX, result.decoderFailureY,
        result.decoderFailureWidth, result.decoderFailureHeight,
        static_cast<unsigned long>(result.rasterWriteFailures),
         static_cast<unsigned long>(result.sdWaitFailures));
    if (diagnosticCancelObservedMs_ != 0) {
      Serial.printf(
          "[PHOTO_CANCEL_DIAG] phase=%s result=%s observed_to_result_ms=%lu "
          "worker_cancel_ms=%lu sd_release_ms=%lu output_retained=%s\n",
          workerStateName(diagnosticCancelPhase_), workerStateName(result.state),
          static_cast<unsigned long>(millis() - diagnosticCancelObservedMs_),
          static_cast<unsigned long>(result.cancelLatencyMs),
          static_cast<unsigned long>(result.sdReleaseLatencyMs),
          valid ? "yes" : "no");
      diagnosticCancelObservedMs_ = 0;
    }
    // Keep the validated result outside the active generation until the
    // explicit worker-render command has visually exercised TJpg_Decoder.
    // The input source is never removed by this test path.
    if (processingRasterPath_[0]) SD.remove(processingRasterPath_);
    processingRasterPath_[0] = '\0';
    workerSelfTestOutputReady_ = valid;
    if (!valid && processingPartPath_[0]) SD.remove(processingPartPath_);
    if (!valid) processingPartPath_[0] = '\0';
    workerSelfTestActive_ = false;
    workerSelfTestStage_ = PhotoProcessingWorker::DevelopmentStage::kComplete;
    workerReclaimPending_ = true;
    workerReclaimObservedMs_ = millis();
    processingCancelPending_ = false;
    return;
  }
  if (workerReclaimPending_ && !processingWorker_.running()) {
    // Yield at least one main-loop turn after task_ becomes null. The idle task
    // performs deferred FreeRTOS deletion; this records the actual allocator
    // state visible after that opportunity, not merely logical completion.
    if (millis() - workerReclaimObservedMs_ >= 20) {
      DIAG_PRINTF("[PHOTO_MEM] phase=worker_reclaimed free=%lu largest=%lu\n",
                    static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                    static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
      workerReclaimPending_ = false;
    }
  }
  if (diagnosticReadOnlyProbePending_) {
    if (otaExclusive || !immichsync::safeToSync(conditions)) return;
    diagnosticReadOnlyProbePending_ = false;
    const uint32_t heapBefore = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    const uint32_t largestBefore =
        heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    bool valid = false;
    if (!configured_) configured_ = loadConfig();
    if (configured_ && openGet("/api/albums?name=Mateja%20CLK", "application/json")) {
      StaticJsonDocument<64> filter;
      filter[0]["id"] = true;
      DynamicJsonDocument response(256);
      const DeserializationError error = deserializeJson(
          response, *stream_, DeserializationOption::Filter(filter));
      valid = !error && !response.overflowed() && response.is<JsonArray>();
      closeHttp();
    }
    const uint32_t heapAfter = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    const uint32_t largestAfter =
        heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    Serial.printf("[IMMICH_DIAG] readonly_get=%s heap=%lu>%lu largest=%lu>%lu\n",
                  valid ? "valid" : "failed",
                  static_cast<unsigned long>(heapBefore),
                  static_cast<unsigned long>(heapAfter),
                  static_cast<unsigned long>(largestBefore),
                  static_cast<unsigned long>(largestAfter));
    return;
  }
  if (workerSelfTestRequested_) {
    if (otaExclusive) return;
    if (!workerDevelopmentBusy_ && !immichsync::safeToSync(conditions)) return;
    workerDevelopmentBusy_ = false;
    if (!startWorkerSelfTest()) {
      workerSelfTestRequested_ = false;
      std::strcpy(lastError_, "worker_test_start_failed");
      Serial.println("[PHOTO_WORKER_TEST] start failed");
    }
    return;
  }
  if (processingActive() && unsafeReason != nullptr) {
    processDownloaded(conditions);
    return;
  }
  // After preparing the journal the transaction cannot be abandoned. Pause
  // for alarms; finish local verification/cleanup even if Wi-Fi goes away
  // or OTA is waiting for us to release exclusivity.
  if (journalPrepared) {
    if (conditions.abortNow || !conditions.sdMounted) return;
  } else if (active() && unsafeReason != nullptr) {
    deferActive(unsafeReason);
    return;
  }
  if (phase_ == Phase::kDownload) { pumpDownload(conditions); return; }
  if (phase_ == Phase::kProcess) {
    if (!processDownloaded(conditions)) fail("process_failed");
    return;
  }
  if (phase_ == Phase::kAlbum || phase_ == Phase::kMetadata) {
    if (!startFetch()) fail("fetch_start_failed");
    return;
  }
  if (phase_ == Phase::kPrepare) {
    if (comparison_) {
      if (!compareNextRecord()) fail("compare_failed");
      if (!comparison_) pipelineMigration_ = false;
      return;
    }
    if (recordIndex_ == 0 && accumulated_ != 0 &&
        (changed_ == 0 || pipelineMigration_)) {
      // A complete exact-name album with at least two validated assets is an
      // authorized replacement, including a deliberate 26 -> 2 transition.
      // Pagination, IDs, downloads, staging, journaling and activation checks
      // remain mandatory; only the old percentage shrink heuristic is gone.
      if (!prepareStage()) {
        char reason[sizeof(lastError_)];
        std::snprintf(reason, sizeof(reason), "%s", lastError_);
        fail(std::strcmp(reason, "none") == 0 ? "prepare_failed" : reason);
      }
      return;
    }
    if (recordIndex_ >= remoteCount_) {
      publication_ = Publication::Manifest;
      phase_ = Phase::kActivate;
      return;
    }
    if (!beginNextRecord()) fail("record_failed");
    return;
  }
  if (phase_ == Phase::kActivate) {
    if (publication_ != Publication::Done) {
      if (!activate()) fail("activation_failed");
      return;  // Anniversary persistence gets a separate scheduler turn.
    }
    // Publication is complete and the current remote manifest is from this
    // exact authenticated transaction. Reconcile one mapped local per main
    // loop turn; never inspect a partial or failed fetch, never change remote.
    if(localReconcileSlot_<localmem::kSlots+localmem::kDeleteSlots){
      if(!conditions.otaClear||conditions.browsing||!conditions.wifiConnected||!conditions.alarmArmed||conditions.alarmAudio||conditions.minutesUntilAlarm<=15)localReconcileSlot_=localmem::kSlots+localmem::kDeleteSlots;
      const time_t epoch=time(nullptr);char dest[65];immichdestination::digest(config_,dest);
      if(epoch>=1700000000&&immichconfig::validAlbumId(albumId_)&&!strcmp(PhotoService::committedStatePath(),kStatePath)){
        while(localReconcileSlot_<localmem::kSlots+localmem::kDeleteSlots){const unsigned slot=localReconcileSlot_++;char asset[37];if(slot>=localmem::kSlots){if(localmem::deletionCacheCandidate(slot-localmem::kSlots,dest,albumId_,asset)){bool present=false;if(completeAlbumMembership(kStatePath,remoteCount_,asset,present)&&!present)localmem::clearConfirmedDeletion(slot-localmem::kSlots,dest,albumId_,asset);return;}continue;}if(!localmem::membershipCandidate(slot,dest,asset))continue;
          bool present=false;if(completeAlbumMembership(kStatePath,remoteCount_,asset,present))localmem::reconcileMembership(slot,dest,albumId_,asset,present,uint32_t(epoch));
          return;
        }
      }else localReconcileSlot_=localmem::kSlots+localmem::kDeleteSlots;
    }
    const bool completedAdopt = adoptMode_;
    adoptMode_ = false;
    lastSuccessfulRemoteCount_ = remoteCount_;
    // The promoted manifest is already reloaded by activate(); keep status in
    // sync with that new active generation rather than the pre-promotion state.
    localCount_ = remoteCount_;
    lastSyncMs_ = millis();
    std::strcpy(lastError_, "none");
    phase_ = Phase::kIdle;
    requestPending_ = false;
    ++completion_.sequence;
    completion_.reason = activeReason_;
    completion_.success = true;
    completion_.changed = true;
    completion_.remoteCount = remoteCount_;
    completion_.newCount = transactionNewCount_;
    completion_.error = lastError_;
    SD.remove(kRemotePath);
    DIAG_PRINTF("[PHOTO_SYNC] complete remote=%u changed=%u downloaded=%u processed=%u\n",
                   remoteCount_, changed_, downloaded_, processed_);
    if (completedAdopt) {
      Serial.printf(
          "[PHOTO_SYNC] adopt_remote complete remote=%u "
          "last_successful_remote_count=%u\n",
          remoteCount_, lastSuccessfulRemoteCount_);
    }
    return;
  }

  if (!requestPending_ || otaExclusive) return;
  if (!immichsync::safeToSync(conditions)) {
    return;
  }
  activeReason_ = requestReason_;
  if (!configured_) {
    configured_ = loadConfig();
    if (!configured_) { fail(lastError_); return; }
  }
  adoptMode_ = adoptRemoteRequested_;
  adoptRemoteRequested_ = false;
  if (adoptMode_) {
    Serial.println(
        "[PHOTO_SYNC] adopt_remote transaction start (shrink guard bypass)");
  }
  // Every per-cycle counter must be cleared here. recordIndex_ in particular
  // is what gates the shrink guard in kPrepare (`recordIndex_ == 0`): a cycle
  // that followed a successful one used to start with recordIndex_ ==
  // remoteCount_, skip the guard entirely and jump to kActivate with nothing
  // staged, failing every cycle with activation_failed until the next reboot.
  remoteCount_ = changed_ = downloaded_ = processed_ = 0;
  pipelineMigration_ = false;
  recordIndex_ = 0;localReconcileSlot_=0;
  phase_ = Phase::kAlbum;
  char host[128] = "invalid";
  configHost(config_.baseUrl, host, sizeof(host));
  Serial.printf("[PHOTO_SYNC] started host=%s\n", host);
}

void ImmichSyncService::printStatus() const {
  const char* phase = "idle";
  switch (phase_) {
    case Phase::kIdle: phase = "idle"; break;
    case Phase::kAlbum: phase = "album"; break;
    case Phase::kMetadata: phase = "metadata"; break;
    case Phase::kPrepare: phase = "prepare"; break;
    case Phase::kDownload: phase = "download"; break;
    case Phase::kProcess: phase = "process"; break;
    case Phase::kActivate: phase = "activate"; break;
  }
  Serial.printf(
      "[PHOTOS_STATUS] source=immich album=Mateja CLK remote=%u local=%u "
      "changed=%u sync_state=%s last_sync=%u error=%s "
      "adopt=%s "
      "worker=%s state=%s core=%d job=%lu phase=%s "
      "cancel_pending=%s last_cancel_ms=%lu last_process_ms=%lu "
      "worker_stack_min=%lu isolation=%s reclaim_pending=%s heap=%lu largest=%lu\n",
      remoteCount_, localCount_, changed_, active() ? "active" : pending() ? "pending" : "idle",
      lastSyncMs_, lastError_,
      adoptMode_ ? "active" : adoptRemoteRequested_ ? "pending" : "none",
      processingWorker_.running() ? "ready" : "dormant",
      workerStateName(), static_cast<int>(workerCore()),
      static_cast<unsigned long>(processingJobToken_), phase,
      processingCancelPending_ ? "yes" : "no",
      static_cast<unsigned long>(lastProcessingCancelMs_),
      static_cast<unsigned long>(lastProcessingMs_),
       static_cast<unsigned long>(workerStackMinimumBytes_),
       maintenanceIsolation_ ? "on" : "off",
       workerReclaimPending_ ? "yes" : "no",
      static_cast<unsigned long>(esp_get_free_heap_size()),
      static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
}
