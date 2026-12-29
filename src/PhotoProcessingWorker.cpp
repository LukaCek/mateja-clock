#include "PhotoProcessingWorker.h"
#include "PhotoResample.h"
#include "EncoderTelemetry.h"

#include <JPEGDEC.h>
#undef INTELSHORT
#undef INTELLONG
#undef MOTOSHORT
#undef MOTOLONG
#include <JPEGENC.h>
#include <SD.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <new>
#include <memory>

namespace {

enum ErrorStage : uint8_t {
  kErrorNone,
  kErrorAllocate,
  kErrorSdSession,
  kErrorRasterOpen,
  kErrorDecoderOpen,
  kErrorRasterReserve,
  kErrorDecode,
  kErrorRasterRead,
  kErrorEncoderOpen,
  kErrorEncoderBegin,
  kErrorEncodeMcu,
  kErrorEncoderClose,
};

enum DecoderDrawFailure : uint8_t {
  kDrawFailureNone,
  kDrawFailureCancelled,
  kDrawFailureGeometry,
  kDrawFailureRasterWrite,
};

constexpr const char* kDevelopmentBusyPrefix = "/clock/.devbusy_";
constexpr size_t kDevelopmentBusyPrefixLength = 16;
constexpr uint32_t kDevelopmentBusyFallbackMs = 30000;

constexpr uint16_t kOutputWidth = 320;
constexpr uint16_t kOutputHeight = 240;
// JPEGDEC emits MCU-aligned rows at every supported scale (8, 4 or 2 rows).
// Eight keeps the decode stripe below the former 384x16 allocation even when
// the corrected scale rule retains a 512-540 pixel raster.
constexpr uint16_t kBandRows = 8;
constexpr uint16_t kBackgroundWidth = 40;
constexpr uint16_t kBackgroundHeight = 30;
constexpr uint32_t kMaximumRasterBytes = 4U * 1024U * 1024U;
constexpr uint16_t kRasterStressWidth = 400;
constexpr uint16_t kRasterStressRows = 2;
constexpr uint16_t kRasterStressWrites = 150;
constexpr size_t kRasterStressWriteBytes =
    kRasterStressWidth * kRasterStressRows * sizeof(uint16_t);
// Development-only scratch is allocated only for the explicit stress job.

struct ProcessingContext {
  PhotoProcessingWorker* worker = nullptr;
  PhotoProcessingWorker::SdHooks hooks;
  PhotoProcessingWorker::Result* result = nullptr;
  File raster;
  bool decoderFileOpen = false;
  uint32_t decoderFileSize = 0;
  bool outputFileOpen = false;
  uint32_t outputFileBytes = 0;
  bool outputWriteFailure = false;
  char outputPath[PhotoProcessingWorker::kPathCapacity]{};
  bool failed = false;
  bool cancelled = false;
  uint16_t sourceWidth = 0;
  uint16_t sourceHeight = 0;
  uint16_t* decodeBand = nullptr;
  uint16_t decodeBandY = UINT16_MAX;
  uint16_t decodeBandHeight = 0;
  uint32_t previousCallbackUs = 0;
  uint32_t lastSdReleaseMs = 0;
  bool sdSessionOwned = false;
  bool decodeOnly = false;
  uint32_t rasterWriteFailures = 0;
  uint32_t sdWaitFailures = 0;
  uint32_t lastYieldMs = 0;
  uint32_t lastHeapSampleMs = 0;
  enum class IoPhase : uint8_t { kOther, kDecoder, kRaster } ioPhase = IoPhase::kOther;
};

ProcessingContext* activeContext = nullptr;

void logMemory(const char* phase) {
  multi_heap_info_t info{};
  heap_caps_get_info(&info, MALLOC_CAP_8BIT);
  Serial.printf("[PHOTO_MEM] phase=%s free=%lu largest=%lu allocated=%lu "
                "alloc_blocks=%lu free_blocks=%lu\n", phase,
                static_cast<unsigned long>(info.total_free_bytes),
                static_cast<unsigned long>(info.largest_free_block),
                static_cast<unsigned long>(info.total_allocated_bytes),
                static_cast<unsigned long>(info.allocated_blocks),
                static_cast<unsigned long>(info.free_blocks));
}

bool beforeSd(ProcessingContext& context) {
  const uint32_t startedUs = micros();
  if (context.sdSessionOwned) return true;
  if (context.hooks.beforeAccess) {
    const bool ok = context.hooks.beforeAccess(context.hooks.context);
    context.result->sdWaitCalls++;
    context.result->sdWaitUs += static_cast<uint32_t>(micros() - startedUs);
    return ok;
  }
  return true;
}

void afterSd(ProcessingContext& context) {
  if (context.sdSessionOwned) return;
  if (context.hooks.afterAccess) {
    context.hooks.afterAccess(context.hooks.context);
  }
  if (context.worker->cancelRequested()) context.lastSdReleaseMs = millis();
}

bool beginSdSession(ProcessingContext& context) {
  if (context.sdSessionOwned) return true;
  if (!beforeSd(context)) return false;
  context.sdSessionOwned = true;
  return true;
}

void endSdSession(ProcessingContext& context) {
  if (!context.sdSessionOwned) return;
  context.sdSessionOwned = false;
  if (context.hooks.afterAccess) {
    context.hooks.afterAccess(context.hooks.context);
  }
  if (context.worker->cancelRequested()) context.lastSdReleaseMs = millis();
}

bool checkCancelled(ProcessingContext& context) {
  ++context.result->cancelChecks;
  // Cancellation is intentionally cheap enough for every JPEGDEC callback.
  // Heap inspection is diagnostic/telemetry and, on this target, querying the
  // largest block walks allocator state; sampling it at every 2x2 MCU turns a
  // sub-second decode into tens of seconds.
  context.cancelled = context.cancelled || context.worker->cancelRequested();
  if (context.cancelled) return true;
  const uint32_t now = millis();
  if (now - context.lastHeapSampleMs >= 100) {
    context.lastHeapSampleMs = now;
    const uint32_t startedUs = micros();
  const uint32_t heap = heap_caps_get_free_size(MALLOC_CAP_8BIT);
  const uint32_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  context.result->heapMinimum = std::min(context.result->heapMinimum, heap);
  context.result->largestBlockMinimum =
      std::min(context.result->largestBlockMinimum, largest);
    context.result->heapSampleUs += static_cast<uint32_t>(micros() - startedUs);
  }
  // The worker runs at the idle priority on core 0. A CPU-bound phase (JPEG
  // MCU decode above all) that never blocks would otherwise starve IDLE0 past
  // the task watchdog window and abort the whole device, so yield on a bounded
  // cadence. This callback is reached at least once per MCU.
  if (now - context.lastYieldMs >= 20) {
    context.lastYieldMs = now;
    const uint32_t yieldStartedUs = micros();
    vTaskDelay(1);
    ++context.result->yieldCalls;
    context.result->yieldUs += static_cast<uint32_t>(micros() - yieldStartedUs);
  }
  return false;
}

bool removeFile(ProcessingContext& context, const char* path) {
  if (!beforeSd(context)) return false;
  const bool removed = !SD.exists(path) || SD.remove(path);
  afterSd(context);
  return removed;
}

bool seekFile(ProcessingContext& context, File& file, uint32_t position) {
  const uint32_t startedUs = micros();
  if (!beforeSd(context)) return false;
  const bool ok = file.seek(position);
  afterSd(context);
  const uint32_t elapsedUs = micros() - startedUs;
  if (context.ioPhase == ProcessingContext::IoPhase::kDecoder) {
    ++context.result->decoderSeekCalls;
    context.result->decoderSeekUs += elapsedUs;
  } else if (context.ioPhase == ProcessingContext::IoPhase::kRaster) {
    ++context.result->rasterSeekCalls;
    context.result->rasterSeekUs += elapsedUs;
  }
  return ok;
}

size_t readFile(ProcessingContext& context, File& file, uint8_t* buffer,
                 size_t length) {
  const uint32_t startedUs = micros();
  if (!beforeSd(context)) {
    ++context.sdWaitFailures;
    return 0;
  }
  const uint32_t offset = file.position();
  const size_t amount = file.read(buffer, length);
  afterSd(context);
  const uint32_t elapsedUs = micros() - startedUs;
  if (context.ioPhase == ProcessingContext::IoPhase::kDecoder) {
    ++context.result->decoderReadCalls;
    context.result->decoderReadBytes += amount;
    context.result->decoderReadUs += elapsedUs;
    context.result->decoderLastReadOffset = offset;
    context.result->decoderLastReadExpected = length;
    context.result->decoderLastReadActual = amount;
    if (amount < length) {
      ++context.result->decoderShortReads;
      if (amount == 0) ++context.result->decoderEofReads;
    }
  } else if (context.ioPhase == ProcessingContext::IoPhase::kRaster) {
    ++context.result->rasterReadCalls;
    context.result->rasterReadUs += elapsedUs;
  }
  return amount;
}

size_t writeFile(ProcessingContext& context, File& file, const uint8_t* buffer,
                 size_t length) {
  if (checkCancelled(context)) return 0;
  if (!beforeSd(context)) {
    ++context.sdWaitFailures;
    return 0;
  }
  ++context.result->rasterWriteCalls;
  context.result->rasterWriteRequested += static_cast<uint32_t>(length);
  context.result->rasterWriteExpectedOffset = context.result->rasterWriteReturned;
  context.result->rasterFileValidBeforeWrite = static_cast<bool>(file);
  const size_t before = file.position();
  errno = 0;
  const uint32_t writeStartedUs = micros();
  const size_t amount = file.write(buffer, length);
  context.result->rasterStressWriteUs +=
      static_cast<uint32_t>(micros() - writeStartedUs);
  const int writeErrno = errno;  // Must be sampled before any further FS call.
  const size_t after = file.position();
  context.result->rasterWriteReturned += static_cast<uint32_t>(amount);
  context.result->rasterWritePositionBefore = static_cast<uint32_t>(before);
  context.result->rasterWritePositionAfter = static_cast<uint32_t>(after);
  context.result->rasterWriteErrno = static_cast<int16_t>(writeErrno);
  context.result->rasterWritePositionInvalid = before == SIZE_MAX || after == SIZE_MAX;
  context.result->rasterFileValidAfterWrite = static_cast<bool>(file);
  afterSd(context);
  if (amount != length) ++context.rasterWriteFailures;
  return checkCancelled(context) ? 0 : amount;
}

void closeFile(ProcessingContext& context, File& file) {
  checkCancelled(context);
  if (!beforeSd(context)) return;
  errno = 0;
  file.flush();
  context.result->rasterFlushErrno = static_cast<int16_t>(errno);
  file.close();
  afterSd(context);
  checkCancelled(context);
}

uint32_t checksumBytes(uint32_t checksum, const uint8_t* data, size_t length) {
  for (size_t i = 0; i < length; ++i) checksum = (checksum * 33U) ^ data[i];
  return checksum;
}

void* decoderOpen(const char* filename, int32_t* fileSize) {
  ProcessingContext& context = *activeContext;
  if (checkCancelled(context)) return nullptr;
  File* file = new (std::nothrow) File;
  if (!file) return nullptr;
  if (!beforeSd(context)) {
    delete file;
    return nullptr;
  }
  *file = SD.open(filename, FILE_READ);
  if (*file) {
    context.decoderFileSize = static_cast<uint32_t>(file->size());
    *fileSize = static_cast<int32_t>(context.decoderFileSize);
  }
  afterSd(context);
  if (!*file) {
    delete file;
    return nullptr;
  }
  context.decoderFileOpen = true;
  return file;
}

void decoderClose(void* handle) {
  ProcessingContext& context = *activeContext;
  File* file = static_cast<File*>(handle);
  checkCancelled(context);
  if (file) {
    closeFile(context, *file);
    delete file;
  }
  context.decoderFileOpen = false;
}

int32_t decoderRead(JPEGFILE* jpegFile, uint8_t* buffer, int32_t length) {
  ProcessingContext& context = *activeContext;
  if (checkCancelled(context)) return 0;
  File* file = static_cast<File*>(jpegFile->fHandle);
  context.ioPhase = ProcessingContext::IoPhase::kDecoder;
  const int32_t amount = file
      ? static_cast<int32_t>(readFile(context, *file, buffer, length)) : 0;
  context.ioPhase = ProcessingContext::IoPhase::kOther;
  return amount;
}

int32_t decoderSeek(JPEGFILE* jpegFile, int32_t position) {
  ProcessingContext& context = *activeContext;
  if (checkCancelled(context)) return 0;
  File* file = static_cast<File*>(jpegFile->fHandle);
  context.ioPhase = ProcessingContext::IoPhase::kDecoder;
  const int32_t ok = file && seekFile(context, *file, static_cast<uint32_t>(position));
  context.ioPhase = ProcessingContext::IoPhase::kOther;
  return ok;
}

int decoderDraw(JPEGDRAW* draw) {
  ProcessingContext& context = *static_cast<ProcessingContext*>(draw->pUser);
  const uint32_t callbackStartedUs = micros();
  ++context.result->decoderCallbacks;
  context.worker->noteDecoderCallback();
  const uint32_t now = callbackStartedUs;
  if (context.previousCallbackUs != 0) {
    context.result->maxCallbackIntervalUs = std::max(
        context.result->maxCallbackIntervalUs, now - context.previousCallbackUs);
  }
  context.previousCallbackUs = now;
  context.result->maxCallbackWidth = std::max<uint16_t>(
      context.result->maxCallbackWidth, draw->iWidth);
  context.result->maxCallbackHeight = std::max<uint16_t>(
      context.result->maxCallbackHeight, draw->iHeight);

  // A cheap cancellation check remains at each independently cancellable MCU.
  if (checkCancelled(context)) {
    context.result->decoderDrawFailureReason = kDrawFailureCancelled;
    context.result->decoderFailureCallback = context.result->decoderCallbacks;
    return 0;
  }
  const int width = draw->iWidthUsed;
  if ((!context.decodeOnly && (!context.raster || !context.decodeBand)) || draw->x < 0 || draw->y < 0 ||
      width <= 0 || draw->iHeight <= 0 ||
      draw->x + width > context.sourceWidth || draw->iHeight > kBandRows) {
    context.failed = true;
    context.result->decoderDrawFailed = true;
    context.result->decoderDrawFailureReason = kDrawFailureGeometry;
    context.result->decoderFailureCallback = context.result->decoderCallbacks;
    context.result->decoderFailureX = draw->x;
    context.result->decoderFailureY = draw->y;
    context.result->decoderFailureWidth = draw->iWidthUsed;
    context.result->decoderFailureHeight = draw->iHeight;
    return 0;
  }
  if (context.decodeOnly) {
    context.result->decoderCallbackUs += static_cast<uint32_t>(micros() - callbackStartedUs);
    return 1;
  }
  if (context.decodeBandY != static_cast<uint16_t>(draw->y)) {
    if (context.decodeBandY != UINT16_MAX) {
      const size_t bytes = static_cast<size_t>(context.sourceWidth) *
                           context.decodeBandHeight * sizeof(uint16_t);
      if (writeFile(context, context.raster,
                    reinterpret_cast<uint8_t*>(context.decodeBand), bytes) !=
          bytes) {
        context.failed = !context.cancelled;
        context.result->decoderDrawFailed = true;
        context.result->decoderDrawFailureReason = kDrawFailureRasterWrite;
        context.result->decoderFailureCallback = context.result->decoderCallbacks;
        context.result->decoderFailureX = draw->x;
        context.result->decoderFailureY = draw->y;
        context.result->decoderFailureWidth = draw->iWidthUsed;
        context.result->decoderFailureHeight = draw->iHeight;
        return 0;
      }
    }
    context.decodeBandY = static_cast<uint16_t>(draw->y);
    context.decodeBandHeight = draw->iHeight;
    std::memset(context.decodeBand, 0,
                static_cast<size_t>(context.sourceWidth) * kBandRows *
                    sizeof(uint16_t));
  }
  context.decodeBandHeight =
      std::max<uint16_t>(context.decodeBandHeight, draw->iHeight);
  if (checkCancelled(context)) return 0;
  for (int row = 0; row < draw->iHeight; ++row) {
    std::memcpy(context.decodeBand + row * context.sourceWidth + draw->x,
                draw->pPixels + row * draw->iWidth,
                static_cast<size_t>(width) * sizeof(uint16_t));
  }
  const int result = checkCancelled(context) ? 0 : 1;
  if (!result) {
    context.result->decoderDrawFailureReason = kDrawFailureCancelled;
    context.result->decoderFailureCallback = context.result->decoderCallbacks;
  }
  context.result->decoderCallbackUs +=
      static_cast<uint32_t>(micros() - callbackStartedUs);
  return result;
}

void* encoderOpen(const char* filename) {
  ProcessingContext& context = *activeContext;
  if (checkCancelled(context)) return nullptr;
  File* file = new (std::nothrow) File;
  if (!file) return nullptr;
  if (!beforeSd(context)) {
    delete file;
    return nullptr;
  }
  *file = SD.open(filename, FILE_WRITE);
  afterSd(context);
  if (!*file) {
    delete file;
    return nullptr;
  }
  std::strncpy(context.outputPath, filename, sizeof(context.outputPath) - 1);
  context.outputPath[sizeof(context.outputPath) - 1] = '\0';
  context.outputFileOpen = true;
  return file;
}

void encoderClose(JPEGE_FILE* encoderFile) {
  ProcessingContext& context = *activeContext;
  File* file = static_cast<File*>(encoderFile->fHandle);
  const bool cancelled = checkCancelled(context);
  if (file) {
    if (!cancelled && beforeSd(context)) {
      errno = 0;
      file->flush();
      context.result->encoderFlushErrno = static_cast<int16_t>(errno);
      errno = 0;
      const size_t position = file->position();
      context.result->encoderPositionErrno = static_cast<int16_t>(errno);
      const size_t size = file->size();
      afterSd(context);
      // JPEGENC's internal count is not trusted; these observations are made
      // while the File is valid and only for a non-cancelled close.
      context.result->encoderPositionInvalid = position == SIZE_MAX;
      context.result->encoderPositionAvailable = position != SIZE_MAX;
      context.result->encoderSizeAvailable = size != SIZE_MAX;
      if (context.result->encoderPositionAvailable) {
        context.result->encoderPositionBeforeClose = static_cast<uint32_t>(position);
      }
      if (context.result->encoderSizeAvailable) {
        context.result->encoderSizeBeforeClose = static_cast<uint32_t>(size);
      }
      context.outputFileBytes = context.result->encoderWriteReturned;
    }
    closeFile(context, *file);
    delete file;
    if (!cancelled && beforeSd(context)) {
      File verify = SD.open(context.outputPath, FILE_READ);
      if (verify) {
        context.result->encoderReopenedSize = static_cast<uint32_t>(verify.size());
        context.result->encoderReopenedSizeAvailable = true;
        verify.close();
      }
      afterSd(context);
    }
  }
  context.outputFileOpen = false;
}

int32_t encoderWrite(JPEGE_FILE* encoderFile, uint8_t* data, int32_t length) {
  ProcessingContext& context = *activeContext;
  if (checkCancelled(context)) return 0;
  // JPEGENC can continue invoking this callback after it has ignored a prior
  // zero return. Never send another byte to a File object after its first
  // short write/EIO; teardown closes it and deletes the failed temporary.
  if (context.outputWriteFailure) return 0;
  File* file = static_cast<File*>(encoderFile->fHandle);
  context.result->encoderWriteRequested += length > 0 ? static_cast<uint32_t>(length) : 0;
  const size_t written = file ? writeFile(context, *file, data, length) : 0;
  context.result->encoderWriteReturned += static_cast<uint32_t>(written);
  if (written != 0) context.worker->noteEncoderWrite(written);
  if (written != static_cast<size_t>(length)) {
    context.outputWriteFailure = true;
    context.result->encoderWriteFailure = true;
    return 0;
  }
  return length;
}

int32_t encoderRead(JPEGE_FILE*, uint8_t*, int32_t) { return 0; }
int32_t encoderSeek(JPEGE_FILE*, int32_t) { return 0; }

uint16_t dim565(uint16_t color) {
  return static_cast<uint16_t>((((color >> 11) & 31) * 2 / 5) << 11 |
                               (((color >> 5) & 63) * 2 / 5) << 5 |
                               ((color & 31) * 2 / 5));
}

bool readRasterRow(ProcessingContext& context, uint16_t y, uint16_t* pixels) {
  if (checkCancelled(context)) return false;
  const uint32_t offset = static_cast<uint32_t>(y) * context.sourceWidth * 2U;
  const size_t bytes = static_cast<size_t>(context.sourceWidth) * 2U;
  context.ioPhase = ProcessingContext::IoPhase::kRaster;
  const bool ok = seekFile(context, context.raster, offset) &&
         readFile(context, context.raster, reinterpret_cast<uint8_t*>(pixels),
                  bytes) == bytes;
  context.ioPhase = ProcessingContext::IoPhase::kOther;
  return ok &&
         !checkCancelled(context);
}

}  // namespace

