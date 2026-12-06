#pragma once

// Arduino-ESP32 2.0.x / ESP-IDF 4.4 legacy-I2S adapter.
// This experiment must NOT be compiled into production until validated on CYD.
#include "TinyPcmWav.h"

#if defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h>
#include <SD.h>

namespace tinywav {

// Caller initializes SD and owns synchronization against photo/Immich I/O.
// Arduino File's actual heap/stdio allocation MUST be measured on-device.
class SdReader final : public Reader {
 public:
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
  bool begin(uint32_t sampleRate) override;
  size_t write(const uint16_t* packedDac, size_t frames) override;
  bool healthy() const override { return !fault_; }
  void end() override;
 private:
  bool installed_ = false;
  bool fault_ = false;
};

}  // namespace tinywav
#endif
