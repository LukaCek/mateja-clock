#include "PhotoService.h"

#include <ArduinoJson.h>
#include <SD.h>
#include <TJpg_Decoder.h>

#include <cstring>

#include "hardware_pins.h"
#include "HomeLogic.h"
#include "SdArbiter.h"
#include "LocalMemoryStore.h"
#include "SdStartupRecovery.h"
#include "DiagnosticLog.h"

namespace {

constexpr char kManifestPath[] = "/clock/manifest.json";
#if defined(MATEJA_SD_DIAGNOSTIC_FREQUENCY)
constexpr uint32_t kSdFrequency = MATEJA_SD_DIAGNOSTIC_FREQUENCY;
#else
constexpr uint32_t kSdFrequency = 10000000;
#endif
constexpr uint16_t kExpectedWidth = 320;
constexpr uint16_t kExpectedHeight = 240;
constexpr uint32_t kSdWaitMs = 25;

bool insideRoundedRect(int16_t px, int16_t py, int16_t x, int16_t y,
                       int16_t width, int16_t height, int16_t radius) {
  if (px < x || py < y || px >= x + width || py >= y + height) {
    return false;
  }
  int16_t cornerX = px;
  int16_t cornerY = py;
  if (px < x + radius) {
    cornerX = x + radius;
  } else if (px >= x + width - radius) {
    cornerX = x + width - radius - 1;
  }
  if (py < y + radius) {
    cornerY = y + radius;
  } else if (py >= y + height - radius) {
    cornerY = y + height - radius - 1;
  }
  const int16_t dx = px - cornerX;
  const int16_t dy = py - cornerY;
  return dx * dx + dy * dy <= radius * radius;
}

}  // namespace

PhotoService* PhotoService::activeInstance_ = nullptr;
bool PhotoService::previous_ = false;

const char* PhotoService::committedStatePath() {
  return previous_ ? "/clock/immich_sync.prev" : "/clock/immich_sync.json";
}

PhotoService::PhotoService(Adafruit_SPITFT& display, SPIClass& sdSpi)
    : display_(display), sdSpi_(sdSpi) {}

PhotoService::StartResult PhotoService::begin(bool (*recoverStorage)()) {
  pinMode(pins::kSdChipSelect, OUTPUT);
  digitalWrite(pins::kSdChipSelect, HIGH);
  sdSpi_.begin(pins::kSdClock, pins::kSdMiso, pins::kSdMosi,
               pins::kSdChipSelect);
  uint32_t frequency = kSdFrequency;
  const auto attempt=[&](unsigned number,uint32_t hz){
    const uint32_t start=millis();
    // Explicitly prohibit filesystem formatting, including on failed mount.
    const bool mounted=SD.begin(pins::kSdChipSelect,sdSpi_,hz,"/sd",5,false);
    DIAG_PRINTF("[SD_INFO] mount attempt=%u hz=%u ms=%u ok=%u\n",number,unsigned(hz),unsigned(millis()-start),unsigned(mounted));
    return mounted;
  };
  const auto cleanup=[&](){
    SD.end();
    digitalWrite(pins::kSdChipSelect,HIGH);
  };
  const auto recover=[&](uint32_t settleMs){
    cleanup();
    // Dedicated VSPI is solely for this SD card. The failed driver mount
    // is already unregistered; restart only the bus (not card power).
    sdSpi_.end();
    pinMode(pins::kSdChipSelect,OUTPUT);
    digitalWrite(pins::kSdChipSelect,HIGH);
    delay(settleMs);
    sdSpi_.begin(pins::kSdClock,pins::kSdMiso,pins::kSdMosi,pins::kSdChipSelect);
    digitalWrite(pins::kSdChipSelect,HIGH);
    sdSpi_.beginTransaction(SPISettings(sdstartup::kRecoveryClockHz,MSBFIRST,SPI_MODE0));
    for(unsigned i=0;i<sdstartup::kRecoveryBytes;++i)sdSpi_.transfer(0xff);
    sdSpi_.endTransaction();
    DIAG_PRINTF("[SD_INFO] retry bus reinitialized settle_ms=%u CS-high idle clocks sent\n",unsigned(settleMs));
  };
  if(!sdstartup::mount(kSdFrequency,frequency,attempt,recover,cleanup)){
    DIAG_PRINTLN("[SD_INFO] SD mount failed");
    return StartResult::kSdUnavailable;
  }
  // Arduino-ESP32's legacy SD driver persists this requested frequency and
  // creates every runtime SPI transaction with it. There is no public API for
  // the post-divider hardware clock, so report the exact request explicitly.
  Serial.printf("[PHOTO] SD mounted card_mb=%llu spi_request_hz=%lu\n",
                SD.cardSize() / (1024ULL * 1024ULL),
                static_cast<unsigned long>(frequency));

  if (recoverStorage != nullptr && !recoverStorage()) {
    Serial.println("[PHOTO] sync recovery failed");
  }

  if (!loadManifest(kManifestPath, true)) {
    return StartResult::kInvalidManifest;
  }

  restoreJpegRenderer();
  recordHeap();
  return StartResult::kReady;
}

