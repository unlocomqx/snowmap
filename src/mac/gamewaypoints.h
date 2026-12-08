#pragma once
#include <string>
#include <vector>

#include "config.h"

namespace snowmap::gamewaypoints {
void set_level(const std::string& level);
void poll();
std::vector<Waypoint> current();
}  // namespace snowmap::gamewaypoints
