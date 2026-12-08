#include "terrain.h"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

#include "config.h"
#include "gamewaypoints.h"
#include "levelmap.h"
#include "log.h"
#include "minimap.h"
#include "platform.h"
#include "textures_metal.h"
#include "tracker.h"

namespace snowmap::terrain {

namespace {

constexpr const char* kNavigation = "_ZZN7combine16SINGLETON_OBJECTINS_18MINIMAP_NAVIGATIONEE7GetThisEvE6s_this";
constexpr size_t kHeightMapOffset = 0x18;
constexpr uint32_t kMaxOutput = 2048;
constexpr const char* kStashKey = "terrain.heightmap";

struct HeightMap {
  float origin_x, origin_z;
  float size_x, size_z;
  const uint8_t* data;
  uint32_t width, height;
  float max_height;
};
static_assert(sizeof(HeightMap) == 0x28);

struct Key {
  const uint8_t* data = nullptr;
  uint32_t width = 0, height = 0;
  float ox = 0, oz = 0, sx = 0, sz = 0, mh = 0;
  bool operator==(const Key&) const = default;
};

std::mutex status_mtx;
std::string status_text = "waiting for a level";
Key seen, built;
int stable_frames;
std::atomic<bool> busy;
bool restored;

void set_status(std::string s) {
  std::lock_guard lock(status_mtx);
  status_text = std::move(s);
}

bool read_height_map(HeightMap& out) {
  static auto slot = static_cast<char**>(mac::game_symbol(kNavigation));
  if (!slot || !*slot) return false;
  std::memcpy(&out, *slot + kHeightMapOffset, sizeof out);
  auto finite = [](float v) { return std::isfinite(v); };
  return out.data && out.width >= 16 && out.height >= 16 && out.width <= 16384 && out.height <= 16384 &&
         finite(out.origin_x) && finite(out.origin_z) && finite(out.size_x) && finite(out.size_z) && out.size_x > 1.0f &&
         out.size_z > 1.0f && finite(out.max_height) && out.max_height >= 0.0f;
}

uint64_t fnv(const void* p, size_t n, uint64_t h) {
  auto b = static_cast<const uint8_t*>(p);
  for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}

struct Vec3f {
  float r, g, b;
};

Vec3f ramp(float t) {
  static const struct {
    float t;
    Vec3f c;
  } stops[] = {{0.0f, {62, 88, 58}}, {0.35f, {104, 122, 78}}, {0.65f, {148, 138, 104}}, {1.0f, {214, 208, 196}}};
  t = std::clamp(t, 0.0f, 1.0f);
  for (size_t i = 1; i < std::size(stops); ++i) {
    if (t <= stops[i].t) {
      float k = (t - stops[i - 1].t) / (stops[i].t - stops[i - 1].t);
      const Vec3f &a = stops[i - 1].c, &b = stops[i].c;
      return {a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k};
    }
  }
  return stops[std::size(stops) - 1].c;
}

float contour_step(float range) {
  float raw = range / 25.0f;
  for (float s : {1.0f, 2.0f, 5.0f, 10.0f, 20.0f, 25.0f, 50.0f, 100.0f})
    if (raw <= s) return s;
  return 200.0f;
}

struct Terrain {
  HeightMap hm;
  std::vector<uint8_t> heights;
  uint64_t fp;
  float extent, cx, cz;
};

std::mutex terrain_mtx;
std::shared_ptr<const Terrain> current;

float height_at(const Terrain& t, float x, float z, bool& inside) {
  const HeightMap& hm = t.hm;
  const uint32_t w = hm.width, h = hm.height;
  float gx = (x - hm.origin_x) / hm.size_x * w - 0.5f;
  float gz = (z - hm.origin_z) / hm.size_z * h - 0.5f;
  inside = gx >= -0.5f && gz >= -0.5f && gx <= w - 0.5f && gz <= h - 0.5f;
  gx = std::clamp(gx, 0.0f, static_cast<float>(w - 1));
  gz = std::clamp(gz, 0.0f, static_cast<float>(h - 1));
  uint32_t x0 = static_cast<uint32_t>(gx), z0 = static_cast<uint32_t>(gz);
  uint32_t x1 = std::min(x0 + 1, w - 1), z1 = std::min(z0 + 1, h - 1);
  float fx = gx - x0, fz = gz - z0;
  const uint8_t* d = t.heights.data();
  float a = d[z0 * w + x0] + (d[z0 * w + x1] - d[z0 * w + x0]) * fx;
  float b = d[z1 * w + x0] + (d[z1 * w + x1] - d[z1 * w + x0]) * fx;
  return (a + (b - a) * fz) * hm.max_height / 255.0f;
}

void publish(std::shared_ptr<const Terrain> terrain) {
  MapCalibration cal;
  if (!find_calibration(terrain->fp, cal)) {
    cal.world_size = terrain->extent;
    cal.center_x = terrain->cx;
    cal.center_y = terrain->cz;
    cal.flip_x = false;
    cal.flip_y = true;
    cal.rotation = 0;
    set_calibration(terrain->fp, cal);
    save_calibrations();
  }
  std::lock_guard lock(terrain_mtx);
  current = std::move(terrain);
}

void build(id<MTLDevice> device, std::shared_ptr<const Terrain> terrain) {
  const Terrain& t = *terrain;
  const HeightMap& hm = t.hm;
  const uint32_t w = hm.width, h = hm.height;
  const uint64_t fp = t.fp;

  levelmap::Result lm;
  if (levelmap::load(device, t.heights.data(), w, h, lm)) {
    textures::use_texture(lm.texture, fp);
    publish(terrain);
    gamewaypoints::set_level(lm.level);
    char buf[160];
    snprintf(buf, sizeof buf, "colour map from %s, %.0f x %.0f m", lm.level.c_str(), hm.size_x, hm.size_z);
    set_status(buf);
    LOG("terrain: %s (fp %016llx)", buf, static_cast<unsigned long long>(fp));
    return;
  }
  gamewaypoints::set_level({});
  const float scale = hm.max_height / 255.0f;
  uint8_t lo = 255, hi = 0;
  for (uint8_t v : t.heights) {
    lo = std::min(lo, v);
    hi = std::max(hi, v);
  }
  const float h_lo = lo * scale, h_hi = std::max(hi * scale, h_lo + 1.0f);

  const float extent = t.extent, cx = t.cx, cz = t.cz;
  const uint32_t n = std::clamp<uint32_t>(std::max(w, h), 256, kMaxOutput);
  const float step = extent / static_cast<float>(n);

  std::vector<float> field(static_cast<size_t>(n) * n);
  std::vector<uint8_t> inside_mask(field.size());
  for (uint32_t j = 0; j < n; ++j) {
    float z = cz + extent * 0.5f - (j + 0.5f) * step;
    for (uint32_t i = 0; i < n; ++i) {
      float x = cx - extent * 0.5f + (i + 0.5f) * step;
      bool in;
      field[j * n + i] = height_at(t, x, z, in);
      inside_mask[j * n + i] = in;
    }
  }

  const float interval = contour_step(h_hi - h_lo);
  const float lx = -0.5f, ly = -0.5f, lz = 0.7071f;
  const float exaggeration = 2.0f;
  std::vector<uint8_t> rgba(field.size() * 4);
  for (uint32_t j = 0; j < n; ++j) {
    for (uint32_t i = 0; i < n; ++i) {
      size_t idx = j * n + i;
      uint8_t* px = &rgba[idx * 4];
      if (!inside_mask[idx]) {
        px[0] = 28, px[1] = 30, px[2] = 32, px[3] = 255;
        continue;
      }
      float hl = field[j * n + (i ? i - 1 : i)], hr = field[j * n + std::min(i + 1, n - 1)];
      float hu = field[(j ? j - 1 : j) * n + i], hd = field[std::min(j + 1, n - 1) * n + i];
      float dx = (hr - hl) / (2.0f * step) * exaggeration, dz = (hd - hu) / (2.0f * step) * exaggeration;
      float len = std::sqrt(dx * dx + dz * dz + 1.0f);
      float shade = std::clamp((-dx * lx - dz * ly + lz) / len, 0.0f, 1.0f);
      float hv = field[idx];
      Vec3f c = ramp((hv - h_lo) / (h_hi - h_lo));
      float k = 0.35f + 0.85f * shade;
      bool contour = std::floor(hv / interval) != std::floor(hr / interval) || std::floor(hv / interval) != std::floor(hd / interval);
      if (contour) k *= 0.72f;
      px[0] = static_cast<uint8_t>(std::clamp(c.r * k, 0.0f, 255.0f));
      px[1] = static_cast<uint8_t>(std::clamp(c.g * k, 0.0f, 255.0f));
      px[2] = static_cast<uint8_t>(std::clamp(c.b * k, 0.0f, 255.0f));
      px[3] = 255;
    }
  }

  textures::use_generated(device, rgba.data(), n, fp);
  publish(terrain);

  char buf[160];
  snprintf(buf, sizeof buf, "map %ux%u from %ux%u heightmap, %.0f x %.0f m, heights %.0f-%.0f m", n, n, w, h, hm.size_x,
           hm.size_z, h_lo, h_hi);
  set_status(buf);
  LOG("terrain: %s (fp %016llx)", buf, static_cast<unsigned long long>(fp));
}

struct Sample {
  float a, b, y;
};

std::vector<Sample> samples;
uint64_t sample_fp, solved_fp;

float orientation_error(const Terrain& t, const MapCalibration& cal, float& offset) {
  std::vector<float> r;
  r.reserve(samples.size());
  for (const Sample& s : samples) {
    minimap::MapPoint uv = minimap::to_uv(s.a, s.b, cal);
    bool inside;
    float h = height_at(t, t.cx + (uv.u - 0.5f) * t.extent, t.cz - (uv.v - 0.5f) * t.extent, inside);
    if (inside) r.push_back(s.y - h);
  }
  if (r.size() < samples.size() * 8 / 10) return INFINITY;
  std::vector<float> sorted = r;
  std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
  offset = sorted[sorted.size() / 2];
  float sum = 0;
  for (float v : r) sum += std::fabs(v - offset);
  return sum / r.size();
}

void solve_orientation() {
  std::shared_ptr<const Terrain> t;
  {
    std::lock_guard lock(terrain_mtx);
    t = current;
  }
  if (!t || solved_fp == t->fp) return;
  if (sample_fp != t->fp) {
    samples.clear();
    sample_fp = t->fp;
  }
  tracker::Vec3 p;
  if (!tracker::position(p)) return;
  float a, b;
  tracker::horizontal(p, a, b);
  float y = cfg().up_axis == 2 ? p.z : p.y;
  if (!samples.empty() && std::hypot(a - samples.back().a, b - samples.back().b) < 10.0f) return;
  samples.push_back({a, b, y});
  LOG("terrain: sample %zu truck at %.1f, %.1f, height %.1f", samples.size(), a, b, y);
  if (samples.size() < 15) return;
  auto [lo, hi] = std::minmax_element(samples.begin(), samples.end(), [](const Sample& x, const Sample& y) { return x.y < y.y; });
  if (hi->y - lo->y < 4.0f && samples.size() < 80) return;

  MapCalibration base;
  if (!find_calibration(t->fp, base)) return;
  MapCalibration geo = base;
  geo.world_size = t->extent;
  geo.center_x = t->cx;
  geo.center_y = t->cz;
  struct Result {
    MapCalibration cal;
    float err, offset;
  };
  std::vector<Result> results;
  for (int flip = 0; flip < 2; ++flip) {
    for (int rot = 0; rot < 4; ++rot) {
      Result r{geo, 0, 0};
      r.cal.flip_x = flip;
      r.cal.flip_y = true;
      r.cal.rotation = rot;
      r.err = orientation_error(*t, r.cal, r.offset);
      if (std::fabs(r.offset) > 6.0f) r.err = INFINITY;
      results.push_back(r);
    }
  }
  std::sort(results.begin(), results.end(), [](const Result& x, const Result& y) { return x.err < y.err; });
  const Result& best = results[0];
  bool confident = best.err < 3.0f && results[1].err > best.err * 2.0f;
  if (!confident && samples.size() < 80) return;

  solved_fp = t->fp;
  for (const Result& r : results)
    LOG("terrain: orientation flip_x=%d rotation=%d error %.2f m offset %.2f m", r.cal.flip_x, r.cal.rotation, r.err, r.offset);
  if (!confident) {
    LOG("terrain: orientation inconclusive after %zu samples", samples.size());
    return;
  }
  if (base.flip_x != best.cal.flip_x || base.flip_y != best.cal.flip_y || base.rotation != best.cal.rotation ||
      base.world_size != best.cal.world_size || base.center_x != best.cal.center_x || base.center_y != best.cal.center_y) {
    set_calibration(t->fp, best.cal);
    save_calibrations();
  }
  LOG("terrain: orientation set to flip_x=%d rotation=%d", best.cal.flip_x, best.cal.rotation);
}

void start_build(id<MTLDevice> device, const HeightMap& hm, std::vector<uint8_t> heights) {
  uint64_t fp = 0x9e3779b97f4a7c16ull;
  fp = fnv(&hm.width, sizeof hm.width * 2, fp);
  fp = fnv(&hm.origin_x, sizeof(float) * 4, fp);
  fp = fnv(heights.data(), heights.size(), fp);
  {
    std::lock_guard lock(terrain_mtx);
    if (current && current->fp == fp) return;
  }
  LOG("terrain: heightmap %ux%u origin %.1f,%.1f size %.1f x %.1f max %.1f", hm.width, hm.height, hm.origin_x, hm.origin_z,
      hm.size_x, hm.size_z, hm.max_height);
  busy = true;
  set_status("building map...");
  auto terrain = std::make_shared<Terrain>();
  terrain->hm = hm;
  terrain->heights = std::move(heights);
  terrain->fp = fp;
  terrain->extent = std::max(hm.size_x, hm.size_z);
  terrain->cx = hm.origin_x + hm.size_x * 0.5f;
  terrain->cz = hm.origin_z + hm.size_z * 0.5f;
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
    @autoreleasepool {
      build(device, terrain);
    }
    busy = false;
  });
}

