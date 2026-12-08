#pragma once
#include <cstdint>
#include <string>

#include "memory.h"

namespace snowmap::scanner {

struct Offsets {
  uintptr_t vtable_rva = 0;
  uintptr_t global_rva = 0;
  bool global_is_static = false;
  bool has_global() const { return global_rva != 0; }
};

bool find_vtable(const mem::Module& m, const char* type_name, uintptr_t& vtable_rva);
bool find_global(const mem::Module& m, Offsets& off);
uintptr_t resolve(const mem::Module& m, const Offsets& off);

bool load_cache(const mem::Module& m, Offsets& off);
void save_cache(const mem::Module& m, const Offsets& off);

}  // namespace snowmap::scanner
