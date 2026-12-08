#include "config.h"

#include <cstdio>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

#include "json.hpp"
#include "log.h"

namespace snowmap {

using nlohmann::json;

static Config config;
static std::wstring dir;
static std::map<uint64_t, MapCalibration> calibrations;
static std::mutex cal_mtx;

Config& cfg() { return config; }
const std::wstring& data_dir() { return dir; }
void set_data_dir(const std::wstring& d) { dir = d; }

static std::wstring options_path() { return dir + L"options.json"; }
static std::wstring maps_path() { return dir + L"maps.json"; }

static bool read_json(const std::wstring& path, json& out) {
  std::ifstream in(path.c_str());
  if (!in) return false;
  out = json::parse(in, nullptr, false, true);
  return !out.is_discarded();
}

static bool write_json(const std::wstring& path, const json& j) {
  std::ofstream out(path.c_str(), std::ios::trunc);
  if (!out) return false;
  out << j.dump(2) << '\n';
  return static_cast<bool>(out);
}

template <class T>
static void get(const json& j, const char* key, T& field) {
  auto it = j.find(key);
  if (it == j.end()) return;
  try {
    field = it->get<T>();
  } catch (const json::exception&) {
    LOG("options: bad value for '%s', keeping default", key);
  }
}

static uint64_t parse_fp(const std::string& s) { return std::strtoull(s.c_str(), nullptr, 16); }

static std::string fp_key(uint64_t fp) {
  char buf[17];
  snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(fp));
  return buf;
}

bool load_config() {
  json j;
  bool ok = read_json(options_path(), j);
  if (ok) {
    get(j, "anchor", config.anchor);
    get(j, "position_x", config.position_x);
    get(j, "position_y", config.position_y);
    get(j, "size_px", config.size_px);
    get(j, "zoom", config.zoom);
    get(j, "opacity", config.opacity);
    get(j, "rotate_with_player", config.rotate_with_player);
    get(j, "show_player_arrow", config.show_player_arrow);
    get(j, "toggle_key", config.toggle_key);
    get(j, "reload_key", config.reload_key);
    get(j, "debug_key", config.debug_key);
    get(j, "zoom_in_key", config.zoom_in_key);
    get(j, "zoom_out_key", config.zoom_out_key);
    get(j, "min_capture_size_px", config.min_capture_size_px);
    get(j, "max_capture_size_px", config.max_capture_size_px);
    get(j, "max_candidates", config.max_candidates);
    get(j, "up_axis", config.up_axis);
    std::string chain;
    get(j, "position_chain", chain);
    if (!chain.empty() && !parse_chain(chain, config.position_chain)) LOG("options: bad position_chain '%s'", chain.c_str());
  } else {
    LOG("options.json missing or invalid, writing defaults");
    save_config();
  }

  json m;
  if (read_json(maps_path(), m) && m.is_object()) {
    std::lock_guard lock(cal_mtx);
    calibrations.clear();
    for (auto& [key, v] : m.items()) {
      MapCalibration c;
      get(v, "world_size", c.world_size);
      get(v, "center_x", c.center_x);
      get(v, "center_y", c.center_y);
      get(v, "flip_x", c.flip_x);
      get(v, "flip_y", c.flip_y);
      get(v, "rotation", c.rotation);
      calibrations[parse_fp(key)] = c;
    }
    LOG("loaded %zu map calibrations", calibrations.size());
  }
  return ok;
}

bool save_config() {
  json j = {
      {"_help",
       "Reload key (F6) rereads this file. Keys are Windows virtual-key codes in decimal. anchor: 0 TopLeft, 1 TopRight, 2 "
       "BottomLeft, 3 BottomRight. up_axis: 1 = Y up, 2 = Z up."},
      {"anchor", config.anchor},
      {"position_x", config.position_x},
      {"position_y", config.position_y},
      {"size_px", config.size_px},
      {"zoom", config.zoom},
      {"opacity", config.opacity},
      {"rotate_with_player", config.rotate_with_player},
      {"show_player_arrow", config.show_player_arrow},
      {"toggle_key", config.toggle_key},
      {"reload_key", config.reload_key},
      {"debug_key", config.debug_key},
      {"zoom_in_key", config.zoom_in_key},
      {"zoom_out_key", config.zoom_out_key},
      {"min_capture_size_px", config.min_capture_size_px},
      {"max_capture_size_px", config.max_capture_size_px},
      {"max_candidates", config.max_candidates},
      {"up_axis", config.up_axis},
      {"position_chain", format_chain(config.position_chain)},
  };
  bool ok = write_json(options_path(), j);
  if (!ok) LOG("could not write options.json");
  return ok;
}

bool find_calibration(uint64_t fp, MapCalibration& out) {
  std::lock_guard lock(cal_mtx);
  auto it = calibrations.find(fp);
  if (it == calibrations.end()) return false;
  out = it->second;
  return true;
}

void set_calibration(uint64_t fp, const MapCalibration& c) {
  std::lock_guard lock(cal_mtx);
  calibrations[fp] = c;
}

bool save_calibrations() {
  json m = json::object();
  {
    std::lock_guard lock(cal_mtx);
    for (auto& [fp, c] : calibrations) {
      m[fp_key(fp)] = {{"world_size", c.world_size}, {"center_x", c.center_x}, {"center_y", c.center_y},
                       {"flip_x", c.flip_x},         {"flip_y", c.flip_y},     {"rotation", c.rotation}};
    }
  }
  bool ok = write_json(maps_path(), m);
  if (!ok) LOG("could not write maps.json");
  return ok;
}

std::string format_chain(const std::vector<int32_t>& chain) {
  std::string s;
  char buf[16];
  for (size_t i = 0; i < chain.size(); ++i) {
    snprintf(buf, sizeof buf, "%s0x%X", i ? "," : "", static_cast<unsigned>(chain[i]));
    s += buf;
  }
  return s;
}

bool parse_chain(const std::string& text, std::vector<int32_t>& out) {
  std::vector<int32_t> result;
  std::stringstream ss(text);
  std::string part;
  while (std::getline(ss, part, ',')) {
    char* end = nullptr;
    long v = std::strtol(part.c_str(), &end, 0);
    while (end && (*end == ' ' || *end == '\t')) ++end;
    if (end == part.c_str() || (end && *end) || v < 0 || v > 0x100000) return false;
    result.push_back(static_cast<int32_t>(v));
  }
  if (result.empty()) return false;
  out = std::move(result);
  return true;
}

}  // namespace snowmap
