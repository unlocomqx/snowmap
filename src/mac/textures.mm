#include "textures_metal.h"

#include <chrono>
#include <mutex>
#include <vector>

namespace snowmap::textures {

namespace {

using Clock = std::chrono::steady_clock;

struct Dead {
  id<MTLTexture> tex;
  Clock::time_point when;
};

std::mutex mtx;
id<MTLTexture> map_tex;
uint64_t map_fp;
std::vector<Dead> graveyard;

ImTextureID tex_id(id<MTLTexture> t) { return static_cast<ImTextureID>(reinterpret_cast<intptr_t>((__bridge void*)t)); }

void bury() {
  if (map_tex) graveyard.push_back({map_tex, Clock::now()});
  map_tex = nil;
  map_fp = 0;
}

}  // namespace

void update() {
  std::lock_guard lock(mtx);
  auto now = Clock::now();
  std::erase_if(graveyard, [&](const Dead& d) { return now - d.when > std::chrono::seconds(2); });
}

void use_generated(id<MTLDevice> device, const uint8_t* rgba, uint32_t size, uint64_t fingerprint) {
  MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                               width:size
                                                                              height:size
                                                                           mipmapped:YES];
  d.usage = MTLTextureUsageShaderRead;
  d.storageMode = device.hasUnifiedMemory ? MTLStorageModeShared : MTLStorageModeManaged;
  id<MTLTexture> tex = [device newTextureWithDescriptor:d];
  if (!tex) return;
  [tex replaceRegion:MTLRegionMake2D(0, 0, size, size) mipmapLevel:0 withBytes:rgba bytesPerRow:size * 4];
  id<MTLCommandQueue> queue = [device newCommandQueue];
  id<MTLCommandBuffer> cb = [queue commandBuffer];
  id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
  [blit generateMipmapsForTexture:tex];
  [blit endEncoding];
  [cb commit];
  [cb waitUntilCompleted];
  use_texture(tex, fingerprint);
}

void use_texture(id<MTLTexture> tex, uint64_t fingerprint) {
  std::lock_guard lock(mtx);
  bury();
  map_tex = tex;
  map_fp = fingerprint;
}

std::vector<Info> list() { return {}; }
bool select(int) { return false; }

void unselect() {
  std::lock_guard lock(mtx);
  bury();
}

ImTextureID current(uint64_t* fingerprint) {
  std::lock_guard lock(mtx);
  if (fingerprint) *fingerprint = map_fp;
  return tex_id(map_tex);
}

void shutdown() {
  std::lock_guard lock(mtx);
  bury();
}

}  // namespace snowmap::textures