PhotoProcessingWorker::PhotoProcessingWorker() = default;

const char* PhotoProcessingWorker::errorStageName(uint8_t stage) {
  switch (stage) {
    case kErrorNone: return "none";
    case kErrorAllocate: return "allocate";
    case kErrorSdSession: return "sd_session";
    case kErrorRasterOpen: return "raster_open";
    case kErrorDecoderOpen: return "decoder_open";
    case kErrorRasterReserve: return "raster_reserve";
    case kErrorDecode: return "decode";
    case kErrorRasterRead: return "raster_read";
    case kErrorEncoderOpen: return "encoder_open";
    case kErrorEncoderBegin: return "encoder_begin";
    case kErrorEncodeMcu: return "encode_mcu";
    case kErrorEncoderClose: return "encoder_close";
  }
  return "unknown";
}

bool PhotoProcessingWorker::running() const {
  portENTER_CRITICAL(&lock_);
  const bool value = task_ != nullptr;
  portEXIT_CRITICAL(&lock_);
  return value;
}

bool PhotoProcessingWorker::begin() { return begin(StartOptions{}); }

bool PhotoProcessingWorker::begin(const StartOptions& options) {
  portENTER_CRITICAL(&lock_);
  const bool alreadyStarted = task_ != nullptr;
  portEXIT_CRITICAL(&lock_);
  if (alreadyStarted || options.stackBytes < 4096) return alreadyStarted;

  // Queues may already exist: the task tears itself down after each job but
  // the queues outlive it so a result written just before the teardown is
  // never lost. Create them only on the first start.
  if (jobQueue_ == nullptr) {
    QueueHandle_t jobs = xQueueCreate(1, sizeof(Job));
    QueueHandle_t results = xQueueCreate(1, sizeof(Result));
    if (!jobs || !results) {
      if (jobs) vQueueDelete(jobs);
      if (results) vQueueDelete(results);
      return false;
    }
    jobQueue_ = jobs;
    resultQueue_ = results;
  } else if (resultQueue_ == nullptr) {
    return false;
  }
  TaskHandle_t created = nullptr;
  BaseType_t ok;
  if (options.core >= 0) {
    ok = xTaskCreatePinnedToCore(taskEntry, "photo-process", options.stackBytes, this,
                                 options.priority, &created, options.core);
  } else {
    ok = xTaskCreate(taskEntry, "photo-process", options.stackBytes, this,
                      options.priority, &created);
  }
  if (ok != pdPASS) {
    return false;
  }
  portENTER_CRITICAL(&lock_);
  task_ = created;
  priority_ = options.priority;
  portEXIT_CRITICAL(&lock_);
  return true;
}

