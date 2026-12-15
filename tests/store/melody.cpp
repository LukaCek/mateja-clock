#include <SD.h>
#include <cassert>
#include <fstream>
#include <iterator>
#include "MelodyUpload.h"

int main() {
  using namespace alarmmelody;
  MelodyUpload transfer;
  SD.files[path(0)] = "legacy";
  for (uint8_t slot = 1; slot < count; ++slot) {
    const char* name = strrchr(path(slot <= 5 ? slot : 1), '/');
    std::ifstream input(std::string("assets/sd/audio/melodies") + name, std::ios::binary);
    std::string wav(std::istreambuf_iterator<char>(input), {});
    const auto* bytes = reinterpret_cast<const uint8_t*>(wav.data());
    const uint32_t crc = crc32(0xffffffffu, bytes, wav.size()) ^ 0xffffffffu;
    assert(!validFile(slot));
    if (slot <= 5) assert(!transfer.begin(slot, wav.size(), crc ^ 1));
    assert(transfer.begin(slot, wav.size(), crc));
    assert(transfer.appendRaw(0, bytes, chunkBytes));
    transfer.cancel();
    assert(!transfer.finish() && !validFile(slot));
    assert(transfer.begin(slot, wav.size(), crc));
    assert(!transfer.appendRaw(0, bytes + 2, chunkBytes));
    assert(!validFile(slot));
    auto upload = [&](uint32_t expected) {
      assert(transfer.begin(slot, wav.size(), expected));
      for (size_t i = 0; i < wav.size(); i += chunkBytes) {
        std::string hex;
        for (size_t j = i; j < std::min(i + chunkBytes, wav.size()); ++j) {
          const char* digits = "0123456789abcdef";
          hex += digits[bytes[j] >> 4];
          hex += digits[bytes[j] & 15];
        }
        assert(transfer.append(i, hex.c_str()));
      }
      return transfer.finish();
    };
    if (slot == 6) assert(!upload(crc ^ 1) && !validFile(slot));
    SD.failRename = true;
    assert(!upload(crc) && !validFile(slot));
    SD.failRename = false;
    assert(upload(crc) && validFile(slot));
    assert(!transfer.begin(slot, wav.size(), crc));
    assert(!transfer.begin(slot, wav.size(), 0, false));
    assert(SD.files.at(path(slot)) == wav);
  }
  assert(available() == 0x1ff);
  SD.files[path(3)].resize(47);
  assert(!validFile(3) && !(available() & (1u << 3)));
  assert(SD.files.at(path(0)) == "legacy");
}