bool PhotoService::reloadManifest() {
  SdArbiter::Guard sd(kSdWaitMs);
  if (!sd) return false;

  const uint16_t oldCount = photoCount_;
  const uint16_t oldIndex = currentIndex_;
  if (!loadManifest(kManifestPath, false)) return false;

  StaticJsonDocument<64> filter;
  filter["count"] = true;
  StaticJsonDocument<64> manifest;
  File file = SD.open(kManifestPath, FILE_READ);
  if (!file || deserializeJson(manifest, file,
                               DeserializationOption::Filter(filter))) {
    if (file) file.close();
    return false;
  }
  file.close();
  const uint32_t count = manifest["count"] | 0U;
  if (count == 0 || count > 9999) return false;
  photoCount_ = static_cast<uint16_t>(count);
  if (oldIndex == kNoPhoto) {
    currentIndex_ = kNoPhoto;
  } else {
    currentIndex_ = min<uint16_t>(oldIndex, photoCount_ - 1);
  }
  restoreJpegRenderer();
  // Decode the replacement fully without painting over a live UI while
  // incremental retirement of the previous directory is still in progress.
  verifying_ = true;
  const bool decoded = renderCurrent();
  verifying_ = false;
  if (!decoded) {
    photoCount_ = oldCount;
    currentIndex_ = oldIndex;
    restoreJpegRenderer();
    return false;
  }
  return true;
}

void PhotoService::restoreJpegRenderer() {
  activeInstance_ = this;
  TJpgDec.setJpgScale(1);
  TJpgDec.setSwapBytes(false);
  TJpgDec.setCallback(jpegBlock);
}

bool PhotoService::loadManifest(const char* path, bool apply) {
  SdArbiter::Guard sd(kSdWaitMs);
  if (!sd) return false;

  File file = SD.open(path, FILE_READ);
  if (!file) {
    Serial.printf("[PHOTO] manifest open failed path=%s\n", path);
    return false;
  }

  StaticJsonDocument<64> filter;
  filter["version"] = true;
  filter["count"] = true;
  StaticJsonDocument<128> manifest;
  const DeserializationError error = deserializeJson(
      manifest, file, DeserializationOption::Filter(filter));
  file.close();

  if (error || manifest.overflowed() ||
      !manifest["version"].is<uint32_t>() ||
      !manifest["count"].is<uint32_t>()) {
    Serial.printf("[PHOTO] manifest parse/schema failed error=%s overflow=%s\n",
                  error.c_str(), manifest.overflowed() ? "yes" : "no");
    return false;
  }

  const uint32_t version = manifest["version"].as<uint32_t>();
  const uint32_t count = manifest["count"].as<uint32_t>();
  if (version != 1 || count == 0 || count > 9999) {
    Serial.printf("[PHOTO] manifest values invalid version=%u count=%u\n",
                  version, count);
    return false;
  }

  if (apply) {
    photoCount_ = static_cast<uint16_t>(count);
  }
  Serial.printf("[PHOTO] manifest ready path=%s count=%u\n", path,
                static_cast<unsigned>(count));
  return true;
}

