#include "hotkeys.h"

#include <algorithm>
#include <cmath>

#include "config.h"
#include "log.h"
#include "minimap.h"
#include "overlay.h"

namespace snowmap::hotkeys {

namespace {

struct Binding {
  bool down = false;
  bool pressed(bool now) {
    bool edge = now && !down;
    down = now;
    return edge;
  }
};

bool pad_down(uint32_t buttons, int btn, int modifier) {
  if (btn <= 0) return false;
  uint32_t b = static_cast<uint32_t>(btn), m = static_cast<uint32_t>(modifier);
  if (modifier > 0 && (buttons & m) != m) return false;
  return (buttons & b) == b;
}

Binding b_toggle, b_reload, b_debug, b_waypoint, b_clear;

}  // namespace

bool pad_wanted() {
  auto& c = cfg();
  return c.pad_toggle_btn || c.pad_debug_btn || c.pad_zoom_in_btn || c.pad_zoom_out_btn || c.pad_waypoint_btn ||
         c.pad_clear_waypoints_btn;
}

void process(const std::function<bool(int)>& key_down, uint32_t pad, bool keyboard_captured, float dt) {
  auto& c = cfg();
  bool keys = !keyboard_captured;
  auto key = [&](int code) { return keys && code > 0 && key_down(code); };
  auto both = [&](int code, int btn) { return key(code) || pad_down(pad, btn, c.pad_modifier_btn); };

  if (b_toggle.pressed(both(c.toggle_key, c.pad_toggle_btn))) minimap::toggle();
  if (b_debug.pressed(both(c.debug_key, c.pad_debug_btn))) overlay::set_debug_visible(!overlay::debug_visible());
  if (b_reload.pressed(key(c.reload_key))) {
    load_config();
    LOG("input: config reloaded");
  }
  if (b_waypoint.pressed(both(c.waypoint_key, c.pad_waypoint_btn))) minimap::add_waypoint();
  if (b_clear.pressed(both(c.clear_waypoints_key, c.pad_clear_waypoints_btn))) minimap::clear_waypoints();

  float step = std::pow(2.0f, std::clamp(dt, 0.0f, 0.1f) * 1.5f);
  if (both(c.zoom_in_key, c.pad_zoom_in_btn)) c.zoom = std::min(c.zoom * step, 64.0f);
  if (both(c.zoom_out_key, c.pad_zoom_out_btn)) c.zoom = std::max(c.zoom / step, 1.0f);
}

}  // namespace snowmap::hotkeys
