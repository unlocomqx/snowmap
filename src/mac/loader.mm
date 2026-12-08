#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#include <dlfcn.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <string>

#include "core_api.h"
#include "log.h"
#include "swizzle.h"

namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using MainFn = int (*)(int, char**, char**, char**);

void* game_lib;
fs::path core_path;
int load_count;
fs::file_time_type loaded_time, pending_time;
uintmax_t loaded_size, pending_size;
Clock::time_point next_check;

std::recursive_mutex frame_mtx;
std::shared_mutex core_mtx;
const SnowmapCore* core;
std::map<std::string, std::string> stash;

id<MTLCommandQueue> game_queue;
id<MTLCommandQueue> own_queue;
char presented_key;
std::once_flag input_once;
id monitor;
id resign_observer;

snowmap::mac::Swizzle sw_cb_present{@selector(presentDrawable:), nullptr, {}};
snowmap::mac::Swizzle sw_cb_present_at{@selector(presentDrawable:atTime:), nullptr, {}};
snowmap::mac::Swizzle sw_cb_present_after{@selector(presentDrawable:afterMinimumDuration:), nullptr, {}};
snowmap::mac::Swizzle sw_cb_commit{@selector(commit), nullptr, {}};
snowmap::mac::Swizzle sw_dr_present{@selector(present), nullptr, {}};
snowmap::mac::Swizzle sw_dr_present_at{@selector(presentAtTime:), nullptr, {}};
snowmap::mac::Swizzle sw_dr_present_after{@selector(presentAfterMinimumDuration:), nullptr, {}};

fs::path self_dir() {
  Dl_info info{};
  dladdr(reinterpret_cast<void*>(&self_dir), &info);
  return fs::path(info.dli_fname ? info.dli_fname : "").parent_path();
}

fs::path data_dir() {
  const char* home = getenv("HOME");
  return fs::path(home ? home : "/tmp") / "Library" / "Application Support" / "SnowMap";
}

bool file_stamp(fs::file_time_type& t, uintmax_t& size) {
  std::error_code ec;
  t = fs::last_write_time(core_path, ec);
  if (ec) return false;
  size = fs::file_size(core_path, ec);
  return !ec;
}

void stash_put(const char* key, const void* data, size_t size) {
  stash[key].assign(static_cast<const char*>(data), size);
}

const void* stash_get(const char* key, size_t* size) {
  auto it = stash.find(key);
  if (it == stash.end()) return nullptr;
  if (size) *size = it->second.size();
  return it->second.data();
}

void load_core(bool reload) {
  if (!file_stamp(loaded_time, loaded_size)) {
    LOG("loader: core not found at %s", core_path.c_str());
    return;
  }
  const char* tmp = getenv("TMPDIR");
  fs::path copy = fs::path(tmp ? tmp : "/tmp") /
                  ("snowmap_core_" + std::to_string(getpid()) + "_" + std::to_string(++load_count) + ".dylib");
  std::error_code ec;
  fs::copy_file(core_path, copy, fs::copy_options::overwrite_existing, ec);
  if (ec) {
    LOG("loader: copy failed: %s", ec.message().c_str());
    return;
  }
  void* handle = dlopen(copy.c_str(), RTLD_NOW | RTLD_LOCAL);
  fs::remove(copy, ec);
  if (!handle) {
    LOG("loader: dlopen failed: %s", dlerror());
    return;
  }
  auto init = reinterpret_cast<SnowmapCoreInit>(dlsym(handle, "snowmap_core_init"));
  if (!init) {
    LOG("loader: snowmap_core_init missing");
    return;
  }
  if (core) core->shutdown();
  core = nullptr;
  SnowmapHost host{kSnowmapCoreVersion, game_lib, reload, stash_put, stash_get};
  const SnowmapCore* c = init(&host);
  if (!c || c->version != kSnowmapCoreVersion) {
    LOG("loader: core init failed");
    return;
  }
  core = c;
  LOG("loader: core %s (#%d)", reload ? "reloaded" : "loaded", load_count);
}

