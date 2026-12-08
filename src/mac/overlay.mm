#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include <atomic>
#include <chrono>
#include <mutex>

#include "debug_ui.h"
#include "imgui.h"
#include "imgui_impl_metal.h"
#include "input.h"
#include "log.h"
#include "minimap.h"
#include "overlay.h"
#include "swizzle.h"
#include "terrain.h"
#include "textures_metal.h"

namespace snowmap::overlay {

namespace {

using Clock = std::chrono::steady_clock;

std::recursive_mutex frame_mtx;
std::atomic<bool> show_debug;
bool imgui_ready, imgui_failed;
id<MTLDevice> imgui_device;
id<MTLCommandQueue> game_queue;
id<MTLCommandQueue> own_queue;
Clock::time_point last_frame;
char presented_key;

mac::Swizzle sw_cb_present{@selector(presentDrawable:), nullptr, {}};
mac::Swizzle sw_cb_present_at{@selector(presentDrawable:atTime:), nullptr, {}};
mac::Swizzle sw_cb_present_after{@selector(presentDrawable:afterMinimumDuration:), nullptr, {}};
mac::Swizzle sw_cb_commit{@selector(commit), nullptr, {}};
mac::Swizzle sw_dr_present{@selector(present), nullptr, {}};
mac::Swizzle sw_dr_present_at{@selector(presentAtTime:), nullptr, {}};
mac::Swizzle sw_dr_present_after{@selector(presentAfterMinimumDuration:), nullptr, {}};

void hook_command_buffer_class(Class cls);

bool init_imgui(id<MTLDevice> device) {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.BackendPlatformName = "snowmap_macos";
  if (!ImGui_ImplMetal_Init(device)) {
    LOG("overlay: ImGui Metal init failed");
    ImGui::DestroyContext();
    return false;
  }
  imgui_device = device;
  input::install();
  last_frame = Clock::now();
  LOG("overlay: ImGui ready (%s)", device.name.UTF8String);
  return true;
}

bool render(id<MTLCommandBuffer> cb, id<CAMetalDrawable> drawable) {
  if (!cb || !drawable) return false;
  id<MTLTexture> target = drawable.texture;
  if (!target) return false;
  std::lock_guard lock(frame_mtx);
  if (!imgui_ready && !imgui_failed) {
    imgui_ready = init_imgui(cb.device);
    imgui_failed = !imgui_ready;
  }
  if (!imgui_ready || cb.device != imgui_device) return false;

  ImGuiIO& io = ImGui::GetIO();
  auto now = Clock::now();
  float dt = std::chrono::duration<float>(now - last_frame).count();
  last_frame = now;
  io.DeltaTime = dt > 0.0f && dt < 1.0f ? dt : 1.0f / 60.0f;

  CAMetalLayer* layer = drawable.layer;
  float scale = layer ? static_cast<float>(layer.contentsScale) : 1.0f;
  if (scale <= 0.0f) scale = 1.0f;
  io.DisplaySize = ImVec2(static_cast<float>(target.width) / scale, static_cast<float>(target.height) / scale);
  io.DisplayFramebufferScale = ImVec2(scale, scale);

  bool dbg = show_debug;
  terrain::update(imgui_device);
  textures::update();
  input::feed_imgui();
  input::poll(io.DeltaTime, dbg && io.WantCaptureKeyboard);
  dbg = show_debug;
  input::set_debug_cursor(dbg);
  io.MouseDrawCursor = dbg;

  MTLRenderPassDescriptor* rpd = [MTLRenderPassDescriptor renderPassDescriptor];
  rpd.colorAttachments[0].texture = target;
  rpd.colorAttachments[0].loadAction = MTLLoadActionLoad;
  rpd.colorAttachments[0].storeAction = MTLStoreActionStore;

  ImGui_ImplMetal_NewFrame(rpd);
  ImGui::NewFrame();
  minimap::draw();
  if (dbg) debug_ui::draw();
  ImGui::Render();
  input::set_capture(dbg && io.WantCaptureMouse, dbg && io.WantCaptureKeyboard);

  ImDrawData* dd = ImGui::GetDrawData();
  if (!dd || dd->CmdListsCount == 0) return true;
  id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rpd];
  if (!enc) return false;
  [enc pushDebugGroup:@"SnowMap"];
  ImGui_ImplMetal_RenderDrawData(dd, cb, enc);
  [enc popDebugGroup];
  [enc endEncoding];
  return true;
}

void render_into_game_buffer(void* cb_ptr, void* drawable_ptr) {
  @autoreleasepool {
    id<MTLCommandBuffer> cb = (__bridge id<MTLCommandBuffer>)cb_ptr;
    id drawable = (__bridge id)drawable_ptr;
    if (![drawable conformsToProtocol:@protocol(CAMetalDrawable)]) return;
    if (render(cb, (id<CAMetalDrawable>)drawable))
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
    render(cb, drawable);
    [cb commit];
    [cb waitUntilScheduled];
  }
}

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
      LOG("overlay: game queue %p (%s)", self, class_getName(object_getClass(cb)));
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

}  // namespace

bool install() {
  @autoreleasepool {
    sw_cb_present.hook = reinterpret_cast<IMP>(hk_cb_present);
    sw_cb_present_at.hook = reinterpret_cast<IMP>(hk_cb_present_at);
    sw_cb_present_after.hook = reinterpret_cast<IMP>(hk_cb_present_after);
    sw_cb_commit.hook = reinterpret_cast<IMP>(hk_cb_commit);
    sw_dr_present.hook = reinterpret_cast<IMP>(hk_dr_present);
    sw_dr_present_at.hook = reinterpret_cast<IMP>(hk_dr_present_at);
    sw_dr_present_after.hook = reinterpret_cast<IMP>(hk_dr_present_after);

    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device) {
      LOG("overlay: no Metal device");
      return false;
    }
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    if (!cb) {
      LOG("overlay: dummy command buffer failed");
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
    LOG("overlay: hooks installed (cb=%s drawable=%s)", class_getName(cb_cls), dr_cls ? class_getName(dr_cls) : "none");
    return true;
  }
}

void uninstall() {}

bool debug_visible() { return show_debug; }
void set_debug_visible(bool v) { show_debug = v; }

}  // namespace snowmap::overlay
