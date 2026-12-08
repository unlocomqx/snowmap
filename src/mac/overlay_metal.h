#pragma once
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

namespace snowmap::overlay {
bool render(id<MTLCommandBuffer> cb, id<CAMetalDrawable> drawable);
void shutdown();
}  // namespace snowmap::overlay
