#import <AppKit/AppKit.h>
#include <dlfcn.h>

#include <cstdlib>
#include <filesystem>

#include "config.h"
#include "core_api.h"
#include "input.h"
#include "log.h"
#include "overlay_metal.h"
#include "platform.h"
#include "terrain.h"
#include "textures.h"
#include "tracker.h"

namespace snowmap::mac {

namespace {
void* lib;
SnowmapHost host_api;
}

void* game_library() { return lib; }
void* game_symbol(const char* name) { return lib ? dlsym(lib, name) : nullptr; }
void set_game_library(void* handle) { lib = handle; }

void stash_put(const char* key, const std::string& data) {
  if (host_api.stash_put) host_api.stash_put(key, data.data(), data.size());
}

bool stash_get(const char* key, std::string& out) {
  size_t size = 0;
  const void* p = host_api.stash_get ? host_api.stash_get(key, &size) : nullptr;
  if (!p) return false;
  out.assign(static_cast<const char*>(p), size);
  return true;
}

void set_host(const SnowmapHost& h) { host_api = h; }

}  // namespace snowmap::mac

namespace {

std::filesystem::path data_dir() {
  const char* home = getenv("HOME");
  return std::filesystem::path(home ? home : "/tmp") / "Library" / "Application Support" / "SnowMap";
}

bool render(void* cb, void* drawable) {
  @autoreleasepool {
    return snowmap::overlay::render((__bridge id<MTLCommandBuffer>)cb, (__bridge id<CAMetalDrawable>)drawable);
  }
}

void* on_event(void* ev) { return (__bridge void*)snowmap::input::on_event((__bridge NSEvent*)ev); }

void on_resign() { snowmap::input::clear_keys(); }

void shutdown() {
  LOG("core: shutdown");
  snowmap::overlay::shutdown();
  snowmap::terrain::shutdown();
  snowmap::textures::shutdown();
  snowmap::input::shutdown();
  snowmap::log::close();
}

const SnowmapCore api{kSnowmapCoreVersion, render, on_event, on_resign, shutdown};

}  // namespace

extern "C" __attribute__((visibility("default"))) const SnowmapCore* snowmap_core_init(const SnowmapHost* host) {
  if (!host || host->version != kSnowmapCoreVersion) return nullptr;
  snowmap::mac::set_host(*host);
  snowmap::mac::set_game_library(host->game_lib);
  @autoreleasepool {
    auto dir = data_dir();
    snowmap::set_data_dir(dir);
    snowmap::log::init(dir / "snowmap.log", true);
    LOG("core: loaded%s", host->reload ? " (hot reload)" : "");
    snowmap::load_config();
    snowmap::tracker::start();
  }
  return &api;
}
