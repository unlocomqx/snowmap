#pragma once
#include <cstdint>
#include <functional>

namespace snowmap::hotkeys {
void process(const std::function<bool(int)>& key_down, uint32_t pad_buttons, bool keyboard_captured, float dt);
bool pad_wanted();
}