void check_reload() {
  auto now = Clock::now();
  if (now < next_check) return;
  next_check = now + std::chrono::seconds(1);
  fs::file_time_type t;
  uintmax_t size;
  if (!file_stamp(t, size)) return;
  if (t == loaded_time && size == loaded_size) return;
  if (t != pending_time || size != pending_size) {
    pending_time = t;
    pending_size = size;
    return;
  }
  std::unique_lock lock(core_mtx);
  load_core(true);
}

void install_input() {
  dispatch_async(dispatch_get_main_queue(), ^{
    NSEventMask mask = NSEventMaskKeyDown | NSEventMaskKeyUp | NSEventMaskFlagsChanged | NSEventMaskMouseMoved |
                       NSEventMaskLeftMouseDragged | NSEventMaskRightMouseDragged | NSEventMaskOtherMouseDragged |
                       NSEventMaskLeftMouseDown | NSEventMaskLeftMouseUp | NSEventMaskRightMouseDown |
                       NSEventMaskRightMouseUp | NSEventMaskOtherMouseDown | NSEventMaskOtherMouseUp |
                       NSEventMaskScrollWheel;
    monitor = [NSEvent addLocalMonitorForEventsMatchingMask:mask
                                                    handler:^NSEvent*(NSEvent* ev) {
                                                      std::shared_lock lock(core_mtx, std::try_to_lock);
                                                      if (!lock.owns_lock() || !core) return ev;
                                                      return (__bridge NSEvent*)core->on_event((__bridge void*)ev);
                                                    }];
    resign_observer = [[NSNotificationCenter defaultCenter] addObserverForName:NSApplicationDidResignActiveNotification
                                                                        object:nil
                                                                         queue:nil
                                                                    usingBlock:^(NSNotification*) {
                                                                      std::shared_lock lock(core_mtx);
                                                                      if (core) core->on_resign();
                                                                    }];
    LOG("loader: event monitor %s", monitor ? "installed" : "failed");
  });
}

bool render(void* cb, void* drawable) {
  std::lock_guard lock(frame_mtx);
  std::call_once(input_once, install_input);
  check_reload();
  std::shared_lock core_lock(core_mtx);
  return core && core->render(cb, drawable);
}

