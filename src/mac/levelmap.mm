#include "levelmap.h"

#import <Foundation/Foundation.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <vector>

#include "log.h"

namespace snowmap::levelmap {

namespace {

constexpr uint32_t kPctHeader = 0x48;
constexpr uint32_t kPctR16 = 0x37;
constexpr uint32_t kPctBC7 = 0x34;

struct File {
  int fd = -1;
  explicit File(const std::filesystem::path& p) : fd(open(p.c_str(), O_RDONLY)) {}
  ~File() {
    if (fd >= 0) close(fd);
  }
  bool read(uint64_t off, void* dst, size_t n) const { return fd >= 0 && pread(fd, dst, n, static_cast<off_t>(off)) == static_cast<ssize_t>(n); }
};

template <class T>
T get(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

struct Entry {
  uint64_t offset = 0, size = 0;
};

bool find_entries(const File& f, const std::vector<std::string>& suffixes, std::vector<Entry>& out) {
  out.assign(suffixes.size(), Entry{});
  struct stat st;
  if (fstat(f.fd, &st) != 0 || st.st_size < 22) return false;
  size_t tail = static_cast<size_t>(std::min<off_t>(st.st_size, 65557));
  std::vector<uint8_t> buf(tail);
  if (!f.read(st.st_size - tail, buf.data(), tail)) return false;
  ptrdiff_t eocd = -1;
  for (ptrdiff_t i = static_cast<ptrdiff_t>(tail) - 22; i >= 0; --i)
    if (get<uint32_t>(&buf[i]) == 0x06054b50) {
      eocd = i;
      break;
    }
  if (eocd < 0) return false;
  uint32_t cd_size = get<uint32_t>(&buf[eocd + 12]), cd_off = get<uint32_t>(&buf[eocd + 16]);
  if (cd_off == 0xffffffff || cd_size > (64u << 20)) return false;
  std::vector<uint8_t> cd(cd_size);
  if (!f.read(cd_off, cd.data(), cd_size)) return false;
  for (size_t p = 0; p + 46 <= cd.size();) {
    if (get<uint32_t>(&cd[p]) != 0x02014b50) break;
    uint16_t method = get<uint16_t>(&cd[p + 10]);
    uint32_t size = get<uint32_t>(&cd[p + 24]);
    uint16_t nlen = get<uint16_t>(&cd[p + 28]), xlen = get<uint16_t>(&cd[p + 30]), clen = get<uint16_t>(&cd[p + 32]);
    uint32_t local = get<uint32_t>(&cd[p + 42]);
    if (p + 46 + nlen > cd.size()) break;
    std::string name(reinterpret_cast<const char*>(&cd[p + 46]), nlen);
    for (size_t i = 0; i < suffixes.size(); ++i) {
      const auto& sfx = suffixes[i];
      if (method != 0 || name.size() < sfx.size() || name.compare(name.size() - sfx.size(), sfx.size(), sfx) != 0) continue;
      uint8_t lh[30];
      if (f.read(local, lh, sizeof lh) && get<uint32_t>(lh) == 0x04034b50)
        out[i] = Entry{local + 30ull + get<uint16_t>(&lh[26]) + get<uint16_t>(&lh[28]), size};
    }
    p += 46 + nlen + xlen + clen;
  }
  return out[0].size && out[1].size;
}

bool pct_info(const File& f, const Entry& e, uint32_t& w, uint32_t& h, uint32_t& fmt) {
  uint8_t hdr[kPctHeader];
  if (e.size < kPctHeader || !f.read(e.offset, hdr, sizeof hdr) || std::memcmp(&hdr[6], "TCIP", 4) != 0) return false;
  w = get<uint32_t>(&hdr[0x10]);
  h = get<uint32_t>(&hdr[0x14]);
  fmt = get<uint32_t>(&hdr[0x26]);
  return w >= 16 && h >= 16 && w <= 16384 && h <= 16384;
}

float match(const File& f, const Entry& e, const uint8_t* nav, uint32_t nw, uint32_t nh) {
  uint32_t w, h, fmt;
  if (!pct_info(f, e, w, h, fmt) || fmt != kPctR16 || e.size < kPctHeader + uint64_t(w) * h * 2) return -1;
  constexpr int G = 32;
  double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
  for (int gy = 0; gy < G; ++gy) {
    for (int gx = 0; gx < G; ++gx) {
      float u = (gx + 0.5f) / G, v = (gy + 0.5f) / G;
      uint16_t a;
      if (!f.read(e.offset + kPctHeader + (uint64_t(v * h) * w + uint64_t(u * w)) * 2, &a, 2)) return -1;
      double b = nav[uint32_t(v * nh) * nw + uint32_t(u * nw)];
      sa += a, sb += b, saa += double(a) * a, sbb += b * b, sab += a * b;
    }
  }
  const double n = G * G;
  double cov = sab - sa * sb / n, va = saa - sa * sa / n, vb = sbb - sb * sb / n;
  return va > 0 && vb > 0 ? static_cast<float>(cov / std::sqrt(va * vb)) : -1;
}

void min_max_1d(const std::vector<float>& in, std::vector<float>& out, uint32_t w, uint32_t h, int r, bool horiz, bool is_max) {
  out.resize(in.size());
  const int n = horiz ? int(w) : int(h), lines = horiz ? int(h) : int(w);
  for (int l = 0; l < lines; ++l) {
    for (int i = 0; i < n; ++i) {
      float v = is_max ? 0.f : 1.f;
      for (int k = std::max(0, i - r); k <= std::min(n - 1, i + r); ++k) {
        float x = horiz ? in[size_t(l) * w + k] : in[size_t(k) * w + l];
        v = is_max ? std::max(v, x) : std::min(v, x);
      }
      (horiz ? out[size_t(l) * w + i] : out[size_t(i) * w + l]) = v;
    }
  }
}

std::vector<float> opening(const std::vector<float>& src, uint32_t w, uint32_t h, int r) {
  std::vector<float> a, b;
  min_max_1d(src, a, w, h, r, true, false);
  min_max_1d(a, b, w, h, r, false, false);
  min_max_1d(b, a, w, h, r, true, true);
  min_max_1d(a, b, w, h, r, false, true);
  return b;
}

std::vector<uint8_t> road_mask(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h, uint32_t& mw, uint32_t& mh) {
  mw = w / 2, mh = h / 2;
  const size_t n = size_t(mw) * mh;
  std::vector<float> src(n);
  for (uint32_t y = 0; y < mh; ++y)
    for (uint32_t x = 0; x < mw; ++x) {
      float v = 0;
      for (uint32_t dy = 0; dy < 2; ++dy)
        for (uint32_t dx = 0; dx < 2; ++dx) {
          const uint8_t* p = &rgba[((size_t(y) * 2 + dy) * w + x * 2 + dx) * 4];
          v += float(p[0]) + float(p[2]) - float(p[1]);
        }
      src[size_t(y) * mw + x] = std::clamp(v / (4 * 255.f), 0.f, 1.f);
    }
  auto thin = opening(src, mw, mh, 1), wide = opening(src, mw, mh, 6);
  std::vector<uint8_t> on(n);
  for (size_t i = 0; i < n; ++i) on[i] = thin[i] - wide[i] > 0.3f;

  std::vector<uint8_t> keep(n);
  std::vector<uint32_t> stack, comp;
  for (size_t s = 0; s < n; ++s) {
    if (on[s] != 1) continue;
    comp.clear();
    stack.assign(1, uint32_t(s));
    on[s] = 2;
    uint32_t x0 = mw, x1 = 0, y0 = mh, y1 = 0;
    while (!stack.empty()) {
      uint32_t i = stack.back();
      stack.pop_back();
      comp.push_back(i);
      uint32_t x = i % mw, y = i / mw;
      x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
      for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
          int nx = int(x) + dx, ny = int(y) + dy;
          if (nx < 0 || ny < 0 || nx >= int(mw) || ny >= int(mh)) continue;
          size_t j = size_t(ny) * mw + nx;
          if (on[j] == 1) on[j] = 2, stack.push_back(uint32_t(j));
        }
    }
    uint32_t bw = x1 - x0 + 1, bh = y1 - y0 + 1;
    if (std::max(bw, bh) > 40 && comp.size() < 0.3 * bw * bh)
      for (uint32_t i : comp) keep[i] = 1;
  }

  std::vector<uint8_t> mask(n);
  for (uint32_t y = 0; y < mh; ++y)
    for (uint32_t x = 0; x < mw; ++x) {
      bool v = false;
      for (int dy = -1; dy <= 1 && !v; ++dy)
        for (int dx = -1; dx <= 1 && !v; ++dx) {
          int nx = int(x) + dx, ny = int(y) + dy;
          v = nx >= 0 && ny >= 0 && nx < int(mw) && ny < int(mh) && keep[size_t(ny) * mw + nx];
        }
      mask[size_t(y) * mw + x] = v ? 255 : 0;
    }
  return mask;
}

NSString* const kShaders = @R"(
#include <metal_stdlib>
using namespace metal;
kernel void unpack(texture2d<float, access::read> src [[texture(0)]], texture2d<float, access::write> dst [[texture(1)]],
                   uint2 g [[thread_position_in_grid]]) {
  if (g.x >= dst.get_width() || g.y >= dst.get_height()) return;
  dst.write(src.read(g), g);
}
kernel void compose(texture2d<float, access::read> src [[texture(0)]], texture2d<float, access::write> dst [[texture(1)]],
                    texture2d<float, access::sample> roads [[texture(2)]], uint2 g [[thread_position_in_grid]]) {
  uint w = dst.get_width(), h = dst.get_height();
  if (g.x >= w || g.y >= h) return;
  uint2 s = uint2(g.x, h - 1 - g.y);
  float3 c = src.read(s).rgb;
  float l = dot(c, float3(0.299, 0.587, 0.114));
  c = clamp(mix(float3(l), c, 1.6) * 1.15, 0.0, 1.0);
  constexpr sampler lin(filter::linear, address::clamp_to_edge);
  float r = smoothstep(0.3, 0.7, roads.sample(lin, (float2(s) + 0.5) / float2(w, h)).r);
  c = mix(c, float3(0.82, 0.72, 0.54) * (0.85 + 0.3 * l), r);
  dst.write(float4(c, 1.0), g);
}
)";

struct Gpu {
  id<MTLDevice> device;
  id<MTLCommandQueue> queue;
  id<MTLComputePipelineState> unpack, compose;

