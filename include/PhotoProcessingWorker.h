#pragma once

#include <Arduino.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

class PhotoProcessingWorker {
 public:
  static constexpr size_t kPathCapacity = 128;

  enum class State : uint8_t {
    kIdle,
    kQueued,
    kDecoding,
    kComposing,
    kEncoding,
    kCancelRequested,
    kCancelled,
    kComplete,
    kError,
  };
  enum class DevelopmentStage : uint8_t {
    kComplete,
    kDecodeOnly,
    kDecodeRaster,
    kRasterWriteStress,
  };

  struct StartOptions {
    BaseType_t core = 0;
    UBaseType_t priority = tskIDLE_PRIORITY;
    uint32_t stackBytes = 12288;
  };

  struct SdHooks {
    bool (*beforeAccess)(void* context) = nullptr;
    void (*afterAccess)(void* context) = nullptr;
    void* context = nullptr;
  };

  struct Result {
    uint32_t token = 0;
    State state = State::kIdle;
    uint32_t durationMs = 0;
    uint32_t decodeMs = 0;
    uint32_t composeMs = 0;
    uint32_t encodeMs = 0;
    uint32_t claimedOutputBytes = 0;
    uint32_t actualOutputBytes = 0;
    uint32_t encoderWriteRequested = 0;
    uint32_t encoderWriteReturned = 0;
    uint32_t encoderPositionBeforeClose = 0;
    uint32_t encoderSizeBeforeClose = 0;
    uint32_t encoderReopenedSize = 0;
    // These are meaningful only after a non-cancelled encoder close.
    bool encoderPositionAvailable = false;
    bool encoderSizeAvailable = false;
    bool encoderReopenedSizeAvailable = false;
    int16_t encoderPositionErrno = 0;
    int16_t encoderFlushErrno = 0;
    bool encoderWriteFailure = false;
    bool encoderPositionInvalid = false;
    bool encoderClosedOutputValid = false;
    uint16_t decodedWidth = 0;
    uint16_t decodedHeight = 0;
    uint8_t decodeScale = 1;
    uint32_t decoderCallbacks = 0;
    uint64_t decoderCallbackUs = 0;
    uint32_t decoderReadCalls = 0;
    uint32_t decoderReadBytes = 0;
    uint64_t decoderReadUs = 0;
    uint32_t decoderSeekCalls = 0;
    uint64_t decoderSeekUs = 0;
    uint32_t decoderShortReads = 0;
    uint32_t decoderEofReads = 0;
    uint32_t decoderLastReadOffset = 0;
    uint32_t decoderLastReadExpected = 0;
    uint32_t decoderLastReadActual = 0;
    uint32_t decoderFileSize = 0;
    bool decoderDrawFailed = false;
    uint8_t decoderDrawFailureReason = 0;
    uint32_t decoderFailureCallback = 0;
    uint16_t decoderFailureX = 0;
    uint16_t decoderFailureY = 0;
    uint16_t decoderFailureWidth = 0;
    uint16_t decoderFailureHeight = 0;
    uint32_t rasterWriteFailures = 0;
    uint32_t sdWaitFailures = 0;
    uint32_t rasterWriteCalls = 0;
    uint32_t rasterWriteRequested = 0;
    uint32_t rasterWriteReturned = 0;
    uint32_t rasterWriteExpectedOffset = 0;
    uint32_t rasterWritePositionBefore = 0;
    uint32_t rasterWritePositionAfter = 0;
    int16_t rasterWriteErrno = 0;
    bool rasterWritePositionInvalid = false;
    bool rasterFileValidBeforeWrite = false;
    bool rasterFileValidAfterWrite = false;
    uint32_t rasterExpectedBytes = 0;
    uint32_t rasterReopenedBytes = 0;
    int16_t rasterFlushErrno = 0;
    uint32_t rasterContentChecksum = 0;
    uint32_t rasterReopenedChecksum = 0;
    uint16_t rasterStressLastWrite = 0;
    uint16_t rasterStressSuccessfulWrites = 0;
    uint32_t rasterStressElapsedMs = 0;
    uint32_t rasterStressWriteUs = 0;
    uint32_t rasterStressYieldCalls = 0;
    uint32_t rasterStressMaxYieldGapMs = 0;
    uint32_t rasterReadCalls = 0;
    uint64_t rasterReadUs = 0;
    uint32_t rasterSeekCalls = 0;
    uint64_t rasterSeekUs = 0;
    uint32_t sdWaitCalls = 0;
    uint64_t sdWaitUs = 0;
    uint32_t cancelChecks = 0;
    uint32_t yieldCalls = 0;
    uint64_t yieldUs = 0;
    uint64_t heapSampleUs = 0;
    uint32_t cancelLatencyMs = 0;
    uint32_t sdReleaseLatencyMs = 0;
    uint32_t maxCallbackIntervalUs = 0;
    uint16_t maxCallbackWidth = 0;
    uint16_t maxCallbackHeight = 0;
    uint32_t heapBefore = 0;
    uint32_t heapMinimum = 0;
    uint32_t heapAfter = 0;
    uint32_t largestBlockBefore = 0;
    uint32_t largestBlockMinimum = 0;
    uint32_t largestBlockAfter = 0;
    uint32_t stackHighWaterBytes = 0;
    uint8_t errorStage = 0;
    int16_t decoderError = 0;
    int16_t encoderError = 0;
  };

