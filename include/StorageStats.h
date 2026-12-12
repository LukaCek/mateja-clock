#pragma once
#include <Arduino.h>
#include <nvs.h>

inline void storageStats() {
  nvs_stats_t s{};
  if (nvs_get_stats(nullptr, &s) != ESP_OK) return;
  Serial.printf(
      "[STORE] total=%u used=%u free=%u namespaces=%u heap=%u largest=%u\n",
      s.total_entries, s.used_entries, s.free_entries, s.namespace_count,
      ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  char previous[16]{};
  for (auto it = nvs_entry_find("nvs", nullptr, NVS_TYPE_ANY); it;
       it = nvs_entry_next(it)) {
    nvs_entry_info_t entry{};
    nvs_entry_info(it, &entry);
    if (!strcmp(previous, entry.namespace_name)) continue;
    strcpy(previous, entry.namespace_name);
    nvs_handle_t handle;
    if (nvs_open(previous, NVS_READONLY, &handle) == ESP_OK) {
      size_t used = 0;
      nvs_get_used_entry_count(handle, &used);
      Serial.printf("[STORE] namespace=%s entries=%u\n", previous, used);
      nvs_close(handle);
    }
  }
}
