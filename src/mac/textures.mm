#include "textures_metal.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <vector>

#include "config.h"
#include "log.h"
#include "swizzle.h"

namespace snowmap::textures {

namespace {

using Clock = std::chrono::steady_clock;

struct HashJob {
  std::atomic<bool> done{false};
  std::atomic<bool> ok{false};
  uint64_t value = 0;
};

struct Candidate {
  int num = 0;
  id<MTLTexture> tex = nil;
  uint32_t width = 0, height = 0, mips = 0;
  MTLPixelFormat format = MTLPixelFormatInvalid;
  uint64_t fingerprint = 0;
  bool hashed = false;
  int hash_tries = 0;
  Clock::time_point next_hash;
  std::shared_ptr<HashJob> job;
};

struct Dead {
  id<MTLTexture> tex;
  Clock::time_point when;
};

std::mutex mtx;
std::vector<Candidate> candidates;
Candidate selected;
std::vector<Dead> graveyard;
int next_id = 1;
id<MTLCommandQueue> hash_queue;

mac::Swizzle sw_device{@selector(newTextureWithDescriptor:), nullptr, {}};
mac::Swizzle sw_heap{@selector(newTextureWithDescriptor:), nullptr, {}};
mac::Swizzle sw_heap_offset{@selector(newTextureWithDescriptor:offset:), nullptr, {}};

struct FormatInfo {
  const char* name;
  uint32_t block;
  uint32_t bytes;
};

FormatInfo format_info(MTLPixelFormat f) {
  switch (f) {
    case MTLPixelFormatBC1_RGBA:
    case MTLPixelFormatBC1_RGBA_sRGB: return {"BC1", 4, 8};
    case MTLPixelFormatBC2_RGBA:
    case MTLPixelFormatBC2_RGBA_sRGB: return {"BC2", 4, 16};
    case MTLPixelFormatBC3_RGBA:
    case MTLPixelFormatBC3_RGBA_sRGB: return {"BC3", 4, 16};
    case MTLPixelFormatBC4_RUnorm:
    case MTLPixelFormatBC4_RSnorm: return {"BC4", 4, 8};
    case MTLPixelFormatBC5_RGUnorm:
    case MTLPixelFormatBC5_RGSnorm: return {"BC5", 4, 16};
    case MTLPixelFormatBC6H_RGBFloat:
    case MTLPixelFormatBC6H_RGBUfloat: return {"BC6H", 4, 16};
    case MTLPixelFormatBC7_RGBAUnorm:
    case MTLPixelFormatBC7_RGBAUnorm_sRGB: return {"BC7", 4, 16};
    case MTLPixelFormatRGBA8Unorm:
    case MTLPixelFormatRGBA8Unorm_sRGB: return {"RGBA8", 1, 4};
    case MTLPixelFormatBGRA8Unorm:
    case MTLPixelFormatBGRA8Unorm_sRGB: return {"BGRA8", 1, 4};
    case MTLPixelFormatR8Unorm: return {"R8", 1, 1};
    case MTLPixelFormatRG8Unorm: return {"RG8", 1, 2};
    case MTLPixelFormatRGBA16Float: return {"RGBA16F", 1, 8};
    default: return {"other", 0, 0};
  }
}

ImTextureID tex_id(id<MTLTexture> t) { return static_cast<ImTextureID>(reinterpret_cast<intptr_t>((__bridge void*)t)); }

void bury(Candidate& c) {
  if (c.tex) graveyard.push_back({c.tex, Clock::now()});
  c = {};
}

uint64_t fnv(const uint8_t* p, size_t n, uint64_t h) {
  for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
  return h;
}

bool wanted(MTLTextureDescriptor* d) {
  const auto& c = cfg();
  if (!d || d.textureType != MTLTextureType2D) return false;
  if (d.width != d.height) return false;
  if (d.width < static_cast<NSUInteger>(c.min_capture_size_px) || d.width > static_cast<NSUInteger>(c.max_capture_size_px))
    return false;
  if (d.arrayLength != 1 || d.sampleCount != 1) return false;
  if (!(d.usage & MTLTextureUsageShaderRead)) return false;
  if (d.usage & (MTLTextureUsageRenderTarget | MTLTextureUsageShaderWrite)) return false;
  if (d.storageMode == MTLStorageModeMemoryless) return false;
  return true;
}

void on_create(void* desc_ptr, void* tex_ptr) {
  if (!desc_ptr || !tex_ptr) return;
  MTLTextureDescriptor* d = (__bridge MTLTextureDescriptor*)desc_ptr;
  if (!wanted(d)) return;
  id<MTLTexture> tex = (__bridge id<MTLTexture>)tex_ptr;
  std::lock_guard lock(mtx);
  Candidate cand;
  cand.num = next_id++;
  cand.tex = tex;
  cand.width = static_cast<uint32_t>(d.width);
  cand.height = static_cast<uint32_t>(d.height);
  cand.mips = static_cast<uint32_t>(d.mipmapLevelCount);
  cand.format = d.pixelFormat;
  cand.next_hash = Clock::now() + std::chrono::seconds(3);
  candidates.push_back(cand);
  while (candidates.size() > static_cast<size_t>(std::max(1, cfg().max_candidates))) {
    bury(candidates.front());
    candidates.erase(candidates.begin());
  }
}

void* hk_device_new(void* self, SEL cmd, void* desc) {
  auto orig = sw_device.original<void* (*)(void*, SEL, void*)>(self);
  void* tex = orig ? orig(self, cmd, desc) : nullptr;
  on_create(desc, tex);
  return tex;
}

void* hk_heap_new(void* self, SEL cmd, void* desc) {
  auto orig = sw_heap.original<void* (*)(void*, SEL, void*)>(self);
  void* tex = orig ? orig(self, cmd, desc) : nullptr;
  on_create(desc, tex);
  return tex;
}

void* hk_heap_new_offset(void* self, SEL cmd, void* desc, NSUInteger offset) {
  auto orig = sw_heap_offset.original<void* (*)(void*, SEL, void*, NSUInteger)>(self);
  void* tex = orig ? orig(self, cmd, desc, offset) : nullptr;
  on_create(desc, tex);
  return tex;
}

bool start_hash(id<MTLDevice> device, Candidate& c) {
  FormatInfo fi = format_info(c.format);
  if (!fi.bytes) return false;
  uint32_t mip = 0;
  while (mip + 1 < c.mips && std::max(c.width >> (mip + 1), c.height >> (mip + 1)) >= 64) ++mip;
  uint32_t w = std::max(c.width >> mip, 1u), h = std::max(c.height >> mip, 1u);
  if (w > 1024 || h > 1024 || w < fi.block || h < fi.block) return false;
  uint32_t cols = (w + fi.block - 1) / fi.block, rows = (h + fi.block - 1) / fi.block;
  NSUInteger row_bytes = static_cast<NSUInteger>(cols) * fi.bytes;
  NSUInteger total = row_bytes * rows;

  if (!hash_queue) hash_queue = [device newCommandQueue];
  if (!hash_queue) return false;
  id<MTLBuffer> buf = [device newBufferWithLength:total options:MTLResourceStorageModeShared];
  id<MTLCommandBuffer> cb = [hash_queue commandBuffer];
  id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
  if (!buf || !cb || !blit) return false;
  [blit copyFromTexture:c.tex
                   sourceSlice:0
                   sourceLevel:mip
                  sourceOrigin:MTLOriginMake(0, 0, 0)
                    sourceSize:MTLSizeMake(w, h, 1)
                      toBuffer:buf
             destinationOffset:0
        destinationBytesPerRow:row_bytes
      destinationBytesPerImage:total];
  [blit endEncoding];

  auto job = std::make_shared<HashJob>();
  uint32_t width = c.width, height = c.height;
  uint64_t fmt = c.format;
  [cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
    if (done.status == MTLCommandBufferStatusCompleted) {
      auto bytes = static_cast<const uint8_t*>(buf.contents);
      bool all_zero = std::all_of(bytes, bytes + total, [](uint8_t b) { return b == 0; });
      if (!all_zero) {
        uint64_t hv = 1469598103934665603ull;
        hv = fnv(reinterpret_cast<const uint8_t*>(&width), sizeof width, hv);
        hv = fnv(reinterpret_cast<const uint8_t*>(&height), sizeof height, hv);
        hv = fnv(reinterpret_cast<const uint8_t*>(&fmt), sizeof fmt, hv);
        job->value = fnv(bytes, total, hv);
        job->ok = true;
      }
    }
    job->done = true;
  }];
  [cb commit];
  c.job = job;
  return true;
}

void prepare(id<MTLDevice> device, Candidate& c, Clock::time_point now) {
  if (!c.tex || c.hashed) return;
  if (c.job) {
    if (!c.job->done) return;
    c.hashed = c.job->ok;
    c.fingerprint = c.job->value;
    c.job.reset();
    c.next_hash = now + std::chrono::seconds(5);
    return;
  }
  if (c.hash_tries < 10 && now >= c.next_hash) {
    ++c.hash_tries;
    if (!start_hash(device, c)) c.hash_tries = 10;
  }
}

void ensure_calibration(const Candidate& c) {
  MapCalibration cal;
  if (!c.hashed || find_calibration(c.fingerprint, cal)) return;
  set_calibration(c.fingerprint, cal);
  save_calibrations();
}

}  // namespace

