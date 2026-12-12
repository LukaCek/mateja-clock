#include "SdArbiter.h"

#include <Arduino.h>
#include <freertos/semphr.h>

namespace {

StaticSemaphore_t mutexStorage;
SemaphoreHandle_t mutexHandle = nullptr;
portMUX_TYPE initMux = portMUX_INITIALIZER_UNLOCKED;
portMUX_TYPE diagnosticsMux = portMUX_INITIALIZER_UNLOCKED;

bool owned = false;
TaskHandle_t owner = nullptr;
uint32_t acquiredAtMs = 0;
uint16_t recursionDepth = 0;

SemaphoreHandle_t mutex() {
  portENTER_CRITICAL(&initMux);
  if (mutexHandle == nullptr) {
    mutexHandle = xSemaphoreCreateRecursiveMutexStatic(&mutexStorage);
  }
  SemaphoreHandle_t result = mutexHandle;
  portEXIT_CRITICAL(&initMux);
  return result;
}

TickType_t timeoutTicks(uint32_t timeoutMs) {
  if (timeoutMs == 0) return 0;

#if INCLUDE_xTaskGetSchedulerState == 1
  if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) return 0;
#else
  return 0;
#endif

  uint64_t ticks =
      (static_cast<uint64_t>(timeoutMs) * configTICK_RATE_HZ + 999U) / 1000U;
  const uint64_t maxFiniteTicks = static_cast<uint64_t>(portMAX_DELAY) - 1U;
  if (ticks > maxFiniteTicks) ticks = maxFiniteTicks;
  return static_cast<TickType_t>(ticks);
}

}  // namespace

bool SdArbiter::take(uint32_t timeoutMs) {
  SemaphoreHandle_t handle = mutex();
  if (handle == nullptr ||
      xSemaphoreTakeRecursive(handle, timeoutTicks(timeoutMs)) != pdTRUE) {
    return false;
  }

  const TaskHandle_t current = xTaskGetCurrentTaskHandle();
  portENTER_CRITICAL(&diagnosticsMux);
  if (!owned) {
    owned = true;
    owner = current;
    acquiredAtMs = millis();
    recursionDepth = 1;
  } else {
    ++recursionDepth;
  }
  portEXIT_CRITICAL(&diagnosticsMux);
  return true;
}

bool SdArbiter::give() {
  SemaphoreHandle_t handle = mutex();
  if (handle == nullptr) return false;

  const TaskHandle_t current = xTaskGetCurrentTaskHandle();
  portENTER_CRITICAL(&diagnosticsMux);
  if (!owned || owner != current) {
    portEXIT_CRITICAL(&diagnosticsMux);
    return false;
  }
  if (recursionDepth > 1) {
    --recursionDepth;
  } else {
    owned = false;
    owner = nullptr;
    acquiredAtMs = 0;
    recursionDepth = 0;
  }
  portEXIT_CRITICAL(&diagnosticsMux);
  return xSemaphoreGiveRecursive(handle) == pdTRUE;
}

SdArbiter::Diagnostics SdArbiter::diagnostics() {
  Diagnostics result;
  uint32_t heldSince = 0;

  portENTER_CRITICAL(&diagnosticsMux);
  result.owned = owned;
  result.owner = owner;
  result.recursionDepth = recursionDepth;
  heldSince = acquiredAtMs;
  portEXIT_CRITICAL(&diagnosticsMux);

  result.heldForMs = result.owned ? millis() - heldSince : 0;
  return result;
}