  bool init(id<MTLDevice> d) {
    device = d;
    NSError* err = nil;
    id<MTLLibrary> lib = [device newLibraryWithSource:kShaders options:nil error:&err];
    id<MTLFunction> fu = [lib newFunctionWithName:@"unpack"], fc = [lib newFunctionWithName:@"compose"];
    unpack = fu ? [device newComputePipelineStateWithFunction:fu error:&err] : nil;
    compose = fc ? [device newComputePipelineStateWithFunction:fc error:&err] : nil;
    queue = [device newCommandQueue];
    if (!unpack || !compose) LOG("levelmap: shader failed: %s", err ? err.localizedDescription.UTF8String : "?");
    return unpack && compose && queue;
  }

  bool run(id<MTLComputePipelineState> pso, NSArray<id<MTLTexture>>* tex, id<MTLTexture> mip) {
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
    [enc setComputePipelineState:pso];
    for (NSUInteger i = 0; i < tex.count; ++i) [enc setTexture:tex[i] atIndex:i];
    [enc dispatchThreads:MTLSizeMake(tex[1].width, tex[1].height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
    [enc endEncoding];
    if (mip) {
      id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
      [blit generateMipmapsForTexture:mip];
      [blit endEncoding];
    }
    [cb commit];
    [cb waitUntilCompleted];
    return cb.status == MTLCommandBufferStatusCompleted;
  }
};

id<MTLTexture> load_bc7(id<MTLDevice> device, const File& f, const Entry& e) {
  uint32_t w, h, fmt;
  if (!pct_info(f, e, w, h, fmt) || fmt != kPctBC7) return nil;
  if (@available(macOS 11.0, *)) {
    if (!device.supportsBCTextureCompression) return nil;
  }
  const uint32_t bw = (w + 3) / 4, bh = (h + 3) / 4;
  const uint64_t bytes = uint64_t(bw) * bh * 16;
  if (e.size < kPctHeader + bytes) return nil;
  std::vector<uint8_t> data(bytes);
  if (!f.read(e.offset + kPctHeader, data.data(), data.size())) return nil;
  MTLTextureDescriptor* sd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBC7_RGBAUnorm
                                                                                width:w
                                                                               height:h
                                                                            mipmapped:NO];
  sd.usage = MTLTextureUsageShaderRead;
  id<MTLTexture> src = [device newTextureWithDescriptor:sd];
  [src replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:data.data() bytesPerRow:bw * 16];
  return src;
}

id<MTLTexture> roads_texture(Gpu& gpu, const File& f, const Entry& e) {
  id<MTLTexture> blend = e.size ? load_bc7(gpu.device, f, e) : nil;
  std::vector<uint8_t> mask(1, 0);
  uint32_t mw = 1, mh = 1;
  if (blend) {
    const uint32_t w = uint32_t(blend.width), h = uint32_t(blend.height);
    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                 width:w
                                                                                height:h
                                                                             mipmapped:NO];
    d.usage = MTLTextureUsageShaderWrite;
    id<MTLTexture> rgba = [gpu.device newTextureWithDescriptor:d];
    if (rgba && gpu.run(gpu.unpack, @[ blend, rgba ], nil)) {
      std::vector<uint8_t> px(size_t(w) * h * 4);
      [rgba getBytes:px.data() bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
      mask = road_mask(px, w, h, mw, mh);
    }
  }
  MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm
                                                                               width:mw
                                                                              height:mh
                                                                           mipmapped:NO];
  d.usage = MTLTextureUsageShaderRead;
  id<MTLTexture> t = [gpu.device newTextureWithDescriptor:d];
  [t replaceRegion:MTLRegionMake2D(0, 0, mw, mh) mipmapLevel:0 withBytes:mask.data() bytesPerRow:mw];
  LOG("levelmap: road mask %ux%u", mw, mh);
  return t;
}

id<MTLTexture> decode(id<MTLDevice> device, const File& f, const Entry& tint, const Entry& blend) {
  Gpu gpu;
  if (!gpu.init(device)) return nil;
  id<MTLTexture> src = load_bc7(device, f, tint);
  if (!src) return nil;
  id<MTLTexture> roads = roads_texture(gpu, f, blend);
  MTLTextureDescriptor* od = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                width:src.width
                                                                               height:src.height
                                                                            mipmapped:YES];
  od.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
  od.storageMode = MTLStorageModePrivate;
  id<MTLTexture> dst = [device newTextureWithDescriptor:od];
  if (!dst || !roads) return nil;
  return gpu.run(gpu.compose, @[ src, dst, roads ], dst) ? dst : nil;
}

}  // namespace