bool install_hooks(id<MTLDevice> device) {
  sw_device.hook = reinterpret_cast<IMP>(hk_device_new);
  sw_heap.hook = reinterpret_cast<IMP>(hk_heap_new);
  sw_heap_offset.hook = reinterpret_cast<IMP>(hk_heap_new_offset);
  bool ok = sw_device.install(object_getClass(device));
  MTLHeapDescriptor* hd = [MTLHeapDescriptor new];
  hd.size = 1 << 16;
  hd.storageMode = MTLStorageModePrivate;
  id<MTLHeap> heap = [device newHeapWithDescriptor:hd];
  if (heap) {
    sw_heap.install(object_getClass(heap));
    sw_heap_offset.install(object_getClass(heap));
  }
  LOG("textures: hooks device=%d heap=%d", ok, heap != nil);
  return ok;
}

void update(id<MTLDevice> device) {
  std::lock_guard lock(mtx);
  auto now = Clock::now();
  std::erase_if(graveyard, [&](const Dead& d) { return now - d.when > std::chrono::seconds(2); });
  for (auto& c : candidates) prepare(device, c, now);
  bool was_hashed = selected.hashed;
  prepare(device, selected, now);
  if (!was_hashed && selected.hashed) ensure_calibration(selected);

  for (auto it = candidates.begin(); it != candidates.end(); ++it) {
    MapCalibration cal;
    if (!it->hashed || !find_calibration(it->fingerprint, cal)) continue;
    if (selected.tex && selected.fingerprint == it->fingerprint) break;
    LOG("textures: auto-selected known map %016llx", static_cast<unsigned long long>(it->fingerprint));
    bury(selected);
    selected = *it;
    candidates.erase(it);
    break;
  }
}

