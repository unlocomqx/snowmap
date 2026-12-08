#pragma once
#include <cstddef>
#include <cstdint>

namespace snowmap::mem {

struct Section {
  uintptr_t start = 0;
  uintptr_t end = 0;
  bool valid() const { return end > start; }
};

struct Module {
  uintptr_t base = 0;
  size_t size = 0;
  uint32_t timestamp = 0;
  Section rdata;
  Section data;
};

bool plausible_pointer(uint64_t v);
bool read(uintptr_t addr, void* out, size_t size);

template <class T>
bool read(uintptr_t addr, T& out) {
  return read(addr, &out, sizeof(T));
}

bool game_module(Module& out);

}  // namespace snowmap::mem
