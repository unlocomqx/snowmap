#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <GameController/GameController.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "hotkeys.h"
#include "imgui.h"
#include "input.h"
#include "log.h"
#include "platform.h"

namespace snowmap::input {

namespace {

enum class Kind { Key, MousePos, MouseButton, Wheel, Text, Focus };

struct Event {
  Kind kind;
  int code;
  bool down;
  float x, y;
  std::string text;
  Event(Kind k, int c = 0, bool d = false, float px = 0, float py = 0, std::string t = {})
      : kind(k), code(c), down(d), x(px), y(py), text(std::move(t)) {}
};

std::mutex mtx;
std::vector<Event> queue;
std::atomic<bool> keys[256];
std::atomic<bool> capture_mouse, capture_keyboard;
id monitor;
id resign_observer;
bool debug_cursor;
int saved_relative = -1;

ImGuiKey imgui_key(int kc) {
  switch (kc) {
    case kVK_ANSI_A: return ImGuiKey_A;
    case kVK_ANSI_B: return ImGuiKey_B;
    case kVK_ANSI_C: return ImGuiKey_C;
    case kVK_ANSI_D: return ImGuiKey_D;
    case kVK_ANSI_E: return ImGuiKey_E;
    case kVK_ANSI_F: return ImGuiKey_F;
    case kVK_ANSI_G: return ImGuiKey_G;
    case kVK_ANSI_H: return ImGuiKey_H;
    case kVK_ANSI_I: return ImGuiKey_I;
    case kVK_ANSI_J: return ImGuiKey_J;
    case kVK_ANSI_K: return ImGuiKey_K;
    case kVK_ANSI_L: return ImGuiKey_L;
    case kVK_ANSI_M: return ImGuiKey_M;
    case kVK_ANSI_N: return ImGuiKey_N;
    case kVK_ANSI_O: return ImGuiKey_O;
    case kVK_ANSI_P: return ImGuiKey_P;
    case kVK_ANSI_Q: return ImGuiKey_Q;
    case kVK_ANSI_R: return ImGuiKey_R;
    case kVK_ANSI_S: return ImGuiKey_S;
    case kVK_ANSI_T: return ImGuiKey_T;
    case kVK_ANSI_U: return ImGuiKey_U;
    case kVK_ANSI_V: return ImGuiKey_V;
    case kVK_ANSI_W: return ImGuiKey_W;
    case kVK_ANSI_X: return ImGuiKey_X;
    case kVK_ANSI_Y: return ImGuiKey_Y;
    case kVK_ANSI_Z: return ImGuiKey_Z;
    case kVK_ANSI_0: return ImGuiKey_0;
    case kVK_ANSI_1: return ImGuiKey_1;
    case kVK_ANSI_2: return ImGuiKey_2;
    case kVK_ANSI_3: return ImGuiKey_3;
    case kVK_ANSI_4: return ImGuiKey_4;
    case kVK_ANSI_5: return ImGuiKey_5;
    case kVK_ANSI_6: return ImGuiKey_6;
    case kVK_ANSI_7: return ImGuiKey_7;
    case kVK_ANSI_8: return ImGuiKey_8;
    case kVK_ANSI_9: return ImGuiKey_9;
    case kVK_ANSI_Minus: return ImGuiKey_Minus;
    case kVK_ANSI_Equal: return ImGuiKey_Equal;
    case kVK_ANSI_Period: return ImGuiKey_Period;
    case kVK_ANSI_Comma: return ImGuiKey_Comma;
    case kVK_ANSI_Slash: return ImGuiKey_Slash;
    case kVK_ANSI_Semicolon: return ImGuiKey_Semicolon;
    case kVK_ANSI_Quote: return ImGuiKey_Apostrophe;
    case kVK_ANSI_LeftBracket: return ImGuiKey_LeftBracket;
    case kVK_ANSI_RightBracket: return ImGuiKey_RightBracket;
    case kVK_ANSI_Backslash: return ImGuiKey_Backslash;
    case kVK_ANSI_Grave: return ImGuiKey_GraveAccent;
    case kVK_Return: return ImGuiKey_Enter;
    case kVK_ANSI_KeypadEnter: return ImGuiKey_KeypadEnter;
    case kVK_Tab: return ImGuiKey_Tab;
    case kVK_Space: return ImGuiKey_Space;
    case kVK_Delete: return ImGuiKey_Backspace;
    case kVK_ForwardDelete: return ImGuiKey_Delete;
    case kVK_Escape: return ImGuiKey_Escape;
    case kVK_LeftArrow: return ImGuiKey_LeftArrow;
    case kVK_RightArrow: return ImGuiKey_RightArrow;
    case kVK_UpArrow: return ImGuiKey_UpArrow;
    case kVK_DownArrow: return ImGuiKey_DownArrow;
    case kVK_Home: return ImGuiKey_Home;
    case kVK_End: return ImGuiKey_End;
    case kVK_PageUp: return ImGuiKey_PageUp;
    case kVK_PageDown: return ImGuiKey_PageDown;
    case kVK_Shift: return ImGuiKey_LeftShift;
    case kVK_RightShift: return ImGuiKey_RightShift;
    case kVK_Control: return ImGuiKey_LeftCtrl;
    case kVK_RightControl: return ImGuiKey_RightCtrl;
    case kVK_Option: return ImGuiKey_LeftAlt;
    case kVK_RightOption: return ImGuiKey_RightAlt;
    case kVK_Command: return ImGuiKey_LeftSuper;
    case kVK_RightCommand: return ImGuiKey_RightSuper;
    default: return ImGuiKey_None;
  }
}

void push(Event e) {
  std::lock_guard lock(mtx);
  if (queue.size() < 1024) queue.push_back(std::move(e));
}

bool mouse_pos(NSEvent* ev, float& x, float& y) {
  NSView* view = ev.window.contentView;
  if (!view) return false;
  NSPoint p = [view convertPoint:ev.locationInWindow fromView:nil];
  x = static_cast<float>(p.x);
  y = static_cast<float>(view.isFlipped ? p.y : view.bounds.size.height - p.y);
  return true;
}

void set_key(int code, bool down) {
  if (code >= 0 && code < 256) keys[code] = down;
}

void clear_keys() {
  for (auto& k : keys) k = false;
  push({Kind::Focus});
}

NSEvent* on_event(NSEvent* ev) {
  bool want_mouse = capture_mouse, want_keys = capture_keyboard;
  switch (ev.type) {
    case NSEventTypeKeyDown:
    case NSEventTypeKeyUp: {
      bool down = ev.type == NSEventTypeKeyDown;
      int code = ev.keyCode;
      set_key(code, down);
      push({Kind::Key, code, down});
      if (down && want_keys) {
        NSString* chars = ev.characters;
        if (chars.length && !(ev.modifierFlags & NSEventModifierFlagCommand)) push(Event(Kind::Text, 0, false, 0, 0, chars.UTF8String));
      }
      return want_keys ? nil : ev;
    }
    case NSEventTypeFlagsChanged: {
      int code = ev.keyCode;
      NSEventModifierFlags f = ev.modifierFlags;
      bool down = false;
      switch (code) {
        case kVK_Shift:
        case kVK_RightShift: down = f & NSEventModifierFlagShift; break;
        case kVK_Control:
        case kVK_RightControl: down = f & NSEventModifierFlagControl; break;
        case kVK_Option:
        case kVK_RightOption: down = f & NSEventModifierFlagOption; break;
        case kVK_Command:
        case kVK_RightCommand: down = f & NSEventModifierFlagCommand; break;
        default: break;
      }
      set_key(code, down);
      push({Kind::Key, code, down});
      return ev;
    }
    case NSEventTypeMouseMoved:
    case NSEventTypeLeftMouseDragged:
    case NSEventTypeRightMouseDragged:
    case NSEventTypeOtherMouseDragged: {
      float x, y;
      if (mouse_pos(ev, x, y)) push({Kind::MousePos, 0, false, x, y});
      return ev;
    }
    case NSEventTypeLeftMouseDown:
    case NSEventTypeLeftMouseUp:
    case NSEventTypeRightMouseDown:
    case NSEventTypeRightMouseUp:
    case NSEventTypeOtherMouseDown:
    case NSEventTypeOtherMouseUp: {
      bool down = ev.type == NSEventTypeLeftMouseDown || ev.type == NSEventTypeRightMouseDown ||
                  ev.type == NSEventTypeOtherMouseDown;
      int button = static_cast<int>(ev.buttonNumber);
      float x, y;
      if (mouse_pos(ev, x, y)) push({Kind::MousePos, 0, false, x, y});
      if (button < 5) push({Kind::MouseButton, button, down});
      return want_mouse ? nil : ev;
    }
    case NSEventTypeScrollWheel: {
      float dx = static_cast<float>(ev.scrollingDeltaX), dy = static_cast<float>(ev.scrollingDeltaY);
      if (ev.hasPreciseScrollingDeltas) {
        dx *= 0.1f;
        dy *= 0.1f;
      }
      push({Kind::Wheel, 0, false, dx, dy});
      return want_mouse ? nil : ev;
    }
    default:
      return ev;
  }
}

uint32_t pad_buttons() {
  uint32_t out = 0;
  for (GCController* c in [GCController controllers]) {
    GCExtendedGamepad* g = c.extendedGamepad;
    if (!g) continue;
    auto bit = [&](GCControllerButtonInput* b, uint32_t mask) {
      if (b && b.pressed) out |= mask;
    };
    bit(g.dpad.up, 0x0001);
    bit(g.dpad.down, 0x0002);
    bit(g.dpad.left, 0x0004);
    bit(g.dpad.right, 0x0008);
    bit(g.buttonMenu, 0x0010);
    bit(g.buttonOptions, 0x0020);
    bit(g.leftThumbstickButton, 0x0040);
    bit(g.rightThumbstickButton, 0x0080);
    bit(g.leftShoulder, 0x0100);
    bit(g.rightShoulder, 0x0200);
    bit(g.buttonA, 0x1000);
    bit(g.buttonB, 0x2000);
    bit(g.buttonX, 0x4000);
    bit(g.buttonY, 0x8000);
  }
  return out;
}

using SDLIntFn = int (*)(int);
using SDLGetFn = int (*)();

int saved_shown = -1;

void apply_cursor(bool on) {
  auto set_rel = reinterpret_cast<SDLIntFn>(mac::game_symbol("SDL_SetRelativeMouseMode"));
  auto get_rel = reinterpret_cast<SDLGetFn>(mac::game_symbol("SDL_GetRelativeMouseMode"));
  auto show = reinterpret_cast<SDLIntFn>(mac::game_symbol("SDL_ShowCursor"));
  if (on) {
    saved_relative = get_rel ? get_rel() : -1;
    saved_shown = show ? show(-1) : -1;
    if (set_rel) set_rel(0);
    if (show) show(0);
    CGAssociateMouseAndMouseCursorPosition(true);
  } else {
    if (show && saved_shown >= 0) show(saved_shown);
    if (set_rel && saved_relative > 0) set_rel(1);
  }
}

}  // namespace

void install() {
  dispatch_async(dispatch_get_main_queue(), ^{
    if (monitor) return;
    NSEventMask mask = NSEventMaskKeyDown | NSEventMaskKeyUp | NSEventMaskFlagsChanged | NSEventMaskMouseMoved |
                       NSEventMaskLeftMouseDragged | NSEventMaskRightMouseDragged | NSEventMaskOtherMouseDragged |
                       NSEventMaskLeftMouseDown | NSEventMaskLeftMouseUp | NSEventMaskRightMouseDown |
                       NSEventMaskRightMouseUp | NSEventMaskOtherMouseDown | NSEventMaskOtherMouseUp |
                       NSEventMaskScrollWheel;
    monitor = [NSEvent addLocalMonitorForEventsMatchingMask:mask handler:^NSEvent*(NSEvent* ev) { return on_event(ev); }];
    resign_observer = [[NSNotificationCenter defaultCenter] addObserverForName:NSApplicationDidResignActiveNotification
                                                                        object:nil
                                                                         queue:nil
                                                                    usingBlock:^(NSNotification*) { clear_keys(); }];
    LOG("input: event monitor %s", monitor ? "installed" : "failed");
  });
}

void poll(float dt, bool keyboard_captured) {
  hotkeys::process([](int code) { return code >= 0 && code < 256 && keys[code].load(); },
                   hotkeys::pad_wanted() ? pad_buttons() : 0, keyboard_captured, dt);
}

void feed_imgui() {
  std::vector<Event> events;
  {
    std::lock_guard lock(mtx);
    events.swap(queue);
  }
  ImGuiIO& io = ImGui::GetIO();
  for (auto& e : events) {
    switch (e.kind) {
      case Kind::Key: {
        ImGuiKey k = imgui_key(e.code);
        if (k != ImGuiKey_None) io.AddKeyEvent(k, e.down);
        io.AddKeyEvent(ImGuiMod_Shift, keys[kVK_Shift] || keys[kVK_RightShift]);
        io.AddKeyEvent(ImGuiMod_Ctrl, keys[kVK_Control] || keys[kVK_RightControl]);
        io.AddKeyEvent(ImGuiMod_Alt, keys[kVK_Option] || keys[kVK_RightOption]);
        io.AddKeyEvent(ImGuiMod_Super, keys[kVK_Command] || keys[kVK_RightCommand]);
        break;
      }
      case Kind::MousePos: io.AddMousePosEvent(e.x, e.y); break;
      case Kind::MouseButton: io.AddMouseButtonEvent(e.code, e.down); break;
      case Kind::Wheel: io.AddMouseWheelEvent(e.x, e.y); break;
      case Kind::Text: io.AddInputCharactersUTF8(e.text.c_str()); break;
      case Kind::Focus: io.AddFocusEvent(false); break;
    }
  }
}

void set_capture(bool mouse, bool keyboard) {
  capture_mouse = mouse;
  capture_keyboard = keyboard;
}

void set_debug_cursor(bool on) {
  if (on == debug_cursor) return;
  debug_cursor = on;
  dispatch_async(dispatch_get_main_queue(), ^{ apply_cursor(on); });
}

}  // namespace snowmap::input