bool PhotoProcessingWorker::submit(const char* inputPath, const char* outputPath,
                                    const char* rasterPath, uint32_t& token,
                                    DevelopmentStage stage) {
  if (!task_ || !inputPath || !outputPath || !rasterPath || !*inputPath ||
      !*outputPath || !*rasterPath ||
      std::strlen(inputPath) >= kPathCapacity ||
      std::strlen(outputPath) >= kPathCapacity ||
      std::strlen(rasterPath) >= kPathCapacity) {
    return false;
  }

  Job job{};
  std::strcpy(job.inputPath, inputPath);
  std::strcpy(job.outputPath, outputPath);
  std::strcpy(job.rasterPath, rasterPath);
  job.stage = stage;
  return enqueue(job, token);
}

bool PhotoProcessingWorker::submitFetch(Fetch fetch, void* context, uint32_t& token) {
  if (!fetch || !running()) return false;
  Job job{};
  job.fetch = fetch;
  job.context = context;
  return enqueue(job, token);
}

bool PhotoProcessingWorker::enqueue(Job& job, uint32_t& token) {
  portENTER_CRITICAL(&lock_);
  if (state_ != State::kIdle) {
    portEXIT_CRITICAL(&lock_);
    return false;
  }
  ++nextToken_;
  if (nextToken_ == 0) ++nextToken_;
  job.token = nextToken_;
  job.submittedMs = millis();
  activeToken_ = job.token;
  cancelRequested_ = false;
  cancelRequestedMs_ = 0;
  progress_ = Progress{};
  progress_.token = job.token;
  state_ = State::kQueued;
  portEXIT_CRITICAL(&lock_);
  if (xQueueSend(jobQueue_, &job, 0) != pdTRUE) {
    portENTER_CRITICAL(&lock_);
    state_ = State::kIdle;
    activeToken_ = 0;
    portEXIT_CRITICAL(&lock_);
    return false;
  }
  token = job.token;
  return true;
}

