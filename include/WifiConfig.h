#pragma once

#include <cstddef>
#include <cstdint>

// Legacy migration path and serial provisioning identifier for NVS.
// The file is uploaded by tools/upload_wifi_config.py and is never committed.
namespace wificonfig {

constexpr char kConfigPath[] = "/clock/config/wifi.json";
constexpr std::size_t kMaxConfigBytes = 512;
constexpr std::size_t kMaxSsidBytes = 65;      // 64 chars + NUL
constexpr std::size_t kMaxPasswordBytes = 65;  // 64 chars + NUL

struct Credentials {
  char ssid[kMaxSsidBytes] = {0};
  char password[kMaxPasswordBytes] = {0};
  bool valid = false;
};

// Parses {"ssid":"...","password":"..."} (the password key is optional).
// Returns valid=false when the payload is not a JSON object, the ssid is
// missing or empty, a value overflows, or an unsupported escape is used.
Credentials Parse(const char* data, std::size_t length);

constexpr uint8_t kCapacity = 10;
struct Profile {
  char ssid[33]{};
  char password[65]{};
  uint8_t hidden = 0;
  bool valid() const;
};

// Byte-only wire format inside the storage-v2 envelope. Only occupied
// entries are serialized. A zero count is an intentional empty list.
struct Profiles {
  char magic[3] = {'W', 'F', 1};
  uint8_t count = 0;
  uint8_t preferred = 0;
  Profile items[kCapacity]{};
  size_t bytes() const { return 5 + sizeof(Profile) * count; }
  int find(const char* ssid) const;
  bool valid() const;
  bool decode(const void* data, size_t length);
  bool put(const Profile& value, bool edit);
  bool remove(const char* ssid);
};
static_assert(sizeof(Profiles) == 995, "Wi-Fi wire format");

// One round: preferred first, then strongest visible, then hidden.
struct Round {
  int16_t signal[kCapacity]{};
  uint16_t tried = 0;
  void observe(const Profiles&, const char* ssid, int rssi);
  int next(const Profiles&);
};

}  // namespace wificonfig
