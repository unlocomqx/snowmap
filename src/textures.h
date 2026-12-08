#pragma once
#include <cstdint>
#include <vector>

#include "imgui.h"

namespace snowmap::textures {

struct Info {
  int id;
  ImTextureID tex;
  uint32_t width, height, mips;
  const char* format;
  uint64_t fingerprint;
  bool hashed;
  bool calibrated;
};

std::vector<Info> list();
bool select(int id);
void unselect();
ImTextureID current(uint64_t* fingerprint = nullptr);
void shutdown();

}  // namespace snowmap::textures
