#pragma once
#include <cstddef>

extern "C" {

constexpr int kSnowmapCoreVersion = 2;

struct SnowmapHost {
  int version;
  void* game_lib;
  bool reload;
  void (*stash_put)(const char* key, const void* data, size_t size);
  const void* (*stash_get)(const char* key, size_t* size);
};

struct SnowmapCore {
  int version;
  bool (*render)(void* command_buffer, void* drawable);
  void* (*on_event)(void* event);
  void (*on_resign)();
  void (*shutdown)();
};

using SnowmapCoreInit = const SnowmapCore* (*)(const SnowmapHost*);
}