bool restore(id<MTLDevice> device) {
  std::string blob;
  if (!mac::stash_get(kStashKey, blob) || blob.size() <= sizeof(HeightMap)) return false;
  HeightMap hm;
  std::memcpy(&hm, blob.data(), sizeof hm);
  if (blob.size() - sizeof hm != static_cast<size_t>(hm.width) * hm.height) return false;
  LOG("terrain: restoring heightmap after reload");
  start_build(device, hm, std::vector<uint8_t>(blob.begin() + sizeof hm, blob.end()));
  return true;
}

}  // namespace

void update(id<MTLDevice> device) {
  solve_orientation();
  gamewaypoints::poll();
  if (busy) return;
  HeightMap hm;
  if (!read_height_map(hm)) {
    stable_frames = 0;
    seen = {};
    if (!restored) restored = true, restore(device);
    return;
  }
  Key key{hm.data, hm.width, hm.height, hm.origin_x, hm.origin_z, hm.size_x, hm.size_z, hm.max_height};
  if (key == built) return;
  if (!(key == seen)) {
    seen = key;
    stable_frames = 0;
    return;
  }
  if (++stable_frames < 30) return;
  built = key;
  restored = true;
  start_build(device, hm, std::vector<uint8_t>(hm.data, hm.data + static_cast<size_t>(hm.width) * hm.height));
}

void shutdown() {
  for (int i = 0; busy && i < 500; ++i) usleep(10000);
  std::shared_ptr<const Terrain> t;
  {
    std::lock_guard lock(terrain_mtx);
    t = current;
  }
  if (!t) return;
  std::string blob(reinterpret_cast<const char*>(&t->hm), sizeof t->hm);
  blob.append(reinterpret_cast<const char*>(t->heights.data()), t->heights.size());
  mac::stash_put(kStashKey, blob);
}

void reset_calibration() {
  std::shared_ptr<const Terrain> t;
  {
    std::lock_guard lock(terrain_mtx);
    t = current;
  }
  if (!t) return;
  MapCalibration cal;
  find_calibration(t->fp, cal);
  cal.world_size = t->extent;
  cal.center_x = t->cx;
  cal.center_y = t->cz;
  cal.flip_x = false;
  cal.flip_y = true;
  cal.rotation = 0;
  set_calibration(t->fp, cal);
  save_calibrations();
  solved_fp = 0;
}

std::string status() {
  std::lock_guard lock(status_mtx);
  return status_text;
}

}  // namespace snowmap::terrain
