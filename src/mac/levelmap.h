#pragma once
#import <Metal/Metal.h>

#include <cstdint>
#include <filesystem>
#include <string>

namespace snowmap::levelmap {

struct Result {
  id<MTLTexture> texture;
  std::string level;
};

bool load(id<MTLDevice> device, const uint8_t* heights, uint32_t width, uint32_t height, Result& out);
bool load_from(const std::filesystem::path& dir, id<MTLDevice> device, const uint8_t* heights, uint32_t width, uint32_t height,
               Result& out);

}  // namespace snowmap::levelmap
