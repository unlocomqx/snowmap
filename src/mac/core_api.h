#pragma once

extern "C" {

constexpr int kSnowmapCoreVersion = 1;

struct SnowmapHost {
  int version;
  void* game_lib;
  bool reload;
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
