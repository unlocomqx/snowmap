#pragma once
#include <string>

#ifdef __OBJC__
#import <Metal/Metal.h>
#endif

namespace snowmap::terrain {
#ifdef __OBJC__
void update(id<MTLDevice> device);
#endif
std::string status();
void reset_calibration();
void shutdown();
}  // namespace snowmap::terrain