bool PhotoProcessingWorker::cancel(uint32_t token) {
  portENTER_CRITICAL(&lock_);
  const bool cancellable = token != 0 && token == activeToken_ &&
      (state_ == State::kQueued || state_ == State::kDecoding ||
       state_ == State::kComposing || state_ == State::kEncoding ||
       state_ == State::kCancelRequested);
  if (cancellable && !cancelRequested_) {
    cancelRequested_ = true;
    cancelRequestedMs_ = millis();
    state_ = State::kCancelRequested;
  }
  portEXIT_CRITICAL(&lock_);
  return cancellable;
}

bool PhotoProcessingWorker::takeResult(Result& result, TickType_t waitTicks) {
  if (!resultQueue_ || xQueueReceive(resultQueue_, &result, waitTicks) != pdTRUE) {
    return false;
  }
  portENTER_CRITICAL(&lock_);
  if (activeToken_ == result.token &&
      (state_ == State::kCancelled || state_ == State::kComplete ||
       state_ == State::kError)) {
    activeToken_ = 0;
    state_ = State::kIdle;
  }
  portEXIT_CRITICAL(&lock_);
  return true;
}

PhotoProcessingWorker::State PhotoProcessingWorker::state() const {
  portENTER_CRITICAL(&lock_);
  const State value = state_;
  portEXIT_CRITICAL(&lock_);
  return value;
}

uint32_t PhotoProcessingWorker::activeToken() const {
  portENTER_CRITICAL(&lock_);
  const uint32_t value = activeToken_;
  portEXIT_CRITICAL(&lock_);
  return value;
}

bool PhotoProcessingWorker::cancelRequested() const {
  portENTER_CRITICAL(&lock_);
  const bool value = cancelRequested_;
  portEXIT_CRITICAL(&lock_);
  return value;
}

PhotoProcessingWorker::Progress PhotoProcessingWorker::progress() const {
  portENTER_CRITICAL(&lock_);
  const Progress value = progress_;
  portEXIT_CRITICAL(&lock_);
  return value;
}

void PhotoProcessingWorker::noteDecoderCallback() {
  portENTER_CRITICAL(&lock_);
  ++progress_.decoderCallbacks;
  portEXIT_CRITICAL(&lock_);
}

void PhotoProcessingWorker::noteComposeRow() {
  portENTER_CRITICAL(&lock_);
  ++progress_.composeRows;
  portEXIT_CRITICAL(&lock_);
}

void PhotoProcessingWorker::noteEncoderWrite(size_t bytes) {
  portENTER_CRITICAL(&lock_);
  ++progress_.encoderWrites;
  progress_.encoderWrittenBytes += static_cast<uint32_t>(bytes);
  portEXIT_CRITICAL(&lock_);
}