bool PhotoService::jpegBlock(int16_t x, int16_t y, uint16_t width,
                             uint16_t height, uint16_t* pixels) {
  if (activeInstance_ == nullptr || x < 0 || y < 0 ||
      x + width > activeInstance_->display_.width() ||
      y + height > activeInstance_->display_.height()) {
    return false;
  }
  if (activeInstance_->verifying_) return true;
  if (activeInstance_->bottomGradientEnabled_) {
    constexpr int16_t kGradientTop = 132;
    constexpr uint16_t kBottomScale = 82;
    constexpr uint16_t kScaleRange = 255 - kBottomScale;
    constexpr uint16_t kGradientHeight = kExpectedHeight - 1 - kGradientTop;
    for (uint16_t row = 0; row < height; ++row) {
      const int16_t screenY = y + row;
      if (screenY <= kGradientTop) {
        continue;
      }
      const uint16_t scale =
          255 - static_cast<uint16_t>(screenY - kGradientTop) * kScaleRange /
                    kGradientHeight;
      uint16_t* line = pixels + static_cast<uint32_t>(row) * width;
      for (uint16_t column = 0; column < width; ++column) {
        const uint16_t color = line[column];
        const uint16_t red = ((color >> 11) & 0x1F) * scale / 255;
        const uint16_t green = ((color >> 5) & 0x3F) * scale / 255;
        const uint16_t blue = (color & 0x1F) * scale / 255;
        line[column] = static_cast<uint16_t>((red << 11) | (green << 5) | blue);
      }
    }

    // Lightly blend the photo under the top controls so their outlined button
    // surfaces remain readable without opaque panels or a framebuffer.
    for (uint16_t row = 0; row < height; ++row) {
      const int16_t screenY = y + row;
      if (screenY > 36) {
        continue;
      }
      uint16_t* line = pixels + static_cast<uint32_t>(row) * width;
      for (uint16_t column = 0; column < width; ++column) {
        const int16_t screenX = x + column;
        if (!insideRoundedRect(screenX, screenY, 5, 5, 26, 27, 7) &&
            !insideRoundedRect(screenX, screenY, 280, 5, 32, 27, 7)) {
          continue;
        }
        constexpr uint16_t alpha = 60;
        const uint16_t color = line[column];
        const uint16_t red = (((color >> 11) & 0x1F) * (255 - alpha) +
                              31 * alpha) /
                             255;
        const uint16_t green = (((color >> 5) & 0x3F) * (255 - alpha) +
                                61 * alpha) /
                               255;
        const uint16_t blue = ((color & 0x1F) * (255 - alpha) + 27 * alpha) /
                              255;
        line[column] = static_cast<uint16_t>((red << 11) | (green << 5) | blue);
      }
    }
  }
  activeInstance_->display_.setAddrWindow(x, y, width, height);
  activeInstance_->display_.writePixels(pixels,
                                        static_cast<uint32_t>(width) * height);
  return true;
}

bool PhotoService::renderIndex(uint16_t index) {
  SdArbiter::Guard sd(kSdWaitMs);
  if (!sd) return false;

  if(localmem::hasHiddenRemote()){
    // Never show a removed asset from a still-committed older cache. The
    // generation stays structurally intact until normal successful sync.
    File state=SD.open(committedStatePath(),FILE_READ);StaticJsonDocument<256> row;
    if(!state||deserializeJson(row,state))return false;
    for(uint16_t i=0;i<=index;++i){row.clear();if(deserializeJson(row,state)||!row["id"].is<const char*>())return false;}
    if(localmem::deletionHidden(row["id"].as<const char*>()))return false;
  }
  char path[48];
  snprintf(path, sizeof(path), previous_ ? "/clock/photos_prev/photo_%04u.jpg"
                                         : "/clock/photos/photo_%04u.jpg", index + 1);

  if (!SD.exists(path)) {
    ++stats_.failedRenders;
    Serial.printf("[PHOTO] missing filename=%s\n", path);
    recordHeap();
    return false;
  }

  uint16_t width = 0;
  uint16_t height = 0;
  const JRESULT sizeResult = TJpgDec.getFsJpgSize(&width, &height, path, SD);
  if (sizeResult != JDR_OK || width != kExpectedWidth ||
      height != kExpectedHeight) {
    ++stats_.failedRenders;
    Serial.printf("[PHOTO] rejected filename=%s result=%u size=%ux%u\n", path,
                  static_cast<unsigned>(sizeResult), width, height);
    recordHeap();
    return false;
  }

  const uint32_t heapBefore = ESP.getFreeHeap();
  const uint32_t startedAt = millis();
  display_.startWrite();
  const JRESULT result = TJpgDec.drawFsJpg(0, 0, path, SD);
  display_.endWrite();
  const uint32_t elapsedMs = millis() - startedAt;
  const uint32_t heapAfter = ESP.getFreeHeap();

  if (result != JDR_OK) {
    ++stats_.failedRenders;
    Serial.printf(
        "[PHOTO] decode failed filename=%s result=%u render_ms=%u free_heap=%u\n",
        path, static_cast<unsigned>(result), elapsedMs, heapAfter);
    recordHeap();
    return false;
  }

  currentIndex_ = index;
  if (verifying_) return true;
  ++stats_.successfulRenders;
  stats_.lastRenderMs = elapsedMs;
  stats_.totalRenderMs += elapsedMs;
  stats_.maximumRenderMs = max(stats_.maximumRenderMs, elapsedMs);
  recordHeap();
  Serial.printf(
      "PHOTO filename=%s render_ms=%u heap_before=%u free_heap=%u delta=%ld\n",
      path, elapsedMs, heapBefore, heapAfter,
      static_cast<long>(heapAfter) - static_cast<long>(heapBefore));
  return true;
}

