#pragma once

namespace snowmap::mac {
void* game_library();
void* game_symbol(const char* name);
void set_game_library(void* handle);
}  // namespace snowmap::mac