std::vector<Info> list() {
  std::lock_guard lock(mtx);
  std::vector<Info> out;
  MapCalibration cal;
  for (auto it = candidates.rbegin(); it != candidates.rend(); ++it)
    out.push_back({it->num, tex_id(it->tex), it->width, it->height, it->mips, format_info(it->format).name, it->fingerprint,
                   it->hashed, it->hashed && find_calibration(it->fingerprint, cal)});
  return out;
}

bool select(int num) {
  std::lock_guard lock(mtx);
  auto it = std::find_if(candidates.begin(), candidates.end(), [&](const Candidate& c) { return c.num == num; });
  if (it == candidates.end()) return false;
  bury(selected);
  selected = *it;
  candidates.erase(it);
  ensure_calibration(selected);
  LOG("textures: selected %ux%u fp=%016llx", selected.width, selected.height,
      static_cast<unsigned long long>(selected.fingerprint));
  return true;
}

void unselect() {
  std::lock_guard lock(mtx);
  bury(selected);
}

ImTextureID current(uint64_t* fingerprint) {
  std::lock_guard lock(mtx);
  if (fingerprint) *fingerprint = selected.fingerprint;
  return tex_id(selected.tex);
}

void shutdown() {
  std::lock_guard lock(mtx);
  for (auto& c : candidates) bury(c);
  candidates.clear();
  bury(selected);
}

}  // namespace snowmap::textures