bool PhotoService::renderTemporaryJpeg(const char* path) {
  restoreJpegRenderer();
  if (path == nullptr || path[0] == '\0') return false;
  SdArbiter::Guard sd(kSdWaitMs);
  if (!sd) return false;
  uint16_t width = 0;
  uint16_t height = 0;
  if (!SD.exists(path) ||
      TJpgDec.getFsJpgSize(&width, &height, path, SD) != JDR_OK ||
      width != kExpectedWidth || height != kExpectedHeight) {
    Serial.printf("[PHOTO_TEST] render rejected path=%s size=%ux%u\n", path,
                  width, height);
    return false;
  }
  const uint32_t startedAt = millis();
  display_.startWrite();
  const JRESULT result = TJpgDec.drawFsJpg(0, 0, path, SD);
  display_.endWrite();
  recordHeap();
  Serial.printf("[PHOTO_TEST] render path=%s result=%u render_ms=%u heap=%u\n",
                path, static_cast<unsigned>(result), millis() - startedAt,
                ESP.getFreeHeap());
  return result == JDR_OK;
}

bool PhotoService::validateLocalFrame(const char* path) {
  // The local portal owns the gallery decoder while setup is active. Decode
  // the complete small frame without painting or allocating a display buffer.
  SdArbiter::Guard sd(kSdWaitMs);if(!sd)return false;
  uint16_t w=0,h=0;if(TJpgDec.getFsJpgSize(&w,&h,path,SD)!=JDR_OK||w!=320||h!=240)return false;
  TJpgDec.setJpgScale(1);TJpgDec.setSwapBytes(false);
  TJpgDec.setCallback([](int16_t,int16_t,uint16_t,uint16_t,uint16_t*){return true;});
  const bool ok=TJpgDec.drawFsJpg(0,0,path,SD)==JDR_OK;
  if(activeInstance_)activeInstance_->restoreJpegRenderer();else TJpgDec.setCallback(jpegBlock);
  return ok;
}
bool PhotoService::renderAssetId(const char* assetId) {
  if (!assetId || !assetId[0] || localmem::deletionHidden(assetId)) return false;
  if(localmem::isLocalId(assetId)){char path[64];return localmem::pathForId(assetId,path,sizeof(path))&&renderTemporaryJpeg(path);}
  SdArbiter::Guard sd(kSdWaitMs);
  if (!sd) return false;
  File state = SD.open(committedStatePath(), FILE_READ);
  if (!state) return false;
  StaticJsonDocument<256> doc;
  if (deserializeJson(doc, state)) { state.close(); return false; }
  while (state.available()) {
    doc.clear();
    if (deserializeJson(doc, state) || !doc["id"].is<const char*>() ||
        !doc["filename"].is<const char*>()) {
      state.close();
      return false;
    }
    if (std::strcmp(doc["id"].as<const char*>(), assetId) == 0) {
      char path[96];
      std::snprintf(path, sizeof(path), previous_ ? "/clock/photos_prev/%s" : "/clock/photos/%s",
                    doc["filename"].as<const char*>());
      state.close();
      uint16_t width = 0;
      uint16_t height = 0;
      if (TJpgDec.getFsJpgSize(&width, &height, path, SD) != JDR_OK ||
          width != kExpectedWidth || height != kExpectedHeight) return false;
      const uint32_t startedAt = millis();
      display_.startWrite();
      const JRESULT result = TJpgDec.drawFsJpg(0, 0, path, SD);
      display_.endWrite();
      stats_.lastRenderMs = millis() - startedAt;
      return result == JDR_OK;
    }
  }
  state.close();
  return false;
}

bool PhotoService::renderFrom(uint16_t firstIndex, int8_t direction) {
  SdArbiter::Guard sd(kSdWaitMs);
  if (!sd) return false;

  if (photoCount_ == 0) {
    return false;
  }
  uint16_t index = firstIndex;
  for (uint16_t attempt = 0; attempt < photoCount_; ++attempt) {
    if (renderIndex(index)) {
      return true;
    }
    index = direction > 0 ? (index + 1) % photoCount_
                          : (index + photoCount_ - 1) % photoCount_;
  }
  Serial.println("[PHOTO] no valid JPEG assets found");
  return false;
}

