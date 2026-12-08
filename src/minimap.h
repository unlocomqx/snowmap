#pragma once

namespace snowmap::minimap {

struct MapPoint {
  float u = 0, v = 0;
};

void toggle();
bool visible();
void draw();
bool player_uv(MapPoint& out);
float heading();

}  // namespace snowmap::minimap
