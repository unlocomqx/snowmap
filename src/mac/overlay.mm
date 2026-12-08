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
#include "overlay_metal.h"
#include "terrain.h"
#include "textures_metal.h"

namespace snowmap::overlay {

namespace {

using Clock = std::chrono::steady_clock;

std::mutex frame_mtx;
std::atomic<bool> show_debug;
bool imgui_ready, imgui_failed;
id<MTLDevice> imgui_device;
Clock::time_point last_frame;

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
  last_frame = Clock::now();
  LOG("overlay: ImGui ready (%s)", device.name.UTF8String);
  return true;
}

}  // namespace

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

void shutdown() {
  std::lock_guard lock(frame_mtx);
  if (imgui_ready) {
    ImGui_ImplMetal_Shutdown();
    ImGui::DestroyContext();
  }
  imgui_ready = imgui_failed = false;
  imgui_device = nil;
}

bool debug_visible() { return show_debug; }
void set_debug_visible(bool v) { show_debug = v; }

}  // namespace snowmap::overlay
