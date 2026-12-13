#pragma once

#include <cstddef>

namespace immichconfig {

constexpr char kConfigPath[] = "/clock/config/immich.json";
constexpr char kAlbum[] = "Mateja CLK";
constexpr std::size_t kMaxConfigBytes = 1024;
constexpr std::size_t kMaxBaseUrlBytes = 128;
constexpr std::size_t kMaxApiKeyBytes = 256;

struct Config {
  unsigned version = 0;
  char baseUrl[kMaxBaseUrlBytes] = {0};
  char apiKey[kMaxApiKeyBytes] = {0};
  char album[97] = {0};
  char albumId[37] = {0};
  bool publicRoots = false;
  bool valid = false;
};

bool validAlbumId(const char* id);
// Legacy records select the canonical name. Portal records pin a UUID.
Config Parse(const char* data, std::size_t length);

}  // namespace immichconfig
