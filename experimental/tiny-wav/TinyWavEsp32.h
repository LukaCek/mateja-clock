#pragma once

// Arduino-ESP32 2.0.x / ESP-IDF 4.4 legacy-I2S adapter.
// This experiment must NOT be compiled into production until validated on CYD.
#include "TinyPcmWav.h"

#if defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h>
#include <SD.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

namespace tinywav {

// Caller initializes SD and owns synchronization against photo/Immich I/O.
// Arduino File's actual heap/stdio allocation MUST be measured on-device.
class SdReader final : public Reader {
 public:
  SdReader() = default;
  ~SdReader() override { close(); }
  SdReader(const SdReader&) = delete;
  SdReader& operator=(const SdReader&) = delete;
  bool open(const char* path);
  void close();
  bool isOpen() const { return static_cast<bool>(file_); }
  uint32_t size() const override;
  bool seek(uint32_t offset) override;
  size_t read(uint8_t* output, size_t count) override;
 private:
  File file_;
};

// Exclusive I2S0+internal DAC GPIO26 ownership is required; never run it
// alongside ESP32-audioI2S or another driver using I2S0.
class BuiltInDacSink final : public Sink {
 public:
  BuiltInDacSink() = default;
  ~BuiltInDacSink() override { end(); }
  BuiltInDacSink(const BuiltInDacSink&) = delete;
  BuiltInDacSink& operator=(const BuiltInDacSink&) = delete;
  bool begin(uint32_t sampleRate) override;
  void prepare(uint16_t* packedDac, size_t frames) override;
  size_t write(const uint16_t* packedDac, size_t frames) override;
  bool healthy() const override { return !fault_; }
  void end() override;
  uint32_t acceptedFrames() const { return acceptedFrames_; }
  uint32_t maxServiceGapUs() const { return maxServiceGapUs_; }
  uint32_t sampleRate() const { return sampleRate_; }
  uint32_t dmaDoneEvents() const { return dmaDoneEvents_; }
  uint32_t dmaErrorEvents() const { return dmaErrorEvents_; }
  uint32_t txQueueOverflowEvents() const { return txQueueOverflowEvents_; }
  uint32_t eventQueueSaturatedPolls() const { return eventQueueSaturatedPolls_; }
  uint32_t writeFaults() const { return writeFaults_; }
  uint32_t coverageOverruns() const { return coverageOverruns_; }
  static constexpr uint32_t kPdmBufferCount = 8;
  static constexpr uint32_t kPdmBufferFrames = 512;
  static constexpr uint32_t kPdmNominalCoverageUs = 46439;
  static constexpr uint32_t kEventQueueDepth = 16;
 private:
  void drainEvents();
  QueueHandle_t eventQueue_ = nullptr;
  uint32_t sampleRate_ = 0, dmaDoneEvents_ = 0, dmaErrorEvents_ = 0;
  uint32_t txQueueOverflowEvents_ = 0, eventQueueSaturatedPolls_ = 0;
  uint32_t writeFaults_ = 0, coverageOverruns_ = 0;
  bool installed_ = false;
  bool fault_ = false;
  uint32_t acceptedFrames_ = 0;
  uint32_t lastServiceUs_ = 0, maxServiceGapUs_ = 0;
  bool serviced_ = false;
};

}  // namespace tinywav
#endif
