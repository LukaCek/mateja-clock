#pragma once

// Opt-in development facade for the existing AlarmAudio control policy.
// No Audio object, audio task or eager I2S driver is constructed here.
#include "TinyWavEsp32.h"
#include <driver/i2s.h>
#include <esp_heap_caps.h>

namespace tinywav {

// Planning bounds, NOT measured startup guarantees. Includes 3072 DMA data,
// 4096 stdio, descriptors/driver/interrupt/FS/allocator allowance. Rechecked
// on EVERY start; nothing large is retained after stopSong().
constexpr uint32_t kStartupEstimate = 12U * 1024U;
constexpr uint32_t kStartupLargestEstimate = 4096U + 32U;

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
  AlarmWavBackend(bool, uint8_t) {}
  AlarmWavBackend(const AlarmWavBackend&) = delete;
  AlarmWavBackend& operator=(const AlarmWavBackend&) = delete;
  void forceMono(bool) {} // Parser accepts only mono PCM.
  void setVolume(uint8_t libraryLevel) {
    level_ = libraryLevel > 21 ? 21 : libraryLevel;
    player_.setGain(uint16_t(level_) * level_, 21U * 21U);
  }
  bool connecttoFS(fs::FS& fs, const char* path) {
    stopSong();
    // Cover restart as well as first use. These remain unqualified estimates.
    if (!startupMemoryAvailable()) return false;
    if (&fs != &SD || !path || !reader_.open(path)) return false;
    if (!player_.start(reader_, sink_, 0)) { stopSong(); return false; }
    setVolume(level_); // Preserve old capped 21-step squared amplitude curve.
    // Prime at most six 256-frame chunks. Zero DMA-queue wait;
    // individual filesystem/driver calls are still potentially blocking.
    for (unsigned i = 0; i < 6; ++i) {
      if (!player_.pump()) { stopSong(); return false; }
    }
    lastProgressMs_ = millis();
    return true;
  }
  void loop() {
    // Bounded refill. No new task: main-loop service gaps remain a hardware
    // acceptance blocker; six mono DMA blocks cover only ~69.7 ms.
    const uint32_t before = sink_.acceptedFrames();
    for (unsigned i = 0; i < 6 && player_.playing(); ++i) player_.pump();
    const uint32_t now = millis();
    if (sink_.acceptedFrames() != before) lastProgressMs_ = now;
    else if (now - lastProgressMs_ >= 250) player_.stop();
    if (!player_.playing()) reader_.close();
  }
  void stopSong() { player_.stop(); reader_.close(); }
  bool isRunning() const { return player_.playing(); }
  // Driver acceptance, NOT DAC-drained bytes or acoustic proof.
  uint32_t getFilePos() const {
    const uint32_t frames = sink_.acceptedFrames();
    return frames > UINT32_MAX / 2 ? UINT32_MAX : frames * 2;
  }
  uint32_t maxServiceGapUs() const { return sink_.maxServiceGapUs(); }
 private:
  SdReader reader_;
  BuiltInDacSink sink_;
  Player player_{Player::Response::Alarm};
  uint8_t level_ = 0;
  uint32_t lastProgressMs_ = 0;
};
} // namespace tinywav
