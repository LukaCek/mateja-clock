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
  acceptedFrames_ = maxServiceGapUs_ = 0;
  serviced_ = false;
  sampleRate_ = sampleRate;
  dmaDoneEvents_ = dmaErrorEvents_ = txQueueOverflowEvents_ = 0;
  eventQueueSaturatedPolls_ = writeFaults_ = coverageOverruns_ = 0;
  const bool pdm = sampleRate == 88200;
  if (sampleRate != 22050 && !pdm) {
    fault_ = true;
    return false;
  }
  i2s_config_t config{};
  config.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX |
                                       I2S_MODE_DAC_BUILT_IN);
  config.sample_rate = sampleRate;
  config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  config.channel_format = I2S_CHANNEL_FMT_ONLY_LEFT;
  // Match the pinned audio library's built-in-DAC (not external-I2S) path.
  config.communication_format = I2S_COMM_FORMAT_STAND_MSB;
  config.intr_alloc_flags = 0;
  // At 88.2 kHz the old 6x256 covers just 17.4 ms. 8x512 provides
  // 46.4 ms nominal (prior actual worst service gap 31.1 ms).
  // Stock geometry remains unchanged.
  config.dma_buf_count = pdm ? kPdmBufferCount : 6;
  config.dma_buf_len = pdm ? kPdmBufferFrames : 256;
  config.use_apll = false;
  config.tx_desc_auto_clear = true;
  config.fixed_mclk = 0;
  // The event queue observes DMA completion/error/TX queue overflow.
  // These are driver observations, NOT proof of acoustic drain or an
  // exhaustive underrun counter. Never block waiting for an event.
  if (i2s_driver_install(kPort, &config, pdm ? kEventQueueDepth : 0,
                         pdm ? &eventQueue_ : nullptr) != ESP_OK) {
    eventQueue_ = nullptr;
    fault_ = true;
    // Another driver may own I2S0. Do not disturb its DAC/pin on failure.
    return false;
  }
  installed_ = true;
  // In IDF 4.4 i2s_set_pin(port, nullptr) enables BOTH DAC channels. Avoid
  // briefly routing GPIO25: this clock owns only DAC2/GPIO26 for alarm sound.
  if (i2s_set_dac_mode(I2S_DAC_CHANNEL_LEFT_EN) != ESP_OK ||
      i2s_zero_dma_buffer(kPort) != ESP_OK ||
      i2s_start(kPort) != ESP_OK) {
    fault_ = true;
    end();
    return false;
  }
  return true;
}

void BuiltInDacSink::prepare(uint16_t* packedDac, size_t frames) {
  // Original ESP32, legacy I2S 16-bit mono: each 32-bit FIFO word plays
  // high half first. Pack once, not again when retrying a short write.
  for (size_t i = 1; i < frames; i += 2) {
    const uint16_t first = packedDac[i - 1];
    packedDac[i - 1] = packedDac[i];
    packedDac[i] = first;
  }
}

size_t BuiltInDacSink::write(const uint16_t* packedDac, size_t frames) {
  const size_t maxFrames = sampleRate_ == 88200 ?
      Player::kMaxOutputFrames : Player::kFrames;
  if (!installed_ || fault_ || !packedDac || frames > maxFrames) {
    ++writeFaults_;
    fault_ = true;
    return 0;
  }
  const uint32_t now = micros();
  if (serviced_) {
    const uint32_t gap = now - lastServiceUs_;
    if (gap > maxServiceGapUs_) maxServiceGapUs_ = gap;
    if (sampleRate_ == 88200 && gap > kPdmNominalCoverageUs) ++coverageOverruns_;
  }
  lastServiceUs_ = now;
  serviced_ = true;
  drainEvents();
  size_t writtenBytes = 0;
  // Zero wait for DMA queue capacity. The pinned SDK still takes an internal
  // mutex with portMAX_DELAY; exclusive single-writer ownership is mandatory.
  const esp_err_t rc = i2s_write(kPort, packedDac, frames * sizeof(uint16_t),
                                 &writtenBytes, 0);
  if (rc != ESP_OK || (writtenBytes & 1U) != 0 || writtenBytes > frames * 2) {
    ++writeFaults_;
    fault_ = true;
    return 0;
  }
  const uint32_t accepted = writtenBytes / sizeof(uint16_t);
  acceptedFrames_ = acceptedFrames_ > UINT32_MAX - accepted ?
      UINT32_MAX : acceptedFrames_ + accepted;
  return accepted;
}
void BuiltInDacSink::drainEvents() {
  if (!eventQueue_) return;
  i2s_event_t event{};
  uint32_t n = 0;
  while (n < kEventQueueDepth && xQueueReceive(eventQueue_, &event, 0) == pdTRUE) {
    ++n;
    switch (event.type) {
      case I2S_EVENT_DMA_ERROR: ++dmaErrorEvents_; break;
      case I2S_EVENT_TX_DONE: ++dmaDoneEvents_; break;
      case I2S_EVENT_TX_Q_OVF: ++txQueueOverflowEvents_; break;
      default: break;
    }
  }
  if (n == kEventQueueDepth) ++eventQueueSaturatedPolls_;
}

void BuiltInDacSink::end() {
  if (installed_) {
    i2s_set_dac_mode(I2S_DAC_CHANNEL_DISABLE);
    i2s_stop(kPort);
    drainEvents();
    i2s_driver_uninstall(kPort);
    eventQueue_ = nullptr;
    installed_ = false;
    silencePin();
  }
}
}  // namespace tinywav
#endif
