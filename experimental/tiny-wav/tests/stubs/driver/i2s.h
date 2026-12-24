#pragma once
#include <cstddef>
#include <cstdint>
using esp_err_t = int;
constexpr esp_err_t ESP_OK = 0;
enum i2s_port_t { I2S_NUM_0 };
enum i2s_mode_t { I2S_MODE_MASTER=1, I2S_MODE_TX=2, I2S_MODE_DAC_BUILT_IN=4 };
enum { I2S_BITS_PER_SAMPLE_16BIT=16, I2S_CHANNEL_FMT_ONLY_LEFT=4,
       I2S_COMM_FORMAT_STAND_I2S=1, I2S_COMM_FORMAT_STAND_MSB=2,
       I2S_DAC_CHANNEL_LEFT_EN=2,
       I2S_DAC_CHANNEL_DISABLE=0 };
enum i2s_event_type_t { I2S_EVENT_DMA_ERROR, I2S_EVENT_TX_DONE, I2S_EVENT_RX_DONE, I2S_EVENT_TX_Q_OVF };
struct i2s_event_t { i2s_event_type_t type; size_t size; };
struct i2s_config_t {
  i2s_mode_t mode{};
  uint32_t sample_rate=0;
  int bits_per_sample=0, channel_format=0, communication_format=0;
  int intr_alloc_flags=0, dma_buf_count=0, dma_buf_len=0;
  bool use_apll=false, tx_desc_auto_clear=false;
  uint32_t fixed_mclk=0;
};
esp_err_t i2s_driver_install(i2s_port_t, const i2s_config_t*, int, void*);
esp_err_t i2s_set_pin(i2s_port_t, const void*);
esp_err_t i2s_set_dac_mode(int);
esp_err_t i2s_zero_dma_buffer(i2s_port_t);
esp_err_t i2s_start(i2s_port_t);
esp_err_t i2s_stop(i2s_port_t);
esp_err_t i2s_driver_uninstall(i2s_port_t);
esp_err_t i2s_write(i2s_port_t, const void*, size_t, size_t*, unsigned);
