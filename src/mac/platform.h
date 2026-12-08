#pragma once
#include <string>

namespace snowmap::mac {
void* game_library();
void* game_symbol(const char* name);
void set_game_library(void* handle);
void stash_put(const char* key, const std::string& data);
bool stash_get(const char* key, std::string& out);
}  // namespace snowmap::mac
