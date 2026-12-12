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
  char album[sizeof(kAlbum)] = {0};
  bool valid = false;
};

// Parses the complete uploader JSON document. The returned config is valid
// only for schema version 1 and the fixed Mateja CLK album.
Config Parse(const char* data, std::size_t length);

}  // namespace immichconfig
