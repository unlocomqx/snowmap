#pragma once

namespace snowmap::input {
void install();
void poll(float dt, bool keyboard_captured);
void feed_imgui();
void set_capture(bool mouse, bool keyboard);
void set_debug_cursor(bool on);
}  // namespace snowmap::input
