#include "pois.h"

#include <cctype>
#include <cmath>
#include <cstring>
#include <mutex>
#include <set>

namespace snowmap::pois {

namespace {

std::mutex mtx;
std::vector<Poi> points;

uint16_t u16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

bool printable(const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n; ++i)
    if (p[i] <= 32 || p[i] >= 127) return false;
  return n > 0;
}

}  // namespace

std::vector<Poi> parse(const uint8_t* d, size_t size) {
  static const char kTag[] = "Img30";
  std::vector<Poi> out;
  std::set<std::string> seen;
  for (size_t i = 0; i + sizeof kTag < size; ++i) {
    if (std::memcmp(d + i, kTag, sizeof kTag) != 0) continue;
    size_t start = i;
    while (start > 0 && std::isalpha(d[start - 1])) --start;
    const size_t s = start - 2, end = i + sizeof kTag;
    if (start < 2 || u16(d + s) != end - start) continue;
    for (size_t k = s - 3; k + 80 > s && k >= 20; --k) {
      const size_t len = u16(d + k);
      if (k + 2 + len != s || d[s - 1] != 0 || !printable(d + k + 2, len - 1)) continue;
      Poi p;
      p.id.assign(reinterpret_cast<const char*>(d + k + 2), len - 1);
      p.icon.assign(reinterpret_cast<const char*>(d + start), i + 3 - start);
      std::memcpy(&p.a, d + k - 20, 4);
      std::memcpy(&p.b, d + k - 16, 4);
      if (std::isfinite(p.a) && std::isfinite(p.b) && std::fabs(p.a) < 20000 && std::fabs(p.b) < 20000 && seen.insert(p.id).second)
        out.push_back(std::move(p));
      break;
    }
  }
  return out;
}

void set(std::vector<Poi> list) {
  std::lock_guard lock(mtx);
  points = std::move(list);
}

std::vector<Poi> current() {
  std::lock_guard lock(mtx);
  return points;
}

}  // namespace snowmap::pois
