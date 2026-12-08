#include "scanner.h"

#include <cstring>
#include <fstream>
#include <string_view>

#include "config.h"
#include "json.hpp"
#include "log.h"

namespace snowmap::scanner {

namespace {

struct CompleteObjectLocator {
  uint32_t signature;
  uint32_t offset;
  uint32_t cd_offset;
  int32_t type_descriptor;
  int32_t class_descriptor;
  int32_t self;
};

uintptr_t find_type_descriptor(const mem::Module& m, const char* name) {
  std::string_view hay(reinterpret_cast<const char*>(m.data.start), m.data.end - m.data.start);
  std::string_view needle(name, std::strlen(name) + 1);
  size_t pos = hay.find(needle);
  if (pos == std::string_view::npos || pos < 16) return 0;
  return m.data.start + pos - 16;
}

uintptr_t find_locator(const mem::Module& m, uintptr_t td) {
  auto td_rva = static_cast<int32_t>(td - m.base);
  for (uintptr_t p = m.rdata.start; p + sizeof(CompleteObjectLocator) <= m.rdata.end; p += 4) {
    auto col = reinterpret_cast<const CompleteObjectLocator*>(p);
    if (col->signature == 1 && col->offset == 0 && col->type_descriptor == td_rva &&
        col->self == static_cast<int32_t>(p - m.base))
      return p;
  }
  return 0;
}

uintptr_t find_vtable_for(const mem::Module& m, uintptr_t col) {
  for (uintptr_t p = m.rdata.start; p + 16 <= m.rdata.end; p += 8)
    if (*reinterpret_cast<const uint64_t*>(p) == col) return p + 8;
  return 0;
}

}  // namespace

bool find_vtable(const mem::Module& m, const char* type_name, uintptr_t& vtable_rva) {
  uintptr_t td = find_type_descriptor(m, type_name);
  if (!td) {
    LOG("scanner: RTTI name %s not found", type_name);
    return false;
  }
  uintptr_t col = find_locator(m, td);
  if (!col) {
    LOG("scanner: no object locator for %s", type_name);
    return false;
  }
  uintptr_t vt = find_vtable_for(m, col);
  if (!vt) {
    LOG("scanner: no vtable for %s", type_name);
    return false;
  }
  vtable_rva = vt - m.base;
  LOG("scanner: %s vtable at +0x%llX", type_name, static_cast<unsigned long long>(vtable_rva));
  return true;
}

bool find_global(const mem::Module& m, Offsets& off) {
  const uint64_t vtable = m.base + off.vtable_rva;
  for (uintptr_t p = m.data.start; p + 8 <= m.data.end; p += 8) {
    uint64_t v = *reinterpret_cast<const uint64_t*>(p);
    if (v == vtable) {
      off.global_rva = p - m.base;
      off.global_is_static = true;
      LOG("scanner: static object at +0x%llX", static_cast<unsigned long long>(off.global_rva));
      return true;
    }
    if (!mem::plausible_pointer(v) || (v >= m.base && v < m.base + m.size)) continue;
    uint64_t first = 0;
    if (mem::read(v, first) && first == vtable) {
      off.global_rva = p - m.base;
      off.global_is_static = false;
      LOG("scanner: global pointer at +0x%llX -> 0x%llX", static_cast<unsigned long long>(off.global_rva),
          static_cast<unsigned long long>(v));
      return true;
    }
  }
  return false;
}

uintptr_t resolve(const mem::Module& m, const Offsets& off) {
  if (!off.has_global()) return 0;
  uintptr_t obj = m.base + off.global_rva;
  if (!off.global_is_static && !mem::read(obj, obj)) return 0;
  uint64_t first = 0;
  if (!mem::read(obj, first) || first != m.base + off.vtable_rva) return 0;
  return obj;
}

static std::filesystem::path cache_path() { return data_dir() / "offsets.cache"; }

bool load_cache(const mem::Module& m, Offsets& off) {
  std::ifstream in(cache_path().c_str());
  if (!in) return false;
  auto j = nlohmann::json::parse(in, nullptr, false);
  if (j.is_discarded()) return false;
  try {
    if (j.at("timestamp").get<uint32_t>() != m.timestamp || j.at("size").get<uint64_t>() != m.size) {
      LOG("scanner: cache is for another game build");
      return false;
    }
    off.vtable_rva = j.at("vtable_rva").get<uint64_t>();
    off.global_rva = j.at("global_rva").get<uint64_t>();
    off.global_is_static = j.at("global_is_static").get<bool>();
  } catch (const nlohmann::json::exception&) {
    return false;
  }
  if (off.vtable_rva == 0 || off.vtable_rva >= m.size || off.global_rva >= m.size) return false;
  return true;
}

void save_cache(const mem::Module& m, const Offsets& off) {
  nlohmann::json j = {{"timestamp", m.timestamp},
                      {"size", m.size},
                      {"vtable_rva", off.vtable_rva},
                      {"global_rva", off.global_rva},
                      {"global_is_static", off.global_is_static}};
  std::ofstream out(cache_path().c_str(), std::ios::trunc);
  if (out) out << j.dump(2) << '\n';
}

}  // namespace snowmap::scanner
