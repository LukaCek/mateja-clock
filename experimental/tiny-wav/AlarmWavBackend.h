#pragma once

// Tiny WAV facade for the existing AlarmAudio control policy.
// No Audio object, audio task or eager I2S driver is constructed here.
#include "TinyWavEsp32.h"
#include <driver/i2s.h>
#include <esp_heap_caps.h>

namespace tinywav {

// Planning bounds, NOT measured startup guarantees. 8192 DMA data at
// 88.2 kHz (5 KiB more than stock), 4096 stdio, descriptor/driver/interrupt/
// event queue/FS/allocator allowance. Rechecked on EVERY start; DMA is
// released at stop. The static 2 KiB render array is outside this estimate.
constexpr uint32_t kStartupEstimate = 18U * 1024U;
constexpr uint32_t kStartupLargestEstimate = 4096U + 32U;
constexpr uint16_t kPdmGainDenominator = 44100U;
inline uint16_t pdmGainNumerator(uint8_t ui) {
  return uint16_t(144U * (ui > 100 ? 100 : ui));
}

inline bool admitsStartup(uint32_t free, uint32_t largest) {
  return free >= kStartupEstimate + 4096U &&
         largest >= kStartupLargestEstimate;
}

inline bool startupMemoryAvailable() {
  const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DEFAULT;
  return admitsStartup(heap_caps_get_free_size(caps),
                       heap_caps_get_largest_free_block(caps));
}

class AlarmWavBackend {
 public:
  // Explicit production opt-in, while standalone Player and stock adapter
  // tests keep their original 22.05 kHz mode.
  AlarmWavBackend(bool, uint8_t, Player::Output output = Player::Output::Pdm4)
      : player_(Player::Response::Alarm, output) {}
  AlarmWavBackend(const AlarmWavBackend&) = delete;
  AlarmWavBackend& operator=(const AlarmWavBackend&) = delete;
  void forceMono(bool) {} // Parser accepts only mono PCM.
  void setVolume(uint8_t libraryLevel) {
    level_ = libraryLevel > 21 ? 21 : libraryLevel;
    if (player_.outputFactor() == 1) {
      player_.setGain(uint16_t(level_) * level_, 21U * 21U);
    }
  }
  void setUiVolume(uint8_t ui) {
    ui_ = ui > 100 ? 100 : ui;
    if (player_.outputFactor() == Player::kPdmFactor)
      player_.setGain(pdmGainNumerator(ui_), kPdmGainDenominator);
  }
  bool connecttoFS(fs::FS& fs, const char* path) {
    stopSong();
    // Cover restart as well as first use. These remain unqualified estimates.
    if (!startupMemoryAvailable()) return false;
    beforeStart_ = heapSnapshot();
    minHeap_ = beforeStart_;
    afterStart_ = afterStop_ = HeapSnapshot{};
    collecting_ = true;
    if (&fs != &SD || !path || !reader_.open(path)) {
      stopSong();
      return false;
    }
    if (!player_.start(reader_, sink_, 0)) { stopSong(); return false; }
    // Exact verified continuous curve, capped at stock's (12/21)^2.
    if (player_.outputFactor() == Player::kPdmFactor) setUiVolume(ui_);
    else setVolume(level_);
    // Prime at most six 256-frame chunks. Zero DMA-queue wait;
    // individual filesystem/driver calls are still potentially blocking.
    for (unsigned i = 0; i < 6; ++i) {
      if (!player_.pump()) { stopSong(); return false; }
    }
    lastProgressMs_ = millis();
    lastHeapSampleMs_ = lastProgressMs_;
    afterStart_ = heapSnapshot();
    recordMin(afterStart_);
    return true;
  }
  void loop() {
    // Bounded refill. No extra task: qualify the real main-loop service
    // gaps at 88.2 kHz against the 46.4-ms nominal DMA coverage.
    const uint32_t before = sink_.acceptedFrames();
    for (unsigned i = 0; i < 6 && player_.playing(); ++i) player_.pump();
    const uint32_t now = millis();
    if (sink_.acceptedFrames() != before) lastProgressMs_ = now;
    else if (now - lastProgressMs_ >= 250) player_.stop();
    if (collecting_ && now - lastHeapSampleMs_ >= 250U) {
      lastHeapSampleMs_ = now;
      recordMin(heapSnapshot());
    }
    if (!player_.playing()) stopSong();
  }
  void stopSong() {
    player_.stop();
    reader_.close();
    if (collecting_) {
      afterStop_ = heapSnapshot();
      collecting_ = false;
    }
  }
  bool isRunning() const { return player_.playing(); }
  // Keep the existing WAV proof threshold in source-equivalent bytes.
  // Neither acceptance nor DMA-completion events prove acoustic playback.
  uint32_t getFilePos() const {
    const uint32_t frames = sink_.acceptedFrames() / player_.outputFactor();
    return frames > UINT32_MAX / 2 ? UINT32_MAX : frames * 2;
  }
  uint32_t outputFramesAccepted() const { return sink_.acceptedFrames(); }
  uint32_t maxServiceGapUs() const { return sink_.maxServiceGapUs(); }
  uint32_t outputRate() const { return sink_.sampleRate(); }
  uint32_t dmaDoneEvents() const { return sink_.dmaDoneEvents(); }
  uint32_t dmaErrorEvents() const { return sink_.dmaErrorEvents(); }
  uint32_t txQueueOverflowEvents() const { return sink_.txQueueOverflowEvents(); }
  uint32_t eventQueueSaturatedPolls() const { return sink_.eventQueueSaturatedPolls(); }
  uint32_t writeFaults() const { return sink_.writeFaults(); }
  uint32_t coverageOverruns() const { return sink_.coverageOverruns(); }
  struct HeapSnapshot { uint32_t free, largest; };
  HeapSnapshot beforeStart() const { return beforeStart_; }
  HeapSnapshot afterStart() const { return afterStart_; }
  HeapSnapshot minHeap() const { return minHeap_; }
  HeapSnapshot afterStop() const { return afterStop_; }
 private:
  SdReader reader_;
  BuiltInDacSink sink_;
  Player player_;
  uint8_t level_ = 0, ui_ = 0;
  uint32_t lastProgressMs_ = 0, lastHeapSampleMs_ = 0;
  bool collecting_ = false;
  HeapSnapshot beforeStart_{}, afterStart_{}, minHeap_{}, afterStop_{};
  static HeapSnapshot heapSnapshot() {
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DEFAULT;
    return {static_cast<uint32_t>(heap_caps_get_free_size(caps)),
            static_cast<uint32_t>(heap_caps_get_largest_free_block(caps))};
  }
  void recordMin(HeapSnapshot value) {
    if (value.free < minHeap_.free) minHeap_.free = value.free;
    if (value.largest < minHeap_.largest) minHeap_.largest = value.largest;
  }
};
} // namespace tinywav
