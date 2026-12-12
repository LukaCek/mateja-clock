#pragma once
#include <cstddef>
#include <cstring>
#include <memory>
#include <new>

// Transaction-scoped storage only; no allocation while a sync service is idle.
template <std::size_t MaxIds, std::size_t IdBytes>
class TransientAssetIds {
 public:
  bool prepare(std::size_t capacity) {
    if (capacity > MaxIds) return false;
    if (!capacity) { clear(); return true; }
    std::unique_ptr<char[]> next(new (std::nothrow) char[capacity * IdBytes]());
    if (!next) return false;
    data_ = std::move(next); capacity_ = capacity; return true;
  }
  void clear() { data_.reset(); capacity_ = 0; }
  bool put(std::size_t index, const char* id) {
    if (!id || index >= capacity_ || std::strlen(id) >= IdBytes) return false;
    std::strcpy(data_.get() + index * IdBytes, id); return true;
  }
  const char* get(std::size_t index) const {
    return index < capacity_ ? data_.get() + index * IdBytes : nullptr;
  }
  std::size_t bytes() const { return capacity_ * IdBytes; }
 private:
  std::unique_ptr<char[]> data_;
  std::size_t capacity_ = 0;
};