BaseType_t PhotoProcessingWorker::actualCore() const {
  portENTER_CRITICAL(&lock_);
  const BaseType_t value = actualCore_;
  portEXIT_CRITICAL(&lock_);
  return value;
}

void PhotoProcessingWorker::setSdHooks(const SdHooks& hooks) {
  portENTER_CRITICAL(&lock_);
  sdHooks_ = hooks;
  portEXIT_CRITICAL(&lock_);
}

void PhotoProcessingWorker::setDevelopmentPhaseDelay(State phase,
                                                     uint32_t delayMs) {
  portENTER_CRITICAL(&lock_);
  if (phase == State::kDecoding) decodeDelayMs_ = delayMs;
  if (phase == State::kComposing) composeDelayMs_ = delayMs;
  if (phase == State::kEncoding) encodeDelayMs_ = delayMs;
  portEXIT_CRITICAL(&lock_);
}

void PhotoProcessingWorker::taskEntry(void* argument) {
  static_cast<PhotoProcessingWorker*>(argument)->taskLoop();
}

void PhotoProcessingWorker::taskLoop() {
  portENTER_CRITICAL(&lock_);
  actualCore_ = xPortGetCoreID();
  portEXIT_CRITICAL(&lock_);
  for (;;) {
    Job job;
    if (xQueueReceive(jobQueue_, &job, portMAX_DELAY) != pdTRUE) continue;
    Result result{};
    if (job.fetch) {
      result.token = job.token;
      const bool ok = !cancelRequested() && job.fetch(job.context);
      result.state = cancelRequested() ? State::kCancelled :
                     ok ? State::kComplete : State::kError;
      result.stackHighWaterBytes = uxTaskGetStackHighWaterMark(nullptr);
    } else {
      result = process(job);
    }
    setState(result.state);
    xQueueOverwrite(resultQueue_, &result);
    // Per-job lifecycle: the task is torn down as soon as its result is
    // published. Its 12 KiB stack is what pushes the largest contiguous heap
    // block below the ~40 KiB an mbedTLS handshake needs, so releasing it here
    // is what lets a multi-record sync reach the next download. The queues
    // outlive the task (a pending result is never lost) and a fresh task is
    // created on demand by the next submit()/begin().
    portENTER_CRITICAL(&lock_);
    task_ = nullptr;
    actualCore_ = -1;
    portEXIT_CRITICAL(&lock_);
    vTaskDelete(nullptr);
  }
}

void PhotoProcessingWorker::setState(State next) {
  portENTER_CRITICAL(&lock_);
  if (!cancelRequested_ || next == State::kCancelled || next == State::kError ||
      next == State::kComplete) {
    state_ = next;
  }
  portEXIT_CRITICAL(&lock_);
}

bool PhotoProcessingWorker::developmentDelay(State phase) {
  uint32_t delayMs = 0;
  portENTER_CRITICAL(&lock_);
  if (phase == State::kDecoding) delayMs = decodeDelayMs_;
  if (phase == State::kComposing) delayMs = composeDelayMs_;
  if (phase == State::kEncoding) delayMs = encodeDelayMs_;
  portEXIT_CRITICAL(&lock_);
  const uint32_t started = millis();
  while (millis() - started < delayMs) {
    if (cancelRequested()) return false;
    vTaskDelay(pdMS_TO_TICKS(1));
  }
  return !cancelRequested();
}

