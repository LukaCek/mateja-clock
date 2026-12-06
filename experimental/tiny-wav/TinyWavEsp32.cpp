#include "TinyWavEsp32.h"

#if defined(ARDUINO_ARCH_ESP32)
#include <driver/i2s.h>
#include <limits.h>

namespace tinywav {
namespace {
constexpr i2s_port_t kPort = I2S_NUM_0;
constexpr uint8_t kDacGpio = 26;  // Original ESP32 DAC2, LEFT_EN on target CYD.

void silencePin() {
  dacDisable(kDacGpio);
  pinMode(kDacGpio, OUTPUT);
  digitalWrite(kDacGpio, LOW);
}
}  // namespace

bool SdReader::open(const char* path) {
  close();
  file_ = SD.open(path, FILE_READ);
  if (!isOpen() || file_.size() > UINT32_MAX) {
    close();
    return false;
  }
  return true;
}
void SdReader::close() {
  if (file_) file_.close();
}
uint32_t SdReader::size() const {
  return file_ ? static_cast<uint32_t>(file_.size()) : 0U;
}
bool SdReader::seek(uint32_t offset) {
  return file_ && file_.seek(offset);
}
size_t SdReader::read(uint8_t* output, size_t count) {
  if (!file_) return 0;
  const int got = file_.read(output, count);
  return got > 0 ? static_cast<size_t>(got) : 0;
}

bool BuiltInDacSink::begin(uint32_t sampleRate) {
  end();
  fault_ = false;
  if (sampleRate != 22050) {
    fault_ = true;
    return false;
  }
  i2s_config_t config{};
  config.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX |
                                       I2S_MODE_DAC_BUILT_IN);
  config.sample_rate = sampleRate;
  config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  config.channel_format = I2S_CHANNEL_FMT_ONLY_LEFT;
  config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  config.intr_alloc_flags = 0;
  config.dma_buf_count = 6;
  config.dma_buf_len = 256;
  config.use_apll = false;
  config.tx_desc_auto_clear = true;
  config.fixed_mclk = 0;
  if (i2s_driver_install(kPort, &config, 0, nullptr) != ESP_OK) {
    fault_ = true;
    // Another driver may own I2S0. Do not disturb its DAC/pin on failure.
    return false;
  }
  installed_ = true;
  if (i2s_set_pin(kPort, nullptr) != ESP_OK ||
      i2s_set_dac_mode(I2S_DAC_CHANNEL_LEFT_EN) != ESP_OK ||
      i2s_zero_dma_buffer(kPort) != ESP_OK ||
      i2s_start(kPort) != ESP_OK) {
    fault_ = true;
    end();
    return false;
  }
  return true;
}

size_t BuiltInDacSink::write(const uint16_t* packedDac, size_t frames) {
  if (!installed_ || fault_ || !packedDac) {
    fault_ = true;
    return 0;
  }
  size_t writtenBytes = 0;
  // Do not block alarm/UI loop while waiting for DMA capacity.
  const esp_err_t rc = i2s_write(kPort, packedDac, frames * sizeof(uint16_t),
                                 &writtenBytes, 0);
  if (rc != ESP_OK || (writtenBytes & 1U) != 0 || writtenBytes > frames * 2) {
    fault_ = true;
    return 0;
  }
  return writtenBytes / sizeof(uint16_t);
}
void BuiltInDacSink::end() {
  if (installed_) {
    i2s_stop(kPort);
    i2s_driver_uninstall(kPort);
    installed_ = false;
    silencePin();
  }
}
}  // namespace tinywav
#endif
