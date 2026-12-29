#pragma once
#include <cstddef>
#include <memory>
#include <new>

// Ten-row blocks preserve fixed capacity without reserving the entire inbox
// in RAM when it is empty. No relocation/copy of existing rows on growth.
// The owner must reserve before mutating durable state, and never index an
// unreserved row. Allocation failure never invalidates existing blocks.
template<class Row, std::size_t Capacity, std::size_t BlockSize = 10>
class LazyMessageIndex {
  static_assert(Capacity > 0 && BlockSize > 0 && Capacity % BlockSize == 0, "whole blocks");
 public:
  bool reserve(std::size_t rows) {
    if (rows > Capacity) return false;
    const std::size_t blocks=(rows+BlockSize-1)/BlockSize;
    for (std::size_t i=0;i<blocks;++i) {
      if (!blocks_[i]) {
        blocks_[i].reset(new(std::nothrow) Row[BlockSize]{});
        if (!blocks_[i]) return false;
      }
    }
    return true;
  }
  Row& operator[](std::size_t i) { return blocks_[i/BlockSize][i%BlockSize]; }
  const Row& operator[](std::size_t i) const { return blocks_[i/BlockSize][i%BlockSize]; }
  void trim(std::size_t rows) {
    const std::size_t blocks=(rows+BlockSize-1)/BlockSize;
    for (std::size_t i=blocks;i<Capacity/BlockSize;++i) blocks_[i].reset();
  }
 private:
  std::unique_ptr<Row[]> blocks_[Capacity/BlockSize];
};
