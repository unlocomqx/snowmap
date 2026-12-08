#pragma once
#import <Metal/Metal.h>

#include "textures.h"

namespace snowmap::textures {
bool install_hooks(id<MTLDevice> device);
void update(id<MTLDevice> device);
}  // namespace snowmap::textures
