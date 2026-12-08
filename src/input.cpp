#include "input.h"

#include <xinput.h>

#include <algorithm>
#include <cmath>

#include "config.h"
#include "log.h"
#include "minimap.h"
#include "overlay.h"

namespace snowmap::input {

namespace {

using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);

XInputGetStateFn xinput_get_state() {
  static XInputGetStateFn fn = [] {
    for (const wchar_t* name : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"})
      if (HMODULE m = LoadLibraryW(name))
        return reinterpret_cast<XInputGetStateFn>(reinterpret_cast<void*>(GetProcAddress(m, "XInputGetState")));
    return static_cast<XInputGetStateFn>(nullptr);
  }();
  return fn;
}

WORD pad_buttons() {
  auto fn = xinput_get_state();
  if (!fn) return 0;
  WORD buttons = 0;
  for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
    XINPUT_STATE st{};
    if (fn(i, &st) == ERROR_SUCCESS) buttons |= st.Gamepad.wButtons;
  }
  return buttons;
}

struct Binding {
  bool down = false;
  bool pressed(bool now) {
    bool edge = now && !down;
    down = now;
    return edge;
  }
};

bool key_down(int vk) { return vk > 0 && (GetAsyncKeyState(vk) & 0x8000) != 0; }

bool pad_down(WORD buttons, int btn, int modifier) {
  if (btn <= 0) return false;
  if (modifier > 0 && (buttons & modifier) != modifier) return false;
  return (buttons & btn) == btn;
}

Binding b_toggle, b_reload, b_debug, b_waypoint, b_clear;

}  // namespace

void poll(HWND window, bool keyboard_captured, float dt) {
  if (GetForegroundWindow() != window) return;
  auto& c = cfg();
  WORD pad = (c.pad_toggle_btn || c.pad_debug_btn || c.pad_zoom_in_btn || c.pad_zoom_out_btn || c.pad_waypoint_btn ||
              c.pad_clear_waypoints_btn)
                 ? pad_buttons()
                 : 0;
  bool keys = !keyboard_captured;
  auto both = [&](int vk, int btn) { return (keys && key_down(vk)) || pad_down(pad, btn, c.pad_modifier_btn); };

  if (b_toggle.pressed(both(c.toggle_key, c.pad_toggle_btn))) minimap::toggle();
  if (b_debug.pressed(both(c.debug_key, c.pad_debug_btn))) overlay::set_debug_visible(!overlay::debug_visible());
  if (b_reload.pressed(keys && key_down(c.reload_key))) {
    load_config();
    LOG("input: config reloaded");
  }
  if (b_waypoint.pressed(both(c.waypoint_key, c.pad_waypoint_btn))) minimap::add_waypoint();
  if (b_clear.pressed(both(c.clear_waypoints_key, c.pad_clear_waypoints_btn))) minimap::clear_waypoints();

  float step = std::pow(2.0f, std::clamp(dt, 0.0f, 0.1f) * 1.5f);
  if (both(c.zoom_in_key, c.pad_zoom_in_btn)) c.zoom = std::min(c.zoom * step, 64.0f);
  if (both(c.zoom_out_key, c.pad_zoom_out_btn)) c.zoom = std::max(c.zoom / step, 1.0f);
}

}  // namespace snowmap::input
