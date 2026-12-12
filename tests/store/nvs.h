#pragma once
#include <cstring>
#include <map>
#include <string>
using nvs_handle_t = int;
enum {
  ESP_OK,
  ESP_ERR_NVS_NOT_FOUND,
  ESP_ERR_NVS_INVALID_LENGTH,
  NVS_READWRITE
};
struct nvs_stats_t {
  size_t free_entries;
};
inline struct Flash {
  std::map<std::string, std::string> data;
  size_t free = 472;
  bool corruptWrite = false;
  int writes = 0, failAt = 0;
  bool fail() { return ++writes == failAt; }
} flash;
inline int nvs_open(const char*, int, int*) { return 0; }
inline int nvs_commit(int) { return flash.fail() ? -1 : 0; }
inline int nvs_get_stats(const char*, nvs_stats_t* s) {
  s->free_entries = flash.free;
  return 0;
}
inline int nvs_erase_key(int, const char* key) {
  if (flash.fail()) return -1;
  flash.data.erase(key);
  return 0;
}
inline int nvs_set_blob(int, const char* key, const void* bytes, size_t size) {
  if (flash.fail()) return -1;
  flash.data[key].assign(static_cast<const char*>(bytes), size);
  if (flash.corruptWrite && size > 4) flash.data[key].back() ^= 1;
  return 0;
}
inline int nvs_get_blob(int, const char* key, void* out, size_t* size) {
  if (!flash.data.count(key)) return ESP_ERR_NVS_NOT_FOUND;
  auto& value = flash.data.at(key);
  if (value.size() > *size) return ESP_ERR_NVS_INVALID_LENGTH;
  memcpy(out, value.data(), value.size());
  *size = value.size();
  return 0;
}
inline int nvs_set_u32(int h, const char* key, uint32_t v) {
  return nvs_set_blob(h, key, &v, 4);
}
inline int nvs_get_u32(int h, const char* key, uint32_t* v) {
  size_t n = 4;
  return nvs_get_blob(h, key, v, &n);
}
