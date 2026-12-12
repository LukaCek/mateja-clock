#include <nvs_flash.h>

extern "C" esp_err_t __real_nvs_flash_init();
extern "C" esp_err_t __wrap_nvs_flash_init() {
  const auto error = __real_nvs_flash_init();
  return error == ESP_ERR_NVS_NO_FREE_PAGES ||
                 error == ESP_ERR_NVS_NEW_VERSION_FOUND
             ? ESP_FAIL
             : error;
}
