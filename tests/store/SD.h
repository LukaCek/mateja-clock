#pragma once
#include <cstring>
#include <map>
#include <string>
constexpr int FILE_READ = 0, FILE_WRITE = 1;
struct File {
  std::string* data;
  operator bool() const { return data; }
  size_t size() const { return data->size(); }
  size_t read(uint8_t* out, size_t n) {
    memcpy(out, data->data(), n);
    return n;
  }
  size_t write(const uint8_t* in, size_t n) {
    data->assign(reinterpret_cast<const char*>(in), n);
    return n;
  }
  void close() {}
  void flush() {}
};
inline struct Card {
  std::map<std::string, std::string> files;
  bool failRename = false;
  bool exists(const char* name) { return files.count(name); }
  File open(const char* name, int mode) {
    return {mode == FILE_WRITE || exists(name) ? &files[name] : nullptr};
  }
  bool mkdir(const char*) { return true; }
  bool remove(const char* name) { return files.erase(name); }
  bool rename(const char* from, const char* to) {
    if (failRename) return false;
    files[to] = files.at(from);
    return remove(from);
  }
} SD;
