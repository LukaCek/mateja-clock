#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
constexpr const char* FILE_READ = "r";
extern const uint8_t* fakeFileData;
extern size_t fakeFileSize;
extern bool fakeOpenOk;
class File {
 public:
  explicit File(bool open = false) : open_(open) {}
  explicit operator bool() const { return open_; }
  size_t size() const { return open_ ? fakeFileSize : 0; }
  void close() { open_ = false; }
  bool seek(uint32_t pos) {
    if (!open_ || pos > fakeFileSize) return false;
    pos_ = pos; return true;
  }
  size_t read(uint8_t* out, size_t count) {
    if (!open_) return 0;
    const size_t n = count < fakeFileSize-pos_ ? count : fakeFileSize-pos_;
    std::memcpy(out, fakeFileData+pos_, n); pos_ += n; return n;
  }
 private:
  bool open_ = false;
  size_t pos_ = 0;
};
namespace fs { class FS {}; }
class SDClass : public fs::FS {
 public:
  File open(const char*, const char*) { return File(fakeOpenOk); }
};
extern SDClass SD;