PhotoProcessingWorker::Result PhotoProcessingWorker::process(const Job& job) {
  Result result;
  result.token = job.token;
  result.heapBefore = heap_caps_get_free_size(MALLOC_CAP_8BIT);
  result.heapMinimum = result.heapBefore;
  result.largestBlockBefore =
      heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  result.largestBlockMinimum = result.largestBlockBefore;
  ProcessingContext context;
  context.worker = this;
  context.decodeOnly = job.stage == DevelopmentStage::kDecodeOnly;
  context.result = &result;
  portENTER_CRITICAL(&lock_);
  context.hooks = sdHooks_;
  portEXIT_CRITICAL(&lock_);
  activeContext = &context;

  uint16_t* background = nullptr;
  uint16_t* outputBand = nullptr;
  uint16_t* rowPixels = nullptr;
  uint16_t* rowRing = nullptr;
  JPEGDEC* decoder = nullptr;
  JPEGENC* encoder = nullptr;
  JPEGENCODE encoderState;
  bool success = false;
  uint16_t originalWidth = 0;
  uint16_t originalHeight = 0;
  uint8_t scale = 1;
  int decodeOptions = 0;
  int claimedBytes = 0;
  uint64_t composeUs = 0;
  uint64_t encodeUs = 0;
  uint32_t decodeStartedMs = 0;
  uint32_t closeStartedUs = 0;
  uint32_t rasterBytes = 0;
  encodertelemetry::Snapshot encoderSnapshot;
  photo::FitGeometry fit;
  int32_t rowStamps[photo::kMaxTaps] = {-1, -1, -1, -1};

  if (std::strncmp(job.rasterPath, kDevelopmentBusyPrefix,
                   kDevelopmentBusyPrefixLength) == 0) {
    const char* phaseName = job.rasterPath + kDevelopmentBusyPrefixLength;
    State phase = State::kDecoding;
    if (std::strcmp(phaseName, "compose") == 0) phase = State::kComposing;
    else if (std::strcmp(phaseName, "encode") == 0) phase = State::kEncoding;
    uint32_t heldMs = decodeDelayMs_;
    if (phase == State::kComposing) heldMs = composeDelayMs_;
    if (phase == State::kEncoding) heldMs = encodeDelayMs_;
    if (heldMs == 0) heldMs = kDevelopmentBusyFallbackMs;
    setState(phase);
    bool cancelled = false;
    if (!beginSdSession(context)) {
      result.errorStage = kErrorSdSession;
    } else {
      const uint32_t startedAt = millis();
      while (millis() - startedAt < heldMs) {
        if (checkCancelled(context)) { cancelled = true; break; }
        vTaskDelay(pdMS_TO_TICKS(1));
      }
      endSdSession(context);
      if (!cancelled) cancelled = checkCancelled(context);
    }
    const uint32_t finishedMs = millis();
    uint32_t cancelMs = 0;
    portENTER_CRITICAL(&lock_);
    cancelMs = cancelRequestedMs_;
    portEXIT_CRITICAL(&lock_);
    result.state = cancelled ? State::kCancelled : State::kComplete;
    result.durationMs = finishedMs - job.submittedMs;
    if (cancelled && cancelMs != 0) {
      result.cancelLatencyMs = finishedMs - cancelMs;
      const uint32_t releasedMs = context.lastSdReleaseMs != 0
                                      ? context.lastSdReleaseMs
                                      : finishedMs;
      result.sdReleaseLatencyMs = releasedMs - cancelMs;
    }
    result.heapAfter = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    result.largestBlockAfter =
        heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    result.heapMinimum = std::min(result.heapMinimum, result.heapAfter);
    result.largestBlockMinimum =
        std::min(result.largestBlockMinimum, result.largestBlockAfter);
    result.stackHighWaterBytes = uxTaskGetStackHighWaterMark(nullptr);
    activeContext = nullptr;
    return result;
  }

  if (job.stage == DevelopmentStage::kRasterWriteStress) {
    std::unique_ptr<uint8_t[]> rasterStressBuffer(new (std::nothrow) uint8_t[kRasterStressWriteBytes]);
    if (!rasterStressBuffer) { result.errorStage = kErrorAllocate; goto cleanup; }
    for (size_t i = 0; i < kRasterStressWriteBytes; ++i) {
      rasterStressBuffer[i] = static_cast<uint8_t>((i * 17U + 29U) & 0xffU);
    }
    result.rasterExpectedBytes = kRasterStressWriteBytes * kRasterStressWrites;
    setState(State::kDecoding);
    if (!beginSdSession(context)) {
      result.errorStage = kErrorSdSession;
      goto cleanup;
    }
    removeFile(context, job.rasterPath);
    context.raster = SD.open(job.rasterPath, FILE_WRITE);
    if (!context.raster) {
      result.errorStage = kErrorRasterOpen;
      goto cleanup;
    }
    const uint32_t stressStartedMs = millis();
    uint32_t lastYieldObservedMs = stressStartedMs;
    const uint32_t yieldsBefore = result.yieldCalls;
    for (uint16_t write = 0; write < kRasterStressWrites; ++write) {
      const uint32_t beforeCheckMs = millis();
      if (checkCancelled(context)) goto cleanup;
      if (result.yieldCalls != yieldsBefore + result.rasterStressYieldCalls) {
        result.rasterStressMaxYieldGapMs = std::max(
        result.rasterStressMaxYieldGapMs,
        static_cast<uint32_t>(beforeCheckMs - lastYieldObservedMs));
        lastYieldObservedMs = millis();
        ++result.rasterStressYieldCalls;
      }
      result.rasterStressLastWrite = static_cast<uint16_t>(write + 1);
      if (writeFile(context, context.raster, rasterStressBuffer.get(),
                    kRasterStressWriteBytes) != kRasterStressWriteBytes) {
        result.errorStage = kErrorDecode;
        goto cleanup;
      }
      ++result.rasterStressSuccessfulWrites;
      result.rasterContentChecksum = checksumBytes(result.rasterContentChecksum,
                                                    rasterStressBuffer.get(),
                                                    kRasterStressWriteBytes);
    }
    closeFile(context, context.raster);
    if (!beginSdSession(context)) {
      result.errorStage = kErrorSdSession;
      goto cleanup;
    }
    File verify = SD.open(job.rasterPath, FILE_READ);
    if (!verify) {
      result.errorStage = kErrorRasterRead;
      goto cleanup;
    }
    result.rasterReopenedBytes = static_cast<uint32_t>(verify.size());
    while (true) {
      if (checkCancelled(context)) {
        verify.close();
        goto cleanup;
      }
      const size_t read = verify.read(rasterStressBuffer.get(), kRasterStressWriteBytes);
      if (read == 0) break;
      result.rasterReopenedChecksum = checksumBytes(result.rasterReopenedChecksum,
                                                     rasterStressBuffer.get(), read);
    }
    result.rasterStressElapsedMs = millis() - stressStartedMs;
    result.rasterStressMaxYieldGapMs = std::max(
        result.rasterStressMaxYieldGapMs,
        static_cast<uint32_t>(millis() - lastYieldObservedMs));
    verify.close();
    if (result.rasterReopenedBytes != result.rasterExpectedBytes ||
        result.rasterReopenedChecksum != result.rasterContentChecksum) {
      result.errorStage = kErrorRasterRead;
      goto cleanup;
    }
    success = true;
    goto cleanup;
  }

  if (checkCancelled(context)) goto cleanup;
  logMemory("worker_started");
  decoder = new (std::nothrow) JPEGDEC;
  if (!decoder) {
    result.errorStage = kErrorAllocate;
    goto cleanup;
  }
  logMemory("jpegdec_allocated");

  setState(State::kDecoding);
  decodeStartedMs = millis();
  if (!developmentDelay(State::kDecoding) || checkCancelled(context)) goto cleanup;
  if (!beginSdSession(context)) {
    result.errorStage = kErrorSdSession;
    goto cleanup;
  }
  if (!context.decodeOnly) {
    removeFile(context, job.rasterPath);
    context.raster = SD.open(job.rasterPath, FILE_WRITE);
    if (!context.raster) {
      result.errorStage = kErrorRasterOpen;
      goto cleanup;
    }
  }
  if (!decoder->open(job.inputPath, decoderOpen, decoderClose, decoderRead,
                     decoderSeek, decoderDraw)) {
    result.errorStage = kErrorDecoderOpen;
    result.decoderError = decoder->getLastError();
    if (context.decoderFileOpen) decoder->close();
    goto cleanup;
  }
  result.decoderFileSize = context.decoderFileSize;
  logMemory("jpegdec_open");
  originalWidth = decoder->getWidth();
  originalHeight = decoder->getHeight();
  if (originalWidth == 0 || originalHeight == 0) goto cleanup;
  // Keep the one-MCU stripe below 12 KiB so JPEGDEC and the stripe fit
  // together in fragmented internal RAM. Composition buffers are allocated
  // only after JPEGDEC has been destroyed.
  scale = photo::selectDecodeScale(originalWidth, originalHeight,
                                   kOutputWidth, kOutputHeight);
  context.sourceWidth = (originalWidth + scale - 1) / scale;
  context.sourceHeight = (originalHeight + scale - 1) / scale;
  result.decodedWidth = context.sourceWidth;
  result.decodedHeight = context.sourceHeight;
  result.decodeScale = scale;
  rasterBytes = static_cast<uint32_t>(context.sourceWidth) *
                context.sourceHeight * sizeof(uint16_t);
  result.rasterExpectedBytes = rasterBytes;
  if (rasterBytes == 0 || rasterBytes > kMaximumRasterBytes) goto cleanup;
  if (!context.decodeOnly) {
    context.decodeBand = new (std::nothrow) uint16_t[
        static_cast<size_t>(context.sourceWidth) * kBandRows];
    if (!context.decodeBand) {
      result.errorStage = kErrorAllocate;
      goto cleanup;
    }
  }
  decoder->setUserPointer(&context);
  decoder->setPixelType(RGB565_LITTLE_ENDIAN);
  decoder->setMaxOutputSize(1);
  decodeOptions = scale == 1 ? 0 : scale;
  if (!decoder->decode(0, 0, decodeOptions) || context.failed ||
      checkCancelled(context)) {
    if (!context.cancelled) {
      result.errorStage = kErrorDecode;
      result.decoderError = decoder->getLastError();
      Serial.printf(
          "[PHOTO_WORKER] decode failed failed=%d err=%d src=%ux%u scale=%u "
          "bandY=%u rasterWriteFail=%lu sdWaitFail=%lu heap=%lu largest=%lu\n",
          context.failed ? 1 : 0, static_cast<int>(result.decoderError),
          originalWidth, originalHeight, scale, context.decodeBandY,
          static_cast<unsigned long>(context.rasterWriteFailures),
          static_cast<unsigned long>(context.sdWaitFailures),
          static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
          static_cast<unsigned long>(
              heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
    }
    goto cleanup;
  }
  if (!context.decodeOnly && context.decodeBandY != UINT16_MAX) {
    const size_t bytes = static_cast<size_t>(context.sourceWidth) *
                         context.decodeBandHeight * sizeof(uint16_t);
    if (writeFile(context, context.raster,
                  reinterpret_cast<uint8_t*>(context.decodeBand), bytes) !=
        bytes) {
      result.errorStage = kErrorDecode;
      goto cleanup;
    }
  }
  decoder->close();
  delete decoder;
  decoder = nullptr;
  logMemory("jpegdec_closed");
  delete[] context.decodeBand;
  context.decodeBand = nullptr;
  if (!context.decodeOnly) {
    closeFile(context, context.raster);
    if (beforeSd(context)) {
      File verify = SD.open(job.rasterPath, FILE_READ);
      if (verify) {
        result.rasterReopenedBytes = static_cast<uint32_t>(verify.size());
        verify.close();
      }
      afterSd(context);
    }
  }
  endSdSession(context);
  result.decodeMs = millis() - decodeStartedMs;
  if (job.stage == DevelopmentStage::kDecodeOnly ||
      job.stage == DevelopmentStage::kDecodeRaster) {
    success = true;
    goto cleanup;
  }
  if (checkCancelled(context)) goto cleanup;

  setState(State::kComposing);
  if (!developmentDelay(State::kComposing) || checkCancelled(context)) goto cleanup;
  background = new (std::nothrow) uint16_t[kBackgroundWidth * kBackgroundHeight];
  outputBand = new (std::nothrow) uint16_t[kOutputWidth * kBandRows];
  rowRing = new (std::nothrow) uint16_t[
      static_cast<size_t>(photo::kMaxTaps) * context.sourceWidth];
  if (!background || !outputBand || !rowRing) {
    result.errorStage = kErrorAllocate;
    goto cleanup;
  }
  logMemory("compose_buffers_allocated");
  if (!beginSdSession(context)) {
    result.errorStage = kErrorSdSession;
    goto cleanup;
  }
  context.raster = SD.open(job.rasterPath, FILE_READ);
  rowPixels = new (std::nothrow) uint16_t[context.sourceWidth];
  if (!context.raster || !rowPixels) {
    result.errorStage = kErrorRasterRead;
    goto cleanup;
  }
  for (uint16_t y = 0; y < kBackgroundHeight; ++y) {
    const uint32_t composeStartedUs = micros();
    if (checkCancelled(context)) goto cleanup;
    const uint16_t sourceY = std::min<uint16_t>(
        y * context.sourceHeight / kBackgroundHeight, context.sourceHeight - 1);
    if (!readRasterRow(context, sourceY, rowPixels)) {
      result.errorStage = kErrorRasterRead;
      goto cleanup;
    }
    for (uint16_t x = 0; x < kBackgroundWidth; ++x) {
      const uint16_t sourceX = std::min<uint16_t>(
          x * context.sourceWidth / kBackgroundWidth, context.sourceWidth - 1);
      background[y * kBackgroundWidth + x] = dim565(rowPixels[sourceX]);
    }
    if (checkCancelled(context)) goto cleanup;
    composeUs += static_cast<uint32_t>(micros() - composeStartedUs);
  }

  // Composition stays explicitly observable while pixels are resampled. The
  // encoder state begins only for the MCU submission below; this distinction is
  // important to both production cancellation reporting and the diagnostic.
  if (!developmentDelay(State::kEncoding) || checkCancelled(context)) goto cleanup;
  // Keep the raster and output FAT handles under one cancellable ownership
  // session. This build has CONFIG_FATFS_FS_LOCK=0; another task must not use
  // a separate FAT handle until both are closed.
  removeFile(context, job.outputPath);
  encoder = new (std::nothrow) JPEGENC;
  if (!encoder || encoder->open(job.outputPath, encoderOpen, encoderClose,
                                encoderRead, encoderWrite, encoderSeek) !=
                      JPEGE_SUCCESS) {
    result.errorStage = kErrorEncoderOpen;
    if (encoder) result.encoderError = encoder->getLastError();
    goto cleanup;
  }
  if (encoder->encodeBegin(&encoderState, kOutputWidth, kOutputHeight,
                           JPEGE_PIXEL_RGB565, JPEGE_SUBSAMPLE_444,
                           JPEGE_Q_BEST) != JPEGE_SUCCESS) {
    result.errorStage = kErrorEncoderBegin;
    result.encoderError = encoder->getLastError();
    goto cleanup;
  }
  logMemory("encoder_active");
  fit = photo::computeFit(context.sourceWidth, context.sourceHeight,
                           kOutputWidth, kOutputHeight);
  for (uint16_t bandY = 0; bandY < kOutputHeight; bandY += kBandRows) {
    setState(State::kComposing);
    for (uint16_t bandRow = 0; bandRow < kBandRows; ++bandRow) {
      const uint32_t composeStartedUs = micros();
      if (checkCancelled(context)) goto cleanup;
      const uint16_t y = bandY + bandRow;
      const bool foregroundRow =
          !fit.portrait ||
          (y >= fit.offsetY && y < fit.offsetY + fit.foregroundHeight);
      photo::Tap verticalTaps[photo::kMaxTaps];
      int verticalCount = 0;
      if (foregroundRow) {
        const uint32_t outputY = fit.portrait ? y - fit.offsetY : y;
        verticalCount = photo::buildAxisTaps(
            context.sourceHeight, fit.sourceStartY, fit.sourceExtentY,
            fit.portrait ? fit.foregroundHeight : kOutputHeight, outputY,
            verticalTaps);
        for (int tap = 0; tap < verticalCount; ++tap) {
          const uint16_t sourceY = verticalTaps[tap].index;
          const uint8_t slot = sourceY % photo::kMaxTaps;
          if (rowStamps[slot] != sourceY) {
            if (!readRasterRow(context, sourceY,
                               rowRing + static_cast<size_t>(slot) * context.sourceWidth)) {
              result.errorStage = kErrorRasterRead;
              goto cleanup;
            }
            rowStamps[slot] = sourceY;
          }
        }
      }
      photo::Tap backgroundYTaps[photo::kMaxTaps];
      const int backgroundYCount = photo::buildAxisTaps(
          kBackgroundHeight, 0, kBackgroundHeight, kOutputHeight, y,
          backgroundYTaps);
      uint16_t backgroundRow[kBackgroundWidth];
      for (uint16_t gx = 0; gx < kBackgroundWidth; ++gx) {
        photo::Blend565 blend;
        for (int tap = 0; tap < backgroundYCount; ++tap) {
          blend.add(background[backgroundYTaps[tap].index * kBackgroundWidth + gx],
                    backgroundYTaps[tap].weight);
        }
        backgroundRow[gx] = blend.value();
      }
      for (uint16_t x = 0; x < kOutputWidth; ++x) {
        photo::Tap backgroundXTaps[photo::kMaxTaps];
        const int backgroundXCount = photo::buildAxisTaps(
            kBackgroundWidth, 0, kBackgroundWidth, kOutputWidth, x,
            backgroundXTaps);
        uint16_t pixel = photo::blend565(backgroundRow, backgroundXTaps,
                                          backgroundXCount);
        const bool foregroundColumn =
            !fit.portrait ||
            (x >= fit.offsetX && x < fit.offsetX + fit.foregroundWidth);
        if (foregroundRow && foregroundColumn) {
          const uint32_t outputX = fit.portrait ? x - fit.offsetX : x;
          photo::Tap horizontalTaps[photo::kMaxTaps];
          const int horizontalCount = photo::buildAxisTaps(
              context.sourceWidth, fit.sourceStartX, fit.sourceExtentX,
              fit.portrait ? fit.foregroundWidth : kOutputWidth, outputX,
              horizontalTaps);
          photo::Blend565 blend;
          for (int tap = 0; tap < verticalCount; ++tap) {
            const uint8_t slot = verticalTaps[tap].index % photo::kMaxTaps;
            const uint16_t horizontal = photo::blend565(
                rowRing + static_cast<size_t>(slot) * context.sourceWidth,
                horizontalTaps, horizontalCount);
            blend.add(horizontal, verticalTaps[tap].weight);
          }
          pixel = blend.value();
        }
        outputBand[bandRow * kOutputWidth + x] = pixel;
      }
      if (checkCancelled(context)) goto cleanup;
      composeUs += static_cast<uint32_t>(micros() - composeStartedUs);
      context.worker->noteComposeRow();
    }
    setState(State::kEncoding);
    const uint32_t encodeStartedUs = micros();
    for (uint16_t mcuY = 0; mcuY < kBandRows; mcuY += 8) {
      for (uint16_t x = 0; x < kOutputWidth; x += 8) {
        if (checkCancelled(context)) goto cleanup;
        if (encoder->addMCU(&encoderState,
                            reinterpret_cast<uint8_t*>(outputBand +
                                static_cast<size_t>(mcuY) * kOutputWidth + x),
                            kOutputWidth * sizeof(uint16_t)) != JPEGE_SUCCESS) {
          result.errorStage = kErrorEncodeMcu;
          result.encoderError = encoder->getLastError();
          goto cleanup;
        }
      }
    }
    encodeUs += static_cast<uint32_t>(micros() - encodeStartedUs);
    vTaskDelay(pdMS_TO_TICKS(1));
  }
  if (checkCancelled(context)) goto cleanup;
  // JPEGENC ignores pfnWrite failures: JPEGEncodeEnd() and JPEGAddMCU() call
  // the write callback without checking its result and keep incrementing
  // iDataSize, so close() reports a full size even when writes after the first
  // few buffered blocks never reached the card. Compare that claim against the
  // real write cursor - a mismatch means the output JPEG is truncated and must
  // be reported as a failure (and deleted below), never activated.
  closeStartedUs = micros();
  claimedBytes = encoder->close();
  encodeUs += static_cast<uint32_t>(micros() - closeStartedUs);
  result.claimedOutputBytes = claimedBytes > 0
      ? static_cast<uint32_t>(claimedBytes) : 0;
  result.actualOutputBytes = context.outputFileBytes;
  encoderSnapshot.writesRequested = result.encoderWriteRequested;
  encoderSnapshot.writesReturned = result.encoderWriteReturned;
  encoderSnapshot.position = result.encoderPositionBeforeClose;
  encoderSnapshot.size = result.encoderSizeBeforeClose;
  encoderSnapshot.reopenedSize = result.encoderReopenedSize;
  encoderSnapshot.positionAvailable = result.encoderPositionAvailable;
  encoderSnapshot.sizeAvailable = result.encoderSizeAvailable;
  encoderSnapshot.reopenedSizeAvailable = result.encoderReopenedSizeAvailable;
  encoderSnapshot.writeFailure = context.outputWriteFailure;
  encoderSnapshot.positionInvalid = result.encoderPositionInvalid;
  if (!encodertelemetry::completedOutputValid(
          encoderSnapshot, claimedBytes > 0 ? static_cast<uint32_t>(claimedBytes) : 0)) {
    if (!context.cancelled) {
      result.errorStage = kErrorEncoderClose;
      Serial.printf(
        "[PHOTO_WORKER] encoder output mismatch claimed=%d requested=%u "
        "written=%u reopened=%u pos=%u pos_invalid=%d write_failure=%d "
        "heap=%lu largest=%lu\n",
        claimedBytes, context.result->encoderWriteRequested,
        context.outputFileBytes, context.result->encoderReopenedSize,
        context.result->encoderPositionBeforeClose,
        context.result->encoderPositionInvalid ? 1 : 0,
        context.outputWriteFailure ? 1 : 0,
          static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
          static_cast<unsigned long>(
              heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
    }
    goto cleanup;
  }
  context.outputFileOpen = false;
  delete encoder;
  encoder = nullptr;
  closeFile(context, context.raster);
  removeFile(context, job.rasterPath);
  endSdSession(context);
  success = !checkCancelled(context);

cleanup:
  if (decoder) {
    if (context.decoderFileOpen) decoder->close();
    delete decoder;
  }
  if (encoder) {
    if (context.outputFileOpen) {
      encoder->close();
      context.outputFileOpen = false;
    }
    delete encoder;
  }
  if (context.raster) closeFile(context, context.raster);
  endSdSession(context);
  delete[] context.decodeBand;
  delete[] rowPixels;
  // kMaxTaps * decodedWidth RGB565 row cache. This is allocated only after a
  // successful decode; it must be released on success, error, and cancellation
  // alike. At a 400px high-detail raster it is exactly 3,200 bytes.
  delete[] rowRing;
  delete[] outputBand;
  delete[] background;
  logMemory("worker_teardown");
  context.cancelled = context.cancelled || cancelRequested();
  if (!success) {
    removeFile(context, job.outputPath);
    removeFile(context, job.rasterPath);
  }

  const uint32_t finishedMs = millis();
  uint32_t cancelMs = 0;
  portENTER_CRITICAL(&lock_);
  cancelMs = cancelRequestedMs_;
  portEXIT_CRITICAL(&lock_);
  result.state = success ? State::kComplete
                         : (context.cancelled ? State::kCancelled : State::kError);
  result.durationMs = finishedMs - job.submittedMs;
  result.rasterWriteFailures = context.rasterWriteFailures;
  result.sdWaitFailures = context.sdWaitFailures;
  result.composeMs = static_cast<uint32_t>((composeUs + 500U) / 1000U);
  result.encodeMs = static_cast<uint32_t>((encodeUs + 500U) / 1000U);
  if (context.cancelled && cancelMs != 0) {
    result.cancelLatencyMs = finishedMs - cancelMs;
    const uint32_t releasedMs = context.lastSdReleaseMs != 0
                                    ? context.lastSdReleaseMs
                                    : finishedMs;
    result.sdReleaseLatencyMs = releasedMs - cancelMs;
  }
  result.heapAfter = heap_caps_get_free_size(MALLOC_CAP_8BIT);
  result.largestBlockAfter =
      heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  result.heapMinimum = std::min(result.heapMinimum, result.heapAfter);
  result.largestBlockMinimum =
      std::min(result.largestBlockMinimum, result.largestBlockAfter);
  result.stackHighWaterBytes = uxTaskGetStackHighWaterMark(nullptr);
  activeContext = nullptr;
  return result;
}