bool PhotoService::next() {
  const uint16_t first = currentIndex_ == kNoPhoto
                             ? 0
                             : (currentIndex_ + 1) % photoCount_;
  return renderFrom(first, 1);
}

bool PhotoService::previous() {
  const uint16_t first = currentIndex_ == kNoPhoto
                             ? photoCount_ - 1
                             : (currentIndex_ + photoCount_ - 1) % photoCount_;
  return renderFrom(first, -1);
}

bool PhotoService::random() {
  if (photoCount_ == 0) {
    return false;
  }
  const uint16_t first = static_cast<uint16_t>(home::chooseRandomIndex(
      photoCount_, currentIndex_, esp_random()));
  return renderFrom(first, 1);
}

bool PhotoService::renderCurrent() {
  if (currentIndex_ == kNoPhoto) {
    return random();
  }
  if (renderIndex(currentIndex_)) {
    return true;
  }
  return renderFrom((currentIndex_ + 1) % photoCount_, 1);
}

bool PhotoService::runFailureSelfTest() {
  constexpr char kCorruptPath[] = "/clock/photos/photo_9999.jpg";
  constexpr char kBadManifestPath[] = "/clock/.bad_manifest.tmp";
  Serial.println("[PHOTO_TEST] missing/corrupt recovery starting");

  const bool missingSkipped = renderFrom(photoCount_, 1);

  if (SD.exists(kCorruptPath)) {
    Serial.println("[PHOTO_TEST] refusing to overwrite existing photo_9999.jpg");
    return false;
  }
  File corrupt = SD.open(kCorruptPath, FILE_WRITE);
  if (!corrupt) {
    Serial.println("[PHOTO_TEST] could not create temporary corrupt JPEG");
    return false;
  }
  constexpr uint8_t kInvalidJpeg[] = {0xFF, 0xD8, 0x00, 0x11, 0x22, 0x33};
  const size_t written = corrupt.write(kInvalidJpeg, sizeof(kInvalidJpeg));
  corrupt.close();
  if (written != sizeof(kInvalidJpeg)) {
    SD.remove(kCorruptPath);
    Serial.println("[PHOTO_TEST] temporary corrupt JPEG write failed");
    return false;
  }

  const bool corruptSkipped = renderFrom(9998, 1);
  const bool removed = SD.remove(kCorruptPath);

  if (SD.exists(kBadManifestPath)) {
    SD.remove(kBadManifestPath);
  }
  File badManifest = SD.open(kBadManifestPath, FILE_WRITE);
  bool manifestRejected = false;
  bool manifestRemoved = false;
  if (badManifest) {
    badManifest.print("{not valid json");
    badManifest.close();
    manifestRejected = !loadManifest(kBadManifestPath, false);
    manifestRemoved = SD.remove(kBadManifestPath);
  }

  const bool passed = missingSkipped && corruptSkipped && removed &&
                      manifestRejected && manifestRemoved;
  Serial.printf(
      "[PHOTO_TEST] failure recovery=%s corrupt_removed=%s "
      "bad_manifest_rejected=%s manifest_removed=%s free_heap=%u\n",
      passed ? "PASS" : "FAIL", removed ? "yes" : "no",
      manifestRejected ? "yes" : "no", manifestRemoved ? "yes" : "no",
      ESP.getFreeHeap());
  return passed;
}

uint16_t PhotoService::currentNumber() const {
  return currentIndex_ == kNoPhoto ? 0 : currentIndex_ + 1;
}

void PhotoService::recordHeap() {
  stats_.minimumFreeHeap = min(stats_.minimumFreeHeap, ESP.getFreeHeap());
}

void PhotoService::printStats() const {
  const uint32_t average = stats_.successfulRenders == 0
                               ? 0
                               : stats_.totalRenderMs / stats_.successfulRenders;
  Serial.printf(
      "[PHOTO_STATS] count=%u current=%u rendered=%u failed=%u avg_ms=%u "
      "max_ms=%u min_heap=%u free_heap=%u\n",
      photoCount_, currentNumber(), stats_.successfulRenders,
      stats_.failedRenders, average, stats_.maximumRenderMs,
      stats_.minimumFreeHeap, ESP.getFreeHeap());
}
