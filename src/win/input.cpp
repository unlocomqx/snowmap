#include "input.h"

#include <xinput.h>

#include "hotkeys.h"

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

}  // namespace

void poll(HWND window, bool keyboard_captured, float dt) {
  if (GetForegroundWindow() != window) return;
  hotkeys::process([](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }, hotkeys::pad_wanted() ? pad_buttons() : 0,
                   keyboard_captured, dt);
}

}  // namespace snowmap::input
