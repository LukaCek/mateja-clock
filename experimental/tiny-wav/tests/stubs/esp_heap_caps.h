#pragma once
#include <cstddef>
#include <cstdint>
constexpr uint32_t MALLOC_CAP_INTERNAL = 0x800, MALLOC_CAP_DEFAULT = 0x1000;
extern size_t fakeFree, fakeLargest;
inline size_t heap_caps_get_free_size(uint32_t) { return fakeFree; }
inline size_t heap_caps_get_largest_free_block(uint32_t) { return fakeLargest; }