bool load(id<MTLDevice> device, const uint8_t* heights, uint32_t width, uint32_t height, Result& out) {
  NSString* res = [[NSBundle mainBundle] resourcePath];
  if (!res) return false;
  return load_from(std::filesystem::path(res.UTF8String) / "preload" / "paks" / "client", device, heights, width, height, out);
}

bool load_from(const std::filesystem::path& dir, id<MTLDevice> device, const uint8_t* heights, uint32_t width, uint32_t height,
               Result& out) {
  std::error_code ec;
  float best = -1;
  std::filesystem::path best_path;
  Entry best_tint, best_blend;
  for (const auto& de : std::filesystem::directory_iterator(dir, ec)) {
    std::string name = de.path().filename().string();
    if (name.rfind("level_", 0) != 0 || de.path().extension() != ".pak") continue;
    std::string level = de.path().stem().string();
    File f(de.path());
    std::vector<Entry> e;
    if (!find_entries(f, {level + "_height_map.pct", level + "_tint_map__cmp.pct", level + "_blend_map__cmp.pct"}, e)) continue;
    float m = match(f, e[0], heights, width, height);
    if (m > best) {
      best = m;
      best_path = de.path();
      best_tint = e[1];
      best_blend = e[2];
    }
  }
  if (best < 0.98f) {
    LOG("levelmap: no level matched (best %.3f)", best);
    return false;
  }
  out.level = best_path.stem().string();
  File f(best_path);
  out.texture = decode(device, f, best_tint, best_blend);
  LOG("levelmap: %s matched (%.3f), colour map %s", out.level.c_str(), best, out.texture ? "loaded" : "failed");
  return out.texture != nil;
}

}  // namespace snowmap::levelmap
