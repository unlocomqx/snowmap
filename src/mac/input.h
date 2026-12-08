#pragma once

#ifdef __OBJC__
@class NSEvent;
#endif

namespace snowmap::input {
#ifdef __OBJC__
NSEvent* on_event(NSEvent* ev);
#endif
void clear_keys();
void poll(float dt, bool keyboard_captured);
void feed_imgui();
void set_capture(bool mouse, bool keyboard);
void set_debug_cursor(bool on);
void shutdown();
}  // namespace snowmap::input
