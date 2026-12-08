#pragma once
#import <Metal/Metal.h>

#include "textures.h"

namespace snowmap::textures {
void update();
void use_generated(id<MTLDevice> device, const uint8_t* rgba, uint32_t size, uint64_t fingerprint);
void use_texture(id<MTLTexture> tex, uint64_t fingerprint);
}  // namespace snowmap::textures
