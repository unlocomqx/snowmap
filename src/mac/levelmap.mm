#include "levelmap.h"

#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <vector>

#include "config.h"
#include "log.h"
#include "pois.h"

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

bool find_entries(const File& f, const std::string& suffix_height, const std::string& suffix_tint, Entry& height, Entry& tint,
                  Entry* ssl = nullptr) {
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
  bool found_h = false, found_t = false;
  for (size_t p = 0; p + 46 <= cd.size();) {
    if (get<uint32_t>(&cd[p]) != 0x02014b50) break;
    uint16_t method = get<uint16_t>(&cd[p + 10]);
    uint32_t size = get<uint32_t>(&cd[p + 24]);
    uint16_t nlen = get<uint16_t>(&cd[p + 28]), xlen = get<uint16_t>(&cd[p + 30]), clen = get<uint16_t>(&cd[p + 32]);
    uint32_t local = get<uint32_t>(&cd[p + 42]);
    if (p + 46 + nlen > cd.size()) break;
    std::string name(reinterpret_cast<const char*>(&cd[p + 46]), nlen);
    auto ends = [&](const std::string& s) { return name.size() >= s.size() && name.compare(name.size() - s.size(), s.size(), s) == 0; };
    bool is_h = ends(suffix_height), is_t = ends(suffix_tint), is_s = ssl && ends("data_for_ssl.bin");
    if ((is_h || is_t || is_s) && method == 0) {
      uint8_t lh[30];
      if (f.read(local, lh, sizeof lh) && get<uint32_t>(lh) == 0x04034b50) {
        Entry e{local + 30ull + get<uint16_t>(&lh[26]) + get<uint16_t>(&lh[28]), size};
        if (is_h) height = e, found_h = true;
        if (is_t) tint = e, found_t = true;
        if (is_s) *ssl = e;
      }
    }
    p += 46 + nlen + xlen + clen;
  }
  return found_h && found_t;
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

id<MTLTexture> decode(id<MTLDevice> device, const File& f, const Entry& e) {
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
  MTLTextureDescriptor* od = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                width:w
                                                                               height:h
                                                                            mipmapped:YES];
  od.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
  od.storageMode = MTLStorageModePrivate;
  id<MTLTexture> dst = [device newTextureWithDescriptor:od];
  if (!src || !dst) return nil;
  [src replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:data.data() bytesPerRow:bw * 16];

  static NSString* const source = @R"(
#include <metal_stdlib>
using namespace metal;
kernel void flip(texture2d<float, access::read> src [[texture(0)]], texture2d<float, access::write> dst [[texture(1)]],
                 uint2 g [[thread_position_in_grid]]) {
  uint w = dst.get_width(), h = dst.get_height();
  if (g.x >= w || g.y >= h) return;
  float3 c = src.read(uint2(g.x, h - 1 - g.y)).rgb;
  float l = dot(c, float3(0.299, 0.587, 0.114));
  c = clamp(mix(float3(l), c, 1.6) * 1.15, 0.0, 1.0);
  dst.write(float4(c, 1.0), g);
}
)";
  NSError* err = nil;
  id<MTLLibrary> lib = [device newLibraryWithSource:source options:nil error:&err];
  id<MTLFunction> fn = [lib newFunctionWithName:@"flip"];
  id<MTLComputePipelineState> pso = fn ? [device newComputePipelineStateWithFunction:fn error:&err] : nil;
  if (!pso) {
    LOG("levelmap: shader failed: %s", err ? err.localizedDescription.UTF8String : "?");
    return nil;
  }
  id<MTLCommandQueue> queue = [device newCommandQueue];
  id<MTLCommandBuffer> cb = [queue commandBuffer];
  id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
  [enc setComputePipelineState:pso];
  [enc setTexture:src atIndex:0];
  [enc setTexture:dst atIndex:1];
  [enc dispatchThreads:MTLSizeMake(w, h, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
  [enc endEncoding];
  id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
  [blit generateMipmapsForTexture:dst];
  [blit endEncoding];
  [cb commit];
  [cb waitUntilCompleted];
  return cb.status == MTLCommandBufferStatusCompleted ? dst : nil;
}

id<MTLTexture> load_image(id<MTLDevice> device, const std::filesystem::path& path) {
  NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
  CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
  if (!src) return nil;
  CGImageRef img = CGImageSourceCreateImageAtIndex(src, 0, nullptr);
  CFRelease(src);
  if (!img) return nil;
  const size_t w = CGImageGetWidth(img), h = CGImageGetHeight(img);
  std::vector<uint8_t> px(w * h * 4);
  CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
  CGContextRef ctx = CGBitmapContextCreate(px.data(), w, h, 8, w * 4, cs, static_cast<uint32_t>(kCGImageAlphaNoneSkipLast) | kCGBitmapByteOrder32Big);
  CGColorSpaceRelease(cs);
  if (ctx) {
    CGContextTranslateCTM(ctx, 0, h);
    CGContextScaleCTM(ctx, 1, -1);
    CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), img);
    CGContextRelease(ctx);
  }
  CGImageRelease(img);
  if (!ctx) return nil;

  MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                               width:w
                                                                              height:h
                                                                           mipmapped:YES];
  d.usage = MTLTextureUsageShaderRead;
  id<MTLTexture> tex = [device newTextureWithDescriptor:d];
  if (!tex) return nil;
  [tex replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:px.data() bytesPerRow:w * 4];
  id<MTLCommandQueue> queue = [device newCommandQueue];
  id<MTLCommandBuffer> cb = [queue commandBuffer];
  id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
  [blit generateMipmapsForTexture:tex];
  [blit endEncoding];
  [cb commit];
  [cb waitUntilCompleted];
  return cb.status == MTLCommandBufferStatusCompleted ? tex : nil;
}