void render_into_game_buffer(void* cb, void* drawable_ptr) {
  @autoreleasepool {
    id drawable = (__bridge id)drawable_ptr;
    if (![drawable conformsToProtocol:@protocol(CAMetalDrawable)]) return;
    if (render(cb, drawable_ptr))
      objc_setAssociatedObject(drawable, &presented_key, @YES, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
  }
}

void render_standalone(void* drawable_ptr) {
  @autoreleasepool {
    id<CAMetalDrawable> drawable = (__bridge id<CAMetalDrawable>)drawable_ptr;
    if (objc_getAssociatedObject(drawable, &presented_key)) {
      objc_setAssociatedObject(drawable, &presented_key, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
      return;
    }
    id<MTLCommandQueue> queue = game_queue;
    if (!queue) {
      id<MTLDevice> dev = drawable.layer.device;
      if (!dev) return;
      if (!own_queue) own_queue = [dev newCommandQueue];
      queue = own_queue;
    }
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    if (!cb) return;
    render((__bridge void*)cb, drawable_ptr);
    [cb commit];
    [cb waitUntilScheduled];
  }
}

void hook_command_buffer_class(Class cls);

void hk_cb_present(void* self, SEL cmd, void* drawable) {
  render_into_game_buffer(self, drawable);
  if (auto orig = sw_cb_present.original<void (*)(void*, SEL, void*)>(self)) orig(self, cmd, drawable);
}

void hk_cb_present_at(void* self, SEL cmd, void* drawable, double t) {
  render_into_game_buffer(self, drawable);
  if (auto orig = sw_cb_present_at.original<void (*)(void*, SEL, void*, double)>(self)) orig(self, cmd, drawable, t);
}

void hk_cb_present_after(void* self, SEL cmd, void* drawable, double d) {
  render_into_game_buffer(self, drawable);
  if (auto orig = sw_cb_present_after.original<void (*)(void*, SEL, void*, double)>(self)) orig(self, cmd, drawable, d);
}

void hk_cb_commit(void* self, SEL cmd) {
  if (!game_queue) {
    id<MTLCommandBuffer> cb = (__bridge id<MTLCommandBuffer>)self;
    std::lock_guard lock(frame_mtx);
    if (!game_queue && cb.commandQueue != own_queue) {
      game_queue = cb.commandQueue;
      hook_command_buffer_class(object_getClass(cb));
      LOG("loader: game queue %p (%s)", self, class_getName(object_getClass(cb)));
    }
  }
  if (auto orig = sw_cb_commit.original<void (*)(void*, SEL)>(self)) orig(self, cmd);
}

void hk_dr_present(void* self, SEL cmd) {
  render_standalone(self);
  if (auto orig = sw_dr_present.original<void (*)(void*, SEL)>(self)) orig(self, cmd);
}

void hk_dr_present_at(void* self, SEL cmd, double t) {
  render_standalone(self);
  if (auto orig = sw_dr_present_at.original<void (*)(void*, SEL, double)>(self)) orig(self, cmd, t);
}

void hk_dr_present_after(void* self, SEL cmd, double d) {
  render_standalone(self);
  if (auto orig = sw_dr_present_after.original<void (*)(void*, SEL, double)>(self)) orig(self, cmd, d);
}

void hook_command_buffer_class(Class cls) {
  sw_cb_present.install(cls);
  sw_cb_present_at.install(cls);
  sw_cb_present_after.install(cls);
  sw_cb_commit.install(cls);
}

bool install_hooks() {
  sw_cb_present.hook = reinterpret_cast<IMP>(hk_cb_present);
  sw_cb_present_at.hook = reinterpret_cast<IMP>(hk_cb_present_at);
  sw_cb_present_after.hook = reinterpret_cast<IMP>(hk_cb_present_after);
  sw_cb_commit.hook = reinterpret_cast<IMP>(hk_cb_commit);
  sw_dr_present.hook = reinterpret_cast<IMP>(hk_dr_present);
  sw_dr_present_at.hook = reinterpret_cast<IMP>(hk_dr_present_at);
  sw_dr_present_after.hook = reinterpret_cast<IMP>(hk_dr_present_after);

  id<MTLDevice> device = MTLCreateSystemDefaultDevice();
  if (!device) {
    LOG("loader: no Metal device");
    return false;
  }
  id<MTLCommandQueue> queue = [device newCommandQueue];
  id<MTLCommandBuffer> cb = [queue commandBuffer];
  if (!cb) {
    LOG("loader: dummy command buffer failed");
    return false;
  }
  Class cb_cls = object_getClass(cb);
  hook_command_buffer_class(cb_cls);

  CAMetalLayer* layer = [CAMetalLayer layer];
  layer.device = device;
  layer.drawableSize = CGSizeMake(16, 16);
  id<CAMetalDrawable> drawable = [layer nextDrawable];
  Class dr_cls = drawable ? object_getClass(drawable) : nil;
  if (dr_cls) {
    sw_dr_present.install(dr_cls);
    sw_dr_present_at.install(dr_cls);
    sw_dr_present_after.install(dr_cls);
  }
  LOG("loader: hooks installed (cb=%s drawable=%s)", class_getName(cb_cls), dr_cls ? class_getName(dr_cls) : "none");
  return true;
}

void start_mod() {
  std::error_code ec;
  auto dir = data_dir();
  fs::create_directories(dir, ec);
  auto log_path = dir / "snowmap.log";
  if (FILE* f = fopen(log_path.c_str(), "w")) fclose(f);
  snowmap::log::init(log_path, true);
  LOG("SnowMap loaded (macOS)");
  core_path = self_dir() / "snowmap_core.dylib";
  {
    std::unique_lock lock(core_mtx);
    load_core(false);
  }
  if (!install_hooks()) LOG("loader: hook install failed; minimap disabled");
}

}  // namespace

extern "C" __attribute__((visibility("default"))) int snowmap_main(int argc, char** argv, char** envp, char** apple) __asm__("_main");

extern "C" int snowmap_main(int argc, char** argv, char** envp, char** apple) {
  auto orig = self_dir() / "lib_MR2_SpinTires_orig.dylib";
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
  game_lib = handle;
  @autoreleasepool {
    start_mod();
  }
  return real_main(argc, argv, envp, apple);
}