  struct Progress {
    uint32_t token = 0;
    uint32_t decoderCallbacks = 0;
    uint32_t composeRows = 0;
    uint32_t encoderWrites = 0;
    uint32_t encoderWrittenBytes = 0;
  };

  PhotoProcessingWorker();

  bool begin();
  bool begin(const StartOptions& options);
  using Fetch = bool (*)(void*);
  bool submitFetch(Fetch fetch, void* context, uint32_t& token);
  bool submit(const char* inputPath, const char* outputPath,
              const char* rasterPath, uint32_t& token,
              DevelopmentStage stage = DevelopmentStage::kComplete);
  bool cancel(uint32_t token);
  bool takeResult(Result& result, TickType_t waitTicks = 0);

  State state() const;
  uint32_t activeToken() const;
  bool cancelRequested() const;
  Progress progress() const;
  // Internal callback instrumentation. Updates are token-scoped and bounded;
  // readers receive a critical-section snapshot.
  void noteDecoderCallback();
  void noteComposeRow();
  void noteEncoderWrite(size_t bytes);
  BaseType_t actualCore() const;
  UBaseType_t priority() const { return priority_; }

  // Human-readable name for Result::errorStage.
  static const char* errorStageName(uint8_t stage);

  // True while the worker task exists. The task is created on demand and tears
  // itself down after delivering a result, so its 12 KiB stack is returned to
  // the heap before the next TLS handshake needs a large contiguous block.
  bool running() const;

  void setSdHooks(const SdHooks& hooks);
  void setDevelopmentPhaseDelay(State phase, uint32_t delayMs);

 private:
  struct Job {
    Fetch fetch = nullptr;
    void* context = nullptr;
    uint32_t token;
    uint32_t submittedMs;
    char inputPath[kPathCapacity];
    char outputPath[kPathCapacity];
    char rasterPath[kPathCapacity];
    DevelopmentStage stage = DevelopmentStage::kComplete;
  };

  bool enqueue(Job& job, uint32_t& token);
  static void taskEntry(void* argument);
  void taskLoop();
  Result process(const Job& job);
  void setState(State state);
  bool developmentDelay(State phase);

  QueueHandle_t jobQueue_ = nullptr;
  QueueHandle_t resultQueue_ = nullptr;
  TaskHandle_t task_ = nullptr;
  mutable portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
  State state_ = State::kIdle;
  uint32_t activeToken_ = 0;
  uint32_t nextToken_ = 0;
  bool cancelRequested_ = false;
  uint32_t cancelRequestedMs_ = 0;
  Progress progress_;
  BaseType_t actualCore_ = -1;
  UBaseType_t priority_ = tskIDLE_PRIORITY;
  SdHooks sdHooks_;
  uint32_t decodeDelayMs_ = 0;
  uint32_t composeDelayMs_ = 0;
  uint32_t encodeDelayMs_ = 0;
};