void load_pois(const std::filesystem::path& pak, const std::string& level) {
  File f(pak);
  Entry h, t, ssl;
  std::vector<uint8_t> data;
  if (find_entries(f, level + "_height_map.pct", level + "_tint_map__cmp.pct", h, t, &ssl) && ssl.size > 0 &&
      ssl.size < (64u << 20)) {
    data.resize(ssl.size);
    if (!f.read(ssl.offset, data.data(), data.size())) data.clear();
  }
  auto list = pois::parse(data.data(), data.size());
  size_t towers = 0;
  for (const auto& p : list) towers += p.icon == "watchTowerImg";
  LOG("levelmap: %zu map points, %zu watchtowers", list.size(), towers);
  pois::set(std::move(list));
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
  Entry best_tint;
  for (const auto& de : std::filesystem::directory_iterator(dir, ec)) {
    std::string name = de.path().filename().string();
    if (name.rfind("level_", 0) != 0 || de.path().extension() != ".pak") continue;
    std::string level = de.path().stem().string();
    File f(de.path());
    Entry h, t;
    if (!find_entries(f, level + "_height_map.pct", level + "_tint_map__cmp.pct", h, t)) continue;
    float m = match(f, h, heights, width, height);
    if (m > best) {
      best = m;
      best_path = de.path();
      best_tint = t;
    }
  }
  if (best < 0.98f) {
    LOG("levelmap: no level matched (best %.3f)", best);
    pois::set({});
    return false;
  }
  out.level = best_path.stem().string();
  load_pois(best_path, out.level);
  for (const char* ext : {".jpg", ".png"}) {
    const auto image = snowmap::data_dir() / "maps" / (out.level + "_mapHDR" + ext);
    if (!std::filesystem::exists(image, ec)) continue;
    out.texture = load_image(device, image);
    LOG("levelmap: %s matched (%.3f), map image %s %s", out.level.c_str(), best, image.filename().c_str(),
        out.texture ? "loaded" : "failed");
    if (out.texture) return true;
  }
  File f(best_path);
  out.texture = decode(device, f, best_tint);
  LOG("levelmap: %s matched (%.3f), colour map %s", out.level.c_str(), best, out.texture ? "loaded" : "failed");
  return out.texture != nil;
}

}  // namespace snowmap::levelmap
