#pragma once
#include <windows.h>

namespace snowmap::input {
void poll(HWND window, bool keyboard_captured, float dt);
}
