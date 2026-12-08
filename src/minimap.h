#pragma once
#include <cstddef>

namespace snowmap::minimap {

struct MapPoint {
  float u = 0, v = 0;
};

void toggle();
bool visible();
void draw();
bool player_uv(MapPoint& out);
float heading();
bool heading_locked();
void add_waypoint();
void clear_waypoints();
void remove_waypoint(size_t index);
MapPoint world_to_uv(float a, float b);

}  // namespace snowmap::minimap
