#import <Foundation/Foundation.h>
#include <dlfcn.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "config.h"
#include "log.h"
#include "overlay.h"
#include "platform.h"
#include "tracker.h"

namespace snowmap::mac {

namespace {
void* lib;
}

void* game_library() { return lib; }
void* game_symbol(const char* name) { return lib ? dlsym(lib, name) : nullptr; }

}  // namespace snowmap::mac

namespace {

using MainFn = int (*)(int, char**, char**, char**);

std::filesystem::path self_dir() {
  Dl_info info{};
  dladdr(reinterpret_cast<void*>(&self_dir), &info);
  return std::filesystem::path(info.dli_fname ? info.dli_fname : "").parent_path();
}

std::filesystem::path data_dir() {
  const char* home = getenv("HOME");
  return std::filesystem::path(home ? home : "/tmp") / "Library" / "Application Support" / "SnowMap";
}

void start_mod() {
  std::error_code ec;
  auto dir = data_dir();
  std::filesystem::create_directories(dir, ec);
  snowmap::set_data_dir(dir);
  snowmap::log::init(dir / "snowmap.log");
  LOG("SnowMap loaded (macOS)");
  snowmap::load_config();
  snowmap::tracker::start();
  if (!snowmap::overlay::install()) LOG("overlay install failed; minimap disabled");
}

}  // namespace

extern "C" __attribute__((visibility("default"))) int snowmap_main(int argc, char** argv, char** envp, char** apple) __asm__("_main");

extern "C" int snowmap_main(int argc, char** argv, char** envp, char** apple) {
  auto orig = self_dir() / "lib_MR2_SpinTires_orig.dylib";
  snowmap::mac::lib = nullptr;
  void* handle = dlopen(orig.c_str(), RTLD_NOW | RTLD_GLOBAL);
  if (!handle) {
    fprintf(stderr, "SnowMap: cannot load %s: %s\n", orig.c_str(), dlerror());
    return 1;
  }
  auto real_main = reinterpret_cast<MainFn>(dlsym(handle, "main"));
  if (!real_main) {
    fprintf(stderr, "SnowMap: original main not found\n");
    return 1;
  }
  snowmap::mac::lib = handle;
  @autoreleasepool {
    start_mod();
  }
  return real_main(argc, argv, envp, apple);
}
